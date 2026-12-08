#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>

#include "../src/RuntimeState.h"
#include "GameProbe.h"
#include "DynamicScreenBridge.h"
#include "ScreenFrame.h"
#include "ScreenProbeDiag.h"

#include <array>
#include <format>
#include <mutex>
#include <set>
#include <utility>

namespace ScalerPhone::Screen
{
    namespace
    {
        using namespace Diagnostics;
        using Microsoft::WRL::ComPtr;

        using CommonLibLayout = RE::NiTexture::RendererData;
        static_assert(sizeof(RendererDataLayout) == sizeof(CommonLibLayout));
        static_assert(offsetof(RendererDataLayout, texture) == offsetof(CommonLibLayout, texture));
        static_assert(offsetof(RendererDataLayout, resourceView) == offsetof(CommonLibLayout, resourceView));
        static_assert(offsetof(RendererDataLayout, width) == offsetof(CommonLibLayout, width));
        static_assert(offsetof(RendererDataLayout, height) == offsetof(CommonLibLayout, height));
        static_assert(offsetof(RendererDataLayout, unk1C) == offsetof(CommonLibLayout, unk1C));
        static_assert(offsetof(RendererDataLayout, unk1D) == offsetof(CommonLibLayout, unk1D));
        static_assert(offsetof(RendererDataLayout, unk20) == offsetof(CommonLibLayout, unk20));

        struct ViewLog
        {
            std::string layout;
            std::string surface;
            std::string identity;
        };

        struct ViewSample
        {
            ViewLog log;
            const void* geometry{};
            const void* material{};
            const void* diffuse{};
            const void* renderer{};
            const void* d3dTexture{};
            const void* srv{};
            RE::NiPointer<RE::NiSourceTexture> primary, other;
            const char* textureRole{};
            std::string primaryName, otherName;
            std::array<std::optional<DXGI_FORMAT>, 2> srvFormats{};
        };

        struct RenderCapture
        {
            std::array<ViewSample, 2> samples;
            const char* hand;
            std::uint64_t generation;
        };

        std::mutex captureMutex;
        std::optional<RenderCapture> pendingCapture;
        std::uint64_t captureGeneration{};
        std::optional<HudSnapshot> previous;
        std::string equipmentLog;
        std::optional<std::string> captureError;
        PhoneHud::Clock::time_point nextCapture;
        bool open{};

        // Draw-only diagnostics.
        std::optional<std::uint64_t> observedGeneration;
        std::array<ViewLog, 2> views;
        std::string sharingLog;
        bool renderEnvironmentLogged{};
        std::set<DXGI_FORMAT> reportedFormats;

        std::filesystem::path CaptureDirectory()
        {
            wchar_t value[4096]{};
            const auto size = GetEnvironmentVariableW(L"SCALERPHONE_M5_CAPTURE_DIR", value, static_cast<DWORD>(std::size(value)));
            if (!size || size >= std::size(value)) return {};
            const std::filesystem::path path(value);
            std::error_code error;
            return path.is_absolute() && std::filesystem::is_directory(path, error) ? path : std::filesystem::path{};
        }

        template <class Object>
        const char* ObjectName(const Object* object)
        {
            const auto* name = object ? object->name.c_str() : nullptr;
            return !object ? "<none>" : (name && *name ? name : "<unnamed>");
        }

        void AppendMountChildren(const RE::NiNode& node, unsigned depth, unsigned& count, std::string& output)
        {
            constexpr unsigned maxDepth = 6;
            constexpr unsigned maxChildrenPerMount = 16;
            const auto& children = node.GetChildren();
            if (children.empty()) return;

            for (const auto& entry : children) {
                if (count == maxChildrenPerMount) break;
                auto* child = entry.get();
                if (!child) continue;

                const auto* childNode = child->AsNode();
                const auto* type = childNode ? "NiNode" : child->AsGeometry() ? "BSGeometry" : "NiAVObject";
                if (count != 0) output += ", ";
                output += std::format("{}:{}@{}", type, ObjectName(child), depth);
                ++count;
                if (childNode && depth < maxDepth && count < maxChildrenPerMount) {
                    AppendMountChildren(*childNode, depth + 1, count, output);
                }
            }
        }

