#include "ScreenFrame.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <d3d11.h>
#include <d3d11on12.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include "DynamicScreenBridge.h"
#include "ScreenProbeDiag.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace
{
    using Microsoft::WRL::ComPtr;
    using namespace ScalerPhone;
    using namespace Screen;

    void Check(HRESULT result, const char* step)
    {
        if (FAILED(result)) throw std::runtime_error(std::format("{} failed ({:#010x})", step, static_cast<unsigned>(result)));
    }

    void Verify(bool passed, const char* message)
    {
        if (!passed) throw std::runtime_error(message);
    }

    bool MatchesPlane(const Pixels& rendered, const Pixels& source)
    {
        return std::equal(rendered.begin(), rendered.end(), source.begin(), source.end(), [](auto a, auto b) {
            for (unsigned shift : {0u, 8u, 16u, 24u}) {
                if (std::abs(static_cast<int>((a >> shift) & 255u) - static_cast<int>((b >> shift) & 255u)) > 1) return false;
            }
            return true;
        });
    }

    struct Probe
    {
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        SurfaceSize size;
        bool warp{};

        explicit Probe(SurfaceSize dimensions) : size(dimensions)
        {
            constexpr auto level = D3D_FEATURE_LEVEL_11_0;
            const auto create = [&](D3D_DRIVER_TYPE driver) {
                return D3D11CreateDevice(nullptr, driver, nullptr, 0,
                    &level, 1, D3D11_SDK_VERSION, device.ReleaseAndGetAddressOf(), nullptr, context.ReleaseAndGetAddressOf());
            };
            if (FAILED(create(D3D_DRIVER_TYPE_HARDWARE))) {
                warp = true;
                Check(create(D3D_DRIVER_TYPE_WARP), "D3D11CreateDevice WARP");
            }
        }

        Probe(SurfaceSize dimensions, ComPtr<ID3D11Device> suppliedDevice, ComPtr<ID3D11DeviceContext> suppliedContext) :
            device(std::move(suppliedDevice)), context(std::move(suppliedContext)), size(dimensions), warp(true) {}

        ComPtr<ID3D11Texture2D> Texture(unsigned mips, unsigned bindings, bool staging = false,
            DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) const
        {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = size.width;
            desc.Height = size.height;
            desc.MipLevels = mips;
            desc.ArraySize = 1;
            desc.Format = format;
            desc.SampleDesc.Count = 1;
            desc.Usage = staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT;
            desc.BindFlags = bindings;
            desc.CPUAccessFlags = staging ? D3D11_CPU_ACCESS_READ : 0;
            ComPtr<ID3D11Texture2D> texture;
            Check(device->CreateTexture2D(&desc, nullptr, &texture), "CreateTexture2D");
            return texture;
        }

        void Upload(ID3D11Texture2D* texture, const std::vector<Pixels>& levels) const
        {
            for (unsigned i = 0; i < levels.size(); ++i) {
                const unsigned rowPitch = std::max(1u, size.width >> i) * sizeof(std::uint32_t);
                context->UpdateSubresource(texture, i, nullptr, levels[i].data(), rowPitch, 0);
            }
        }

        Pixels ReadMip(ID3D11Texture2D* staging, unsigned mip) const
        {
            D3D11_MAPPED_SUBRESOURCE data{};
            const auto w = std::max(1u, size.width >> mip);
            const auto h = std::max(1u, size.height >> mip);
            Pixels output(w * h);
            Check(context->Map(staging, mip, D3D11_MAP_READ, 0, &data), "Map staging texture");
            for (unsigned y = 0; y < h; ++y) {
                std::memcpy(output.data() + y * w, static_cast<const std::byte*>(data.pData) + y * data.RowPitch,
                    w * sizeof(std::uint32_t));
            }
            context->Unmap(staging, mip);
            return output;
        }

        void VerifyMips(ID3D11Texture2D* texture, ID3D11Texture2D* staging, const std::vector<Pixels>& expected) const
        {
            context->CopyResource(staging, texture);
            for (unsigned i = 0; i < expected.size(); ++i) {
                Verify(ReadMip(staging, i) == expected[i], "texture mip did not match upload");
            }
        }
    };

    ULONG RefCount(IUnknown* object)
    {
        object->AddRef();
        return object->Release();
    }

    void VerifyDynamicSwap(const Probe& probe, DXGI_FORMAT format, unsigned cycles)
    {
        using namespace Diagnostics;
        const auto [width, height] = probe.size;
        auto initial = BuildMipChain(DrawGrid(probe.size), probe.size);
        const auto count = static_cast<unsigned>(initial.size());
        // Give each original mip a distinct marker, independent of downsampling.
        for (unsigned mip = 0; mip < count; ++mip) initial[mip][0] = 0x7F456700u + mip;
        const auto first = BuildMipChain(Pixels(std::size_t{width} * height, 0xFF4D287Au), probe.size);
        const auto update = BuildMipChain(Pixels(std::size_t{width} * height, 0xFF843551u), probe.size);
        const bool rgba = format == DXGI_FORMAT_R8G8B8A8_UNORM || format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        const auto expectedFirst = rgba ? BuildMipChain(Pixels(std::size_t{width} * height, 0xFF7A284Du), probe.size) : first;
        const auto expectedUpdate = rgba ? BuildMipChain(Pixels(std::size_t{width} * height, 0xFF513584u), probe.size) : update;

        auto original = probe.Texture(count, D3D11_BIND_SHADER_RESOURCE, false, format);
        ComPtr<ID3D11ShaderResourceView> originalView;
        Check(probe.device->CreateShaderResourceView(original.Get(), nullptr, &originalView), "Create static DDS SRV");
        auto readback = probe.Texture(count, 0, true, format);
        probe.Upload(original.Get(), initial);
        RendererDataLayout layout{original.Get(), 0x1234, originalView.Get(), 0, 0, 1, 2, 3, 4, 5};
        const auto originalLayout = layout;
        const auto inspected = InspectD3D11Surface(&layout);
        Verify(inspected.Verified(), "static DDS fixture did not pass inspection");
        const auto originalRefs = RefCount(original.Get());
        const auto viewRefs = RefCount(originalView.Get());
        const auto deviceRefs = RefCount(probe.device.Get());
        const auto contextRefs = RefCount(probe.context.Get());
        const auto verifyLayout = [&] {
            Verify(std::memcmp(&layout, &originalLayout, sizeof(layout)) == 0, "renderer layout changed");
        };
        const auto verifyRefs = [&] {
            Verify(RefCount(original.Get()) == originalRefs && RefCount(originalView.Get()) == viewRefs &&
                RefCount(probe.device.Get()) == deviceRefs && RefCount(probe.context.Get()) == contextRefs,
                "screen bridge leaked a COM reference");
        };

        DynamicTextureSwap swap;
        const auto install = [&] { return swap.Install(&layout, inspected, probe.device.Get(), probe.context.Get(), first); };
        for (unsigned cycle = 0; cycle < cycles; ++cycle) {
            Verify(install(), "in-place screen install failed");
            verifyLayout();
            if (cycle == 0 || cycle == cycles - 1) probe.VerifyMips(original.Get(), readback.Get(), expectedFirst);
            Verify(swap.Upload(&layout, probe.device.Get(), probe.context.Get(), update), "in-place screen upload failed");
            verifyLayout();
            if (cycle == 0 || cycle == cycles - 1) probe.VerifyMips(original.Get(), readback.Get(), expectedUpdate);
            Verify(swap.Restore() && swap.Restore() && !swap.Active(), "GPU restore was not idempotent");
            verifyLayout();
            probe.VerifyMips(original.Get(), readback.Get(), initial);
            verifyRefs();
        }

        Verify(install(), "renderer-change fixture could not install");
        auto alias = layout;
        Verify(swap.Upload(&alias, probe.device.Get(), probe.context.Get(), update),
            "renderer wrapper changed around the same texture; live pixels must stay bound");
        probe.VerifyMips(original.Get(), readback.Get(), expectedUpdate);
        RendererDataLayout replacement{};
        Verify(!swap.Check(&replacement, probe.device.Get(), probe.context.Get()) && swap.Failed(),
            "renderer replacement did not invalidate the active capture");
        // The draw consumer restores the retired surface and immediately
        // installs the retained pixels on an independent perspective texture.
        Verify(swap.Restore(), "pinned original could not restore after renderer replacement");
        auto nextTexture = probe.Texture(count, D3D11_BIND_SHADER_RESOURCE, false, format);
        ComPtr<ID3D11ShaderResourceView> nextView;
        Check(probe.device->CreateShaderResourceView(nextTexture.Get(), nullptr, &nextView), "Create replacement SRV");
        auto nextOriginal = initial;
        nextOriginal.front().front() ^= 0x00FFFFFFu;
        probe.Upload(nextTexture.Get(), nextOriginal);
        auto nextLayout = layout;
        nextLayout.texture = nextTexture.Get();
        nextLayout.resourceView = nextView.Get();
        swap.ResetSession();
        Verify(swap.Install(&nextLayout, InspectD3D11Surface(&nextLayout), probe.device.Get(), probe.context.Get(), update),
            "cached frame could not install during a different-texture handoff");
        probe.VerifyMips(nextTexture.Get(), readback.Get(), expectedUpdate);
        Verify(swap.Restore(), "new binding failed to recover its own original texture");
        probe.VerifyMips(nextTexture.Get(), readback.Get(), nextOriginal);
        nextView.Reset();
        nextTexture.Reset();
        Verify(install(), "second renderer-change fixture could not install");
        Verify(!swap.Check(&replacement, probe.device.Get(), probe.context.Get()) && swap.Failed(),
            "empty renderer unexpectedly retained the capture");
        Verify(swap.Restore(), "restoring after an invalid renderer failed");
        verifyLayout();
        Verify(!replacement.texture && !replacement.resourceView, "replacement renderer was modified");
        probe.VerifyMips(original.Get(), readback.Get(), initial);
        verifyRefs();
        Verify(!install(), "failed session installed again before reset");
        swap.ResetSession();

        Verify(install(), "device-change fixture could not install");
        Verify(!swap.Check(&layout, nullptr, probe.context.Get()) && swap.Failed(),
            "missing current device did not invalidate the active capture");
        Verify(swap.Restore(), "pinned device could not restore original mips");
        verifyLayout();
        probe.VerifyMips(original.Get(), readback.Get(), initial);
        verifyRefs();

        swap.ResetSession();
        Verify(install(), "could not install for the release-only path");
        Verify(!swap.Restore(false) && !swap.Active(), "obsolete context did not release its capture");
        Verify(swap.Restore(false), "repeated release touched a retired capture");
        probe.VerifyMips(original.Get(), readback.Get(), expectedFirst);
        verifyLayout();
        verifyRefs();

        std::cout << std::format("PASS D3D11 {} {}x{} {}: {} in-place cycles, all {} mips restored, engine pointers and COM counts unchanged\n",
            probe.warp ? "WARP" : "hardware", width, height, FormatDxgiFormat(format), cycles, count);
    }

    struct RestoreFixture
    {
        const Probe& probe;
        std::vector<Pixels> initial, dynamic;
        ComPtr<ID3D11Texture2D> texture, readback;
        ComPtr<ID3D11ShaderResourceView> view;
        Diagnostics::RendererDataLayout layout{};
        Diagnostics::SurfaceInspection inspected;

        explicit RestoreFixture(const Probe& owner) : probe(owner)
        {
            const auto pixels = std::size_t{probe.size.width} * probe.size.height;
            initial = BuildMipChain(Pixels(pixels, 0xFF456789u), probe.size);
            dynamic = BuildMipChain(Pixels(pixels, 0xFF4D287Au), probe.size);
            for (unsigned mip = 0; mip < initial.size(); ++mip) initial[mip][0] = 0x7F456700u + mip;
            const auto mips = static_cast<unsigned>(initial.size());
            texture = probe.Texture(mips, D3D11_BIND_SHADER_RESOURCE);
            readback = probe.Texture(mips, 0, true);
            Check(probe.device->CreateShaderResourceView(texture.Get(), nullptr, &view), "Create recovery fixture SRV");
            probe.Upload(texture.Get(), initial);
            layout.texture = texture.Get();
            layout.resourceView = view.Get();
            inspected = Diagnostics::InspectD3D11Surface(&layout);
            Verify(inspected.Verified(), "recovery fixture failed layout inspection");
        }

        bool Install(DynamicTextureSwap& swap)
        {
            return swap.Install(&layout, inspected, probe.device.Get(), probe.context.Get(), dynamic);
        }

        std::array<ULONG, 4> References() const
        {
            return {RefCount(texture.Get()), RefCount(view.Get()), RefCount(probe.device.Get()), RefCount(probe.context.Get())};
        }

        void VerifyMips(const std::vector<Pixels>& expected) const
        {
            probe.VerifyMips(texture.Get(), readback.Get(), expected);
        }
    };

    void VerifyDeferredRestore(const Probe& probe)
    {
        using Result = DynamicTextureSwap::RestoreResult;
        RestoreFixture screen(probe);
        RestoreFixture otherTexture(probe);
        const Probe otherDevice(probe.size);
        RestoreFixture otherScreen(otherDevice);
        otherTexture.probe.Upload(otherTexture.texture.Get(), otherTexture.dynamic);
        otherScreen.probe.Upload(otherScreen.texture.Get(), otherScreen.dynamic);
        DynamicTextureSwap swap;
        const auto originalRefs = screen.References();
        const auto otherTextureRefs = otherTexture.References();
        const auto otherScreenRefs = otherScreen.References();
        auto* device = probe.device.Get();
        auto* context = probe.context.Get();

        for (std::uint64_t generation : {1u, 3u, 5u}) {
            Verify(screen.Install(swap), "transient restore fixture could not install");
            screen.VerifyMips(screen.dynamic);
            auto* frameDevice = generation == 3 ? device : nullptr;
            auto* frameContext = generation == 1 ? context : nullptr;
            Verify(swap.Retire(generation, frameDevice, frameContext) == Result::pending &&
                swap.PendingGeneration() == generation && swap.PendingTexture() == screen.texture.Get() &&
                !swap.Active(), "transient retire lost the original capture");
            Verify(!swap.Restore(), "pending restore accepted an unverified immediate copy");
            screen.VerifyMips(screen.dynamic);

            if (generation == 5) {
                const auto pendingRefs = screen.References();
                for (std::uint64_t next = 6; next < 70; ++next) {
                    swap.ResetSession();
                    Verify(!screen.Install(swap) && !swap.Failed(), "pending restore let a newer session back up dynamic pixels");
                    Verify(!swap.Upload(&screen.layout, device, context, screen.dynamic), "retired generation accepted an upload");
                    Verify(swap.Retire(next, nullptr, nullptr) == Result::pending &&
                        swap.RetryRestore(screen.layout.texture, nullptr, nullptr) == Result::pending &&
                        swap.PendingGeneration() == generation && screen.References() == pendingRefs,
                        "repeated unavailability changed the pending owner or retained more references");
                }
                Verify(swap.RetryRestore(nullptr, device, context) == Result::pending,
                    "unavailable texture identity prematurely discarded or restored the capture");
            }

            Verify(swap.RetryRestore(screen.layout.texture, device, context) == Result::restored &&
                !swap.PendingGeneration(), "returning device/context did not restore the original texture");
            screen.VerifyMips(screen.initial);
            Verify(screen.References() == originalRefs, "restoration retained COM references");
            Verify(screen.Install(swap), "new generation could not install on the recovered texture");
            screen.VerifyMips(screen.dynamic);
            Verify(swap.Retire(generation + 1, device, context) == Result::restored,
                "new generation did not restore its capture");
            screen.VerifyMips(screen.initial);
            Verify(screen.References() == originalRefs, "subsequent session leaked COM references");
        }

        const auto defer = [&](std::uint64_t generation) {
            screen.probe.Upload(screen.texture.Get(), screen.initial);
            Verify(screen.Install(swap) && swap.Retire(generation, device, nullptr) == Result::pending,
                "discard fixture could not stage recovery");
        };
        const auto verifyDiscarded = [&] {
            Verify(!swap.PendingGeneration() && !swap.Active(), "discard path kept a capture");
            Verify(swap.RetryRestore(screen.layout.texture, device, context) == Result::discarded,
                "discarded capture was later restored");
            screen.VerifyMips(screen.dynamic);
            otherTexture.VerifyMips(otherTexture.dynamic);
            otherScreen.VerifyMips(otherScreen.dynamic);
            Verify(screen.References() == originalRefs && otherTexture.References() == otherTextureRefs &&
                otherScreen.References() == otherScreenRefs, "discard path retained COM references");
        };

        defer(70);
        Verify(swap.RetryRestore(screen.layout.texture, otherDevice.device.Get(), otherDevice.context.Get()) == Result::discarded,
            "replacement device kept the old capture despite matching texture identity");
        verifyDiscarded();

        defer(71);
        const auto originalLayout = screen.layout;
        screen.layout = otherTexture.layout;
        Verify(swap.RetryRestore(screen.layout.texture, device, context) == Result::discarded,
            "same renderer with a different texture did not discard the old capture");
        screen.layout = originalLayout;
        verifyDiscarded();

        defer(72);
        Verify(!swap.Restore(false), "explicit clear reported a GPU restore");
        verifyDiscarded();
        std::cout << "PASS deferred D3D11 restore: all mips, safe reuse, identity discard, clear, and one retained capture\n";
    }

    void VerifyRemovedDeviceRestore()
    {
        using Result = DynamicTextureSwap::RestoreResult;
        // Remove an isolated WARP device through its D3D12 backing device. The
        // D3D11On12 device reports real removal without resetting the desktop GPU.
        ComPtr<IDXGIFactory4> factory;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<ID3D12Device> backingDevice;
        Check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "Create removal fixture DXGI factory");
        Check(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)), "Find WARP adapter for removal fixture");
        Check(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&backingDevice)),
            "Create removal fixture D3D12 device");
        ComPtr<ID3D12Device5> removable;
        const auto removalInterface = backingDevice.As(&removable);
        if (removalInterface == E_NOINTERFACE) {
            std::cout << "SKIP real D3D11 device removal: WARP lacks ID3D12Device5\n";
            return;
        }
        Check(removalInterface, "Query removable WARP device");
        ComPtr<ID3D12CommandQueue> queue;
        D3D12_COMMAND_QUEUE_DESC desc{};
        Check(backingDevice->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)), "Create removal fixture command queue");
        IUnknown* queues[]{queue.Get()};
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        Check(D3D11On12CreateDevice(backingDevice.Get(), 0, nullptr, 0, queues, 1, 0, &device, &context, nullptr),
            "Create removable D3D11On12 device");
        const Probe probe({64, 32}, std::move(device), std::move(context));
        RestoreFixture screen(probe);
        RestoreFixture retiringScreen(probe);
        DynamicTextureSwap swap, retiringSwap;
        const auto originalRefs = screen.References();
        const auto retiringRefs = retiringScreen.References();
        Verify(screen.Install(swap) && retiringScreen.Install(retiringSwap), "device removal fixture could not install");
        screen.VerifyMips(screen.dynamic);
        retiringScreen.VerifyMips(retiringScreen.dynamic);
        Verify(swap.Retire(1, probe.device.Get(), nullptr) == Result::pending, "device removal fixture did not defer");

        removable->RemoveDevice();
        Verify(probe.device->GetDeviceRemovedReason() == DXGI_ERROR_DEVICE_REMOVED,
            "D3D11On12 did not report actual device removal");
        Verify(swap.RetryRestore(screen.layout.texture, nullptr, nullptr) == Result::discarded && !swap.PendingGeneration(),
            "device removal was treated as transient on a pending capture");
        Verify(retiringSwap.Retire(2, nullptr, nullptr) == Result::discarded &&
            !retiringSwap.PendingGeneration() && !retiringSwap.Active(), "removed device entered pending restore at retirement");
        Verify(screen.References() == originalRefs && retiringScreen.References() == retiringRefs,
            "removed device kept the D3D11 texture, view, device or context pinned");
        std::cout << "PASS actual WARP D3D11On12 device removal discards active and pending captures\n";
    }

    void VerifyIncompatibleTextures(const Probe& probe)
    {
        using namespace Diagnostics;
        const Pixels pixels(std::size_t{probe.size.width} * probe.size.height, 0xFF834551u);
        const auto mips = BuildMipChain(pixels, probe.size);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = probe.size.width;
        desc.Height = probe.size.height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA data{pixels.data(), desc.Width * static_cast<UINT>(sizeof(Pixels::value_type)), 0};
        ComPtr<ID3D11Texture2D> immutable;
        Check(probe.device->CreateTexture2D(&desc, &data, &immutable), "Create immutable DDS fixture");
        auto compressed = probe.Texture(1, D3D11_BIND_SHADER_RESOURCE, false, DXGI_FORMAT_BC7_UNORM_SRGB);
        const auto verifyRejected = [&](ID3D11Texture2D* texture, std::string_view reason) {
            ComPtr<ID3D11ShaderResourceView> view;
            Check(probe.device->CreateShaderResourceView(texture, nullptr, &view), "Create rejected DDS SRV fixture");
            RendererDataLayout layout{texture, 0x1234, view.Get(), 0, 0, 1, 2, 3, 4, 5};
            const auto originalLayout = layout;
            const auto surface = InspectD3D11Surface(&layout);
            Verify(surface.Verified(), "rejection fixture failed layout inspection");
            const auto originalRefs = RefCount(texture);
            const auto viewRefs = RefCount(view.Get());
            DynamicTextureSwap swap;
            Verify(!swap.Install(&layout, surface, probe.device.Get(), probe.context.Get(), mips) &&
                swap.Failed() && !swap.Active() && swap.FailureReason().find(reason) != std::string_view::npos,
                "incompatible texture did not fail its in-place upload gate");
            Verify(std::memcmp(&layout, &originalLayout, sizeof(layout)) == 0 &&
                RefCount(texture) == originalRefs && RefCount(view.Get()) == viewRefs,
                "rejected texture changed layout or leaked a COM reference");
        };
        verifyRejected(immutable.Get(), "DEFAULT");
        verifyRejected(compressed.Get(), "format");
        auto readback = probe.Texture(1, 0, true, desc.Format);
        probe.VerifyMips(immutable.Get(), readback.Get(), {pixels});
        std::cout << "PASS IMMUTABLE and BC7 DDS rejected safely\n";
    }

    void VerifySurfaceDiagnostics(const Probe& probe, ID3D11Texture2D* texture,
        ID3D11ShaderResourceView* view, unsigned mips)
    {
        using namespace Diagnostics;
        Verify(FormatDxgiFormat(DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) == "B8G8R8A8_UNORM_SRGB" &&
            FormatDxgiFormat(DXGI_FORMAT_BC7_TYPELESS) == "BC7_TYPELESS" &&
            FormatDxgiFormat(static_cast<DXGI_FORMAT>(999)) == "999", "DXGI format names or fallback are wrong");
        Verify(FormatD3D11Usage(D3D11_USAGE_DYNAMIC) == "DYNAMIC" &&
            FormatD3D11Usage(D3D11_USAGE_STAGING) == "STAGING", "D3D11 Usage names are wrong");

        RendererDataLayout layout{};
        layout.texture = texture;
        layout.resourceView = view;
        layout.width = static_cast<std::uint16_t>(probe.size.width);
        layout.height = static_cast<std::uint16_t>(probe.size.height);
        const auto matching = InspectD3D11Surface(&layout);
        Verify(matching.Verified() && matching.texDesc && matching.srvDesc, "matching D3D11 surface failed layout validation");
        Verify(matching.texDesc->Width == probe.size.width && matching.texDesc->Height == probe.size.height &&
            matching.texDesc->Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB && matching.texDesc->MipLevels == mips,
            "texture description disagrees with the fixture");
        Verify(matching.srvDesc->Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB &&
            GetSrvMipRange(*matching.srvDesc) == SrvMipRange{0u, mips}, "SRV description disagrees with the fixture");

        auto staticDds = layout;
        staticDds.width = 0;
        staticDds.height = 0;
        Verify(InspectD3D11Surface(&staticDds).Verified(), "Skyrim static DDS with zero layout dimensions was rejected");
        staticDds.height = layout.height;
        Verify(InspectD3D11Surface(&staticDds).failure == SurfaceFailure::differentDimensions,
            "a partially zero layout passed validation");

        auto typelessDesc = *matching.texDesc;
        typelessDesc.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;
        typelessDesc.ArraySize = 2;
        ComPtr<ID3D11Texture2D> typeless;
        Check(probe.device->CreateTexture2D(&typelessDesc, nullptr, &typeless), "Create typeless texture array");
        D3D11_SHADER_RESOURCE_VIEW_DESC subViewDesc{};
        subViewDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        subViewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        subViewDesc.Texture2DArray = {1, 2, 0, 2};
        ComPtr<ID3D11ShaderResourceView> subView;
        Check(probe.device->CreateShaderResourceView(typeless.Get(), &subViewDesc, &subView), "Create sRGB array SRV");
        auto typelessLayout = layout;
        typelessLayout.texture = typeless.Get();
        typelessLayout.resourceView = subView.Get();
        const auto typedView = InspectD3D11Surface(&typelessLayout);
        Verify(typedView.Verified() && typedView.texDesc->Format == DXGI_FORMAT_R8G8B8A8_TYPELESS &&
            typedView.srvDesc->Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB &&
            typedView.srvDesc->ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2DARRAY &&
            GetSrvMipRange(*typedView.srvDesc) == SrvMipRange{1u, 2u}, "typed SRV format or array mip window was lost");

        D3D11_SHADER_RESOURCE_VIEW_DESC msaa{};
        msaa.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
        Verify(!GetSrvMipRange(msaa), "multisampled SRV reported a mip range");

        auto other = probe.Texture(mips, D3D11_BIND_SHADER_RESOURCE);
        layout.texture = other.Get();
        Verify(InspectD3D11Surface(&layout).failure == SurfaceFailure::differentResource,
            "an identically described but unrelated texture passed layout validation");
        layout.texture = texture;
        --layout.width;
        Verify(InspectD3D11Surface(&layout).failure == SurfaceFailure::differentDimensions,
            "a wrong renderer width passed layout validation");
        ++layout.width;
        --layout.height;
        Verify(InspectD3D11Surface(&layout).failure == SurfaceFailure::differentDimensions,
            "a wrong renderer height passed layout validation");
        ++layout.height;

        layout.texture = reinterpret_cast<ID3D11Texture2D*>(probe.device.Get());
        const auto wrongInterface = InspectD3D11Surface(&layout);
        Verify(wrongInterface.failure == SurfaceFailure::textureInterface && wrongInterface.textureQI == E_NOINTERFACE &&
            wrongInterface.srvDesc.has_value(), "texture interface mismatch obscured the usable SRV");
        layout.texture = texture;
        layout.resourceView = nullptr;
        const auto missingView = InspectD3D11Surface(&layout);
        Verify(missingView.failure == SurfaceFailure::srvInterface && missingView.srvQI == E_POINTER &&
            missingView.texDesc.has_value(), "missing SRV obscured the usable texture");

        void* noAccess = VirtualAlloc(nullptr, 1, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
        Verify(noAccess != nullptr, "cannot allocate the unreadable fixture");
        const auto unreadable = InspectD3D11Surface(noAccess);
        layout.texture = static_cast<ID3D11Texture2D*>(noAccess);
        const auto unreadableTexture = InspectD3D11Surface(&layout);
        const auto freed = VirtualFree(noAccess, 0, MEM_RELEASE);
        Verify(freed != 0 && unreadable.failure == SurfaceFailure::unreadableLayout &&
            unreadableTexture.textureQI == HRESULT_FROM_WIN32(ERROR_NOACCESS), "a protected address passed the readability check");
    }

    ComPtr<ID3DBlob> Shader(const char* entry, const char* profile)
    {
        constexpr char source[] = R"(
            struct Vertex { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
            Vertex Plane(uint id : SV_VertexID) {
                const float2 corners[6] = {
                    float2(0,0), float2(1,0), float2(0,1),
                    float2(1,0), float2(1,1), float2(0,1)
                };
                Vertex v;
                v.uv = corners[id];
                v.pos = float4(v.uv.x * 2 - 1, 1 - v.uv.y * 2, 0, 1);
                return v;
            }
            Texture2D display : register(t0);
            SamplerState screenSampler : register(s0);
            float4 Paint(Vertex v) : SV_Target { return display.SampleLevel(screenSampler, v.uv, 0); }
        )";
        ComPtr<ID3DBlob> code;
        Check(D3DCompile(source, sizeof(source) - 1, "ScreenTextureProbe", nullptr, nullptr, entry, profile,
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, nullptr), "D3DCompile screen shader");
        return code;
    }

    Pixels SampleOnPlane(const Probe& probe, ID3D11ShaderResourceView* view)
    {
        const auto vs = Shader("Plane", "vs_5_0");
        const auto ps = Shader("Paint", "ps_5_0");
        ComPtr<ID3D11VertexShader> vertex;
        ComPtr<ID3D11PixelShader> pixel;
        Check(probe.device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vertex), "CreateVertexShader");
        Check(probe.device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &pixel), "CreatePixelShader");
        auto target = probe.Texture(1, D3D11_BIND_RENDER_TARGET);
        auto readback = probe.Texture(1, 0, true);
        ComPtr<ID3D11RenderTargetView> rtv;
        Check(probe.device->CreateRenderTargetView(target.Get(), nullptr, &rtv), "CreateRenderTargetView");

        D3D11_SAMPLER_DESC samplerDesc{};
        samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
        samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        ComPtr<ID3D11SamplerState> sampler;
        Check(probe.device->CreateSamplerState(&samplerDesc, &sampler), "CreateSamplerState");
        D3D11_RASTERIZER_DESC rasterDesc{};
        rasterDesc.FillMode = D3D11_FILL_SOLID;
        rasterDesc.CullMode = D3D11_CULL_NONE;
        rasterDesc.DepthClipEnable = TRUE;
        ComPtr<ID3D11RasterizerState> raster;
        Check(probe.device->CreateRasterizerState(&rasterDesc, &raster), "CreateRasterizerState");

        const D3D11_VIEWPORT viewport{0, 0, static_cast<float>(probe.size.width), static_cast<float>(probe.size.height), 0, 1};
        probe.context->RSSetState(raster.Get());
        probe.context->RSSetViewports(1, &viewport);
        probe.context->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
        probe.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        probe.context->VSSetShader(vertex.Get(), nullptr, 0);
        probe.context->PSSetShader(pixel.Get(), nullptr, 0);
        probe.context->PSSetShaderResources(0, 1, &view);
        probe.context->PSSetSamplers(0, 1, sampler.GetAddressOf());
        probe.context->Draw(6, 0);
        probe.context->ClearState();
        probe.context->CopyResource(readback.Get(), target.Get());
        return probe.ReadMip(readback.Get(), 0);
    }
}