        std::string DescribeMountChildren(RE::NiAVObject& root, const char* mountName)
        {
            auto* mount = root.GetObjectByName(mountName);
            if (!mount) return "<missing>";
            const auto* node = mount->AsNode();
            if (!node) return "<not NiNode>";

            std::string output;
            unsigned count = 0;
            AppendMountChildren(*node, 1, count, output);
            return output;
        }

        std::string FormatHResult(HRESULT result)
        {
            return result == E_PENDING ? "n/a" : std::format("{:#010x}", static_cast<unsigned>(result));
        }

        std::string FormatLayout(std::string_view source, std::string_view name, const void* renderer,
            const SurfaceInspection& sample)
        {
            auto output = std::format("{} name=\"{}\" rendererTexture={} layout-verified={} reason=\"{}\"",
                source, name, renderer, sample.Verified(),
                DescribeSurfaceFailure(sample.failure));
            if (sample.layout) {
                const auto& layout = *sample.layout;
                output += std::format(
                    " width={} height={} +0x1C={:#04x} +0x1D={:#04x} +0x20={:#010x}"
                    " texture-candidate={} srv-candidate={} texture-qi={} srv-qi={} srv-resource-qi={}",
                    layout.width, layout.height, layout.unk1C, layout.unk1D, layout.unk20,
                    static_cast<const void*>(layout.texture), static_cast<const void*>(layout.resourceView),
                    FormatHResult(sample.textureQI), FormatHResult(sample.srvQI), FormatHResult(sample.resourceQI));
            }
            return output;
        }

        std::string FormatSurface(std::string_view source, const SurfaceInspection& sample)
        {
            std::string output(source);
            if (const auto& tex = sample.texDesc) {
                output += std::format(
                    " texDesc[Width={} Height={} MipLevels={} ArraySize={} Format={} Usage={} BindFlags={:#010x} SampleCount={}]",
                    tex->Width, tex->Height, tex->MipLevels, tex->ArraySize, FormatDxgiFormat(tex->Format),
                    FormatD3D11Usage(tex->Usage), tex->BindFlags, tex->SampleDesc.Count);
            } else {
                output += " texDesc=unavailable";
            }
            if (const auto& srv = sample.srvDesc) {
                const auto mipRange = GetSrvMipRange(*srv);
                output += std::format(" srvDesc[Format={} ViewDimension={} MostDetailedMip={} MipLevels={}]",
                    FormatDxgiFormat(srv->Format), static_cast<unsigned>(srv->ViewDimension),
                    mipRange ? std::to_string(mipRange->first) : "n/a", mipRange ? std::to_string(mipRange->count) : "n/a");
            } else {
                output += " srvDesc=unavailable";
            }
            return output;
        }

        void InspectLighting(ViewSample& sample, RE::BSLightingShaderProperty& lighting)
        {
            const auto* material = lighting.material;
            const auto* lightingMaterial = material ? skyrim_cast<const RE::BSLightingShaderMaterialBase*>(material) : nullptr;
            auto* base = material ? lighting.GetBaseTexture() : nullptr;
            auto* diffuse = lightingMaterial ? lightingMaterial->diffuseTexture.get() : nullptr;
            sample.material = material;
            sample.diffuse = diffuse;
            sample.log.layout = std::format("GetBaseTexture={} diffuseTexture={} base-diffuse-match={}",
                static_cast<const void*>(base), static_cast<const void*>(diffuse),
                lightingMaterial ? (base == diffuse ? "true" : "false") : "unavailable");

            using Flag = RE::BSShaderProperty::EShaderPropertyFlag;
            const auto* color = lighting.emissiveColor;
            sample.log.surface = std::format(
                " flags={:#018x} kOwnEmit={} kGlowMap={} kPremultAlpha={} kExternalEmittance={} kVertexAlpha={}"
                " emissiveColor={} emissiveMult={}",
                static_cast<std::uint64_t>(lighting.flags.get()), lighting.flags.any(Flag::kOwnEmit),
                lighting.flags.any(Flag::kGlowMap), lighting.flags.any(Flag::kPremultAlpha),
                lighting.flags.any(Flag::kExternalEmittance), lighting.flags.any(Flag::kVertexAlpha),
                color ? std::format("({},{},{})", color->red, color->green, color->blue) : "unavailable", lighting.emissiveMult);
            if (lightingMaterial) {
                sample.log.surface += std::format(" GetFeature={} GetType={} diffuseRenderTargetSourceIndex={}",
                    static_cast<int>(lightingMaterial->GetFeature()), static_cast<int>(lightingMaterial->GetType()),
                    lightingMaterial->diffuseRenderTargetSourceIndex);
            } else {
                sample.log.surface += " lighting-material=unavailable";
            }

            if (auto* primary = diffuse ? diffuse : base) {
                sample.primary.reset(primary);
                sample.primaryName = ObjectName(primary);
                sample.textureRole = diffuse == base ? "base/diffuse" : (diffuse ? "diffuse" : "base");
                if (base && diffuse && base != diffuse) {
                    sample.other.reset(base);
                    sample.otherName = ObjectName(base);
                }
            } else {
                sample.log.layout += " layout-verified=false reason=\"screen has no base or diffuse texture\"";
            }
        }

        void InspectRenderSurface(ViewSample& sample)
        {
            if (!sample.primary) return;
            sample.renderer = sample.primary->rendererTexture;
            const auto surface = InspectD3D11Surface(sample.renderer);
            sample.log.layout += " " + FormatLayout(sample.textureRole, sample.primaryName, sample.renderer, surface);
            sample.log.surface += " " + FormatSurface(sample.textureRole, surface);
            if (surface.texDesc) sample.d3dTexture = surface.layout->texture;
            if (surface.srvDesc) {
                sample.srv = surface.layout->resourceView;
                sample.srvFormats[0] = surface.srvDesc->Format;
            }
            if (sample.other) {
                const auto* renderer = sample.other->rendererTexture;
                const auto other = InspectD3D11Surface(renderer);
                sample.log.layout += " " + FormatLayout("base", sample.otherName, renderer, other);
                sample.log.surface += " " + FormatSurface("base", other);
                if (other.srvDesc) sample.srvFormats[1] = other.srvDesc->Format;
            }
            sample.log.identity += std::format(" rendererTexture={} ID3D11Texture2D={} ID3D11ShaderResourceView={}",
                sample.renderer, sample.d3dTexture, sample.srv);
        }

        ViewSample Inspect(RE::PlayerCharacter& player, bool firstPerson, std::string_view hand)
        {
            auto* root = player.Get3D(firstPerson);
            auto* screen = root ? root->GetObjectByName("ScalerPhoneScreen") : nullptr;
            auto* handset = root ? root->GetObjectByName("ScalerPhoneHandset") : nullptr;
            auto* geometry = screen ? screen->AsGeometry() : nullptr;
            auto* lighting = FindScreenLighting(geometry);
            ViewSample sample;
            sample.geometry = geometry;
            if (lighting) {
                InspectLighting(sample, *lighting);
            } else {
                const auto* reason = !root ? "view root unavailable" : !screen ? "ScalerPhoneScreen unavailable" :
                    !geometry ? "ScalerPhoneScreen is not BSGeometry" : "no lighting property";
                sample.log.layout = std::format("layout-verified=false reason=\"{}\"", reason);
                sample.log.surface = "unavailable";
            }
            sample.log.identity = std::format(
                "hand={} handset-parent=\"{}\" screen-parent=\"{}\" geometry={} lighting={} material={} diffuseTexture={}",
                hand, ObjectName(handset ? handset->parent : nullptr), ObjectName(screen ? screen->parent : nullptr),
                sample.geometry, static_cast<const void*>(lighting), sample.material, sample.diffuse);
            if (root && !geometry) {
                const auto mounts = std::format(" mount-children=\"WEAPON:[{}]; SHIELD:[{}]\"",
                    DescribeMountChildren(*root, "WEAPON"), DescribeMountChildren(*root, "SHIELD"));
                sample.log.layout += mounts;
                sample.log.identity += mounts;
            }
            return sample;
        }

        void LogChanged(std::string& previousLog, const std::string& currentLog, std::string_view gate, std::string_view subject)
        {
            if (previousLog == currentLog) return;
            spdlog::info("ScalerPhone M5.2a {} {}: {}", gate, subject, currentLog);
            previousLog = currentLog;
        }

        const char* Shared(const void* one, const void* two)
        {
            return one && two ? (one == two ? "true" : "false") : "unavailable";
        }