int wmain(int argc, wchar_t** argv)
{
    const bool bridge = argc == 2 && std::wstring_view(argv[1]) == L"--bridge";
    const bool baseline = argc == 3 && std::wstring_view(argv[2]) == L"--baseline";
    if (!bridge && ((!baseline && argc != 2) || !std::filesystem::is_directory(argv[1]))) {
        std::cerr << "Usage: ScalerPhoneScreenTextureTest <existing output directory> [--baseline]\n"
            "       ScalerPhoneScreenTextureTest --bridge\n";
        return 2;
    }
    try {
        if (bridge) {
            const Probe base(baselineSize);
            VerifyDynamicSwap(base, DXGI_FORMAT_B8G8R8A8_UNORM, 64);
            VerifyDynamicSwap(Probe(redesignSize), DXGI_FORMAT_B8G8R8A8_UNORM, 64);
            for (auto format : {DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB}) {
                VerifyDynamicSwap(base, format, 1);
            }
            VerifyIncompatibleTextures(base);
            VerifyDeferredRestore(base);
            VerifyRemovedDeviceRestore();
            return 0;
        }
        const std::filesystem::path directory(argv[1]);
        const auto size = baseline ? baselineSize : redesignSize;
        const auto [width, height] = size;
        const auto mips = baseline ? 10u : 11u;
        const auto grid = DrawGrid(size);
        const auto gridMips = BuildMipChain(grid, size);
        Verify(gridMips.size() == mips && gridMips.back().size() == 1, "unexpected DDS mip chain");

        HudSnapshot snapshot{};
        snapshot.name = "霜雪";
        snapshot.sex = Sex::female;
        snapshot.actual = 2.50;
        snapshot.estimatedHeightMeters = 4.55;
        snapshot.requested = 2.75;
        snapshot.step = 0.10;
        snapshot.deferredScale = snapshot.awaitingSettle = true;
        snapshot.canGrow = {true, true};
        snapshot.feedback = 1;
        snapshot.feedbackAgeMs = 50;
        snapshot.gameMinutes = 675;
        const auto pending = DrawScreen(snapshot, size);
        snapshot.name = "Whiterun Guard";
        snapshot.sex = Sex::male;
        snapshot.english = true;
        snapshot.actual = 0.50;
        snapshot.estimatedHeightMeters = 0.91;
        snapshot.requested.reset();
        snapshot.deferredScale = snapshot.awaitingSettle = false;
        snapshot.canGrow = {false, true};
        snapshot.feedback = -1;
        const auto smaller = DrawScreen(snapshot, size);
        Verify(pending != smaller, "changed snapshot did not change screen");
        snapshot.paused = true;
        const auto paused = DrawScreen(snapshot, size);
        Verify(smaller != paused, "paused snapshot looks active");
        const auto pendingMips = BuildMipChain(pending, size);
        const auto smallerMips = BuildMipChain(smaller, size);

        Probe probe(size);
        auto texture = probe.Texture(mips, D3D11_BIND_SHADER_RESOURCE);
        auto recovery = probe.Texture(mips, 0);
        auto readback = probe.Texture(mips, 0, true);
        ComPtr<ID3D11ShaderResourceView> view;
        Check(probe.device->CreateShaderResourceView(texture.Get(), nullptr, &view), "CreateShaderResourceView");
        VerifySurfaceDiagnostics(probe, texture.Get(), view.Get(), mips);
        probe.Upload(texture.Get(), gridMips);
        probe.VerifyMips(texture.Get(), readback.Get(), gridMips);
        probe.context->CopyResource(recovery.Get(), texture.Get());
        const auto renderedGrid = SampleOnPlane(probe, view.Get());
        const unsigned corners[]{16u * width + 16, 16u * width + width - 16,
                                 (height - 16) * width + 16, (height - 16) * width + width - 16};
        const std::uint32_t colors[]{0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFF00u};
        for (unsigned index = 0; index < std::size(corners); ++index) {
            Verify(renderedGrid[corners[index]] == colors[index], "screen plane UV orientation mismatch");
        }
        const auto start = std::chrono::steady_clock::now();
        for (unsigned cycle = 0; cycle < 64; ++cycle) {
            probe.Upload(texture.Get(), pendingMips);
            probe.Upload(texture.Get(), smallerMips);
            probe.context->CopyResource(texture.Get(), recovery.Get());
        }
        probe.VerifyMips(texture.Get(), readback.Get(), gridMips);
        const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        probe.Upload(texture.Get(), pendingMips);
        probe.VerifyMips(texture.Get(), readback.Get(), pendingMips);
        SaveBitmap(directory / "Grid_D3D11.bmp", renderedGrid, size);
        const auto renderedPending = SampleOnPlane(probe, view.Get());
        Verify(MatchesPlane(renderedPending, pending), "pending snapshot did not pass through the sRGB shader");
        SaveBitmap(directory / "Pending_D3D11.bmp", renderedPending, size);
        probe.Upload(texture.Get(), smallerMips);
        probe.VerifyMips(texture.Get(), readback.Get(), smallerMips);
        const auto renderedSmaller = SampleOnPlane(probe, view.Get());
        Verify(MatchesPlane(renderedSmaller, smaller), "smaller snapshot did not pass through the sRGB shader");
        SaveBitmap(directory / "Smaller_D3D11.bmp", renderedSmaller, size);
        SaveBitmap(directory / "Paused.bmp", paused, size);
        std::cout << std::format("PASS D3D11 {} {}x{} surface diagnostics, plane UV, all {} mips, state updates, and 64 restore cycles ({:.1f} ms total)\n",
            probe.warp ? "WARP" : "hardware", width, height, mips, elapsed);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