        std::string DescribeSharing(const ViewSample& first, const ViewSample& third, std::string_view hand)
        {
            if (!first.geometry || !third.geometry) return std::format("hand={} comparison=unavailable", hand);
            return std::format("hand={} material-shared={} texture-shared={} renderer-shared={} d3d-texture-shared={} srv-shared={}",
                hand, Shared(first.material, third.material), Shared(first.diffuse, third.diffuse),
                Shared(first.renderer, third.renderer), Shared(first.d3dTexture, third.d3dTexture), Shared(first.srv, third.srv));
        }

        void InspectRenderEnvironment(const std::array<ViewSample, 2>& samples)
        {
            std::set<DXGI_FORMAT> pendingFormats;
            for (const auto& sample : samples) {
                for (const auto& format : sample.srvFormats) {
                    if (format && !reportedFormats.contains(*format)) pendingFormats.insert(*format);
                }
            }
            if (renderEnvironmentLogged && pendingFormats.empty()) return;

            const auto* manager = RE::BSRenderManager::GetSingleton();
            const auto* data = manager ? &manager->GetRuntimeData() : nullptr;
            const bool dataReadable = ReadableMemory(data, sizeof(RE::BSRenderManager::RUNTIME_DATA));
            auto* forwarder = dataReadable ? data->forwarder : nullptr;
            ComPtr<ID3D11Device> device;
            const auto deviceStatus = QueryD3D11Interface(forwarder, device);
            if (!renderEnvironmentLogged) {
                auto* contextCandidate = dataReadable ? data->context : nullptr;
                const auto* swapChain = dataReadable ? data->swapChain : nullptr;
                ComPtr<ID3D11DeviceContext> context;
                const auto contextStatus = QueryD3D11Interface(contextCandidate, context);
                std::string contextType = "unavailable";
                if (context) {
                    const auto type = context->GetType();
                    switch (type) {
                    case D3D11_DEVICE_CONTEXT_IMMEDIATE: contextType = "Immediate"; break;
                    case D3D11_DEVICE_CONTEXT_DEFERRED: contextType = "Deferred"; break;
                    default: contextType = std::to_string(static_cast<unsigned>(type)); break;
                    }
                }
                const auto* main = RE::Main::GetSingleton();
                const auto createRenderTextureRva = RELOCATION_ID(75507, 77299).offset();
                spdlog::info(
                    "ScalerPhone M5.2a G4 render environment: manager={} runtime-data-readable={} forwarder={} forwarder-present={}"
                    " context={} context-present={} swapChain={} swapChain-present={}"
                    " device-qi={} context-qi={} context-type={} main-thread-id={} current-thread-id={}"
                    " CreateRenderTexture-id=75507/77299 CreateRenderTexture-rva={:#x}",
                    static_cast<const void*>(manager), dataReadable, static_cast<const void*>(forwarder), forwarder != nullptr,
                    static_cast<const void*>(contextCandidate), contextCandidate != nullptr, static_cast<const void*>(swapChain), swapChain != nullptr,
                    FormatHResult(deviceStatus), FormatHResult(contextStatus),
                    contextType, main ? main->threadID : 0, GetCurrentThreadId(), createRenderTextureRva);
                if (device) {
                    const auto flags = device->GetCreationFlags();
                    spdlog::info("ScalerPhone M5.2a G4 device: feature-level={:#06x} creation-flags={:#010x} BGRA_SUPPORT={}",
                        static_cast<unsigned>(device->GetFeatureLevel()), flags, (flags & D3D11_CREATE_DEVICE_BGRA_SUPPORT) != 0);
                } else {
                    spdlog::info("ScalerPhone M5.2a G4 device: feature-level=unavailable creation-flags=unavailable BGRA_SUPPORT=unavailable");
                }
                renderEnvironmentLogged = true;
            }
            for (const auto format : pendingFormats) {
                UINT support{};
                const auto status = device ? device->CheckFormatSupport(format, &support) : deviceStatus;
                if (SUCCEEDED(status)) {
                    spdlog::info("ScalerPhone M5.2a G4 CheckFormatSupport: Format={} support={:#010x} TEXTURE2D={} SHADER_SAMPLE={} MIP_AUTOGEN={}",
                        FormatDxgiFormat(format), support, (support & D3D11_FORMAT_SUPPORT_TEXTURE2D) != 0,
                        (support & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) != 0, (support & D3D11_FORMAT_SUPPORT_MIP_AUTOGEN) != 0);
                } else {
                    spdlog::info("ScalerPhone M5.2a G4 CheckFormatSupport: Format={} status={} support=unavailable",
                        FormatDxgiFormat(format), FormatHResult(status));
                }
                reportedFormats.insert(format);
            }
        }
    }

    void CaptureView(RE::PlayerCharacter* player, const HudSnapshot& snapshot, PhoneHud::Clock::time_point now)
    {
        static const auto directory = CaptureDirectory();
        if (!player || now < nextCapture) return;
        nextCapture = now + std::chrono::milliseconds(250);
        try {
            open = true;
            const auto* handset = RuntimeDetail::handset;
            const auto* left = player->GetEquippedObject(true);
            const auto* right = player->GetEquippedObject(false);
            const bool leftPhone = handset && left == handset;
            const bool rightPhone = handset && right == handset;
            const auto* hand = leftPhone ? (rightPhone ? "both" : "left") : (rightPhone ? "right" : "none");
            const auto state = player->AsActorState()->GetWeaponState();
            LogChanged(equipmentLog, std::format(
                "hand={} handset-form={:#010x} left-form={:#010x} left-is-phone={} right-form={:#010x} right-is-phone={} weapon-state={}",
                hand, handset ? handset->GetFormID() : 0, left ? left->GetFormID() : 0, leftPhone,
                right ? right->GetFormID() : 0, rightPhone, static_cast<unsigned>(state)), "G3", "equipment");

            std::optional capture{RenderCapture{{Inspect(*player, true, hand), Inspect(*player, false, hand)}, hand,
                captureGeneration}};
            {
                const std::lock_guard lock(captureMutex);
                pendingCapture.swap(capture);
            }

            if (!directory.empty()) {
                auto frame = snapshot;
                frame.feedbackAgeMs = frame.feedbackAgeMs >= 0 && frame.feedbackAgeMs < 220 ? 0 : 999;
                if (frame.feedbackAgeMs == 999) frame.feedback = 0;
                if (previous != frame) {
                    SaveBitmap(directory / "ScreenSnapshot.bmp", DrawScreen(frame, redesignSize), redesignSize);
                    previous = std::move(frame);
                }
            }
            captureError.reset();
        } catch (const std::exception& error) {
            if (!captureError || *captureError != error.what()) {
                spdlog::warn("ScalerPhone M5.2a capture failed: {}", error.what());
                captureError = error.what();
            }
        }
    }

    void CaptureRenderView() noexcept
    {
        std::optional<RenderCapture> capture;
        {
            const std::lock_guard lock(captureMutex);
            capture.swap(pendingCapture);
        }
        if (!capture) return;
        try {
            if (observedGeneration != capture->generation) {
                observedGeneration = capture->generation;
                views = {};
                sharingLog.clear();
                renderEnvironmentLogged = false;
                reportedFormats.clear();
            }
            auto& samples = capture->samples;
            for (std::size_t i = 0; i < samples.size(); ++i) {
                const auto view = i == 0 ? "1P" : "3P";
                InspectRenderSurface(samples[i]);
                LogChanged(views[i].layout, samples[i].log.layout, "G1", view);
                LogChanged(views[i].surface, samples[i].log.surface, "G2", view);
                LogChanged(views[i].identity, samples[i].log.identity, "G3", view);
            }
            LogChanged(sharingLog, DescribeSharing(samples[0], samples[1], capture->hand), "G3", "1P/3P");
            InspectRenderEnvironment(samples);
        } catch (const std::exception& error) {
            spdlog::debug("ScalerPhone M5.2a draw capture failed: {}", error.what());
        }
    }

    void EndCapture()
    {
        if (!open) return;
        open = false;
        ++captureGeneration;
        std::optional<RenderCapture> retired;
        {
            const std::lock_guard lock(captureMutex);
            retired.swap(pendingCapture);
        }
        previous.reset();
        equipmentLog.clear();
        captureError.reset();
        nextCapture = {};
        spdlog::info("ScalerPhone M5.2a capture ended");
    }
}
