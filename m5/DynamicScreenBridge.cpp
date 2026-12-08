#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#if defined(SCALERPHONE_GAME_RUNTIME)
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include "ScreenWorker.h"
#include "ScreenSession.h"
#if defined(SCALERPHONE_M5_PROBE)
#include "GameProbe.h"
#endif

#include <array>
#include <atomic>
#include <mutex>
#include <new>
#endif

#include "DynamicScreenBridge.h"

#include <algorithm>
#include <utility>

namespace ScalerPhone::Screen
{
    namespace
    {
        using Diagnostics::RendererDataLayout;
        using Diagnostics::SurfaceInspection;
        using Microsoft::WRL::ComPtr;

        struct Slots
        {
            ID3D11Texture2D* texture;
            ID3D11ShaderResourceView* view;
            bool operator==(const Slots&) const = default;
        };

        constexpr auto textureOffset = offsetof(RendererDataLayout, texture);
        constexpr auto viewOffset = offsetof(RendererDataLayout, resourceView);

        std::optional<Slots> ReadSlots(const void* renderer) noexcept
        {
            if (!Diagnostics::ReadableMemory(renderer, sizeof(RendererDataLayout))) return {};
            const auto* bytes = static_cast<const std::byte*>(renderer);
            Slots slots{};
            std::memcpy(&slots.texture, bytes + textureOffset, sizeof(slots.texture));
            std::memcpy(&slots.view, bytes + viewOffset, sizeof(slots.view));
            return slots;
        }

        bool IsRgba(DXGI_FORMAT format) noexcept
        {
            return format == DXGI_FORMAT_R8G8B8A8_UNORM || format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        }

        bool WriteMips(ID3D11DeviceContext& context, ID3D11Texture2D& texture,
            const D3D11_TEXTURE2D_DESC& desc, std::span<const Pixels> mips) noexcept
        {
            if (mips.size() < desc.MipLevels) return false;
            mips = mips.first(desc.MipLevels);
            for (UINT i = 0; i < desc.MipLevels; ++i) {
                if (mips[i].size() != std::size_t{std::max(1u, desc.Width >> i)} * std::max(1u, desc.Height >> i)) {
                    return false;
                }
            }
            std::vector<Pixels> rgba;
            if (IsRgba(desc.Format)) {
                try {
                    rgba.assign(mips.begin(), mips.end());
                } catch (...) {
                    return false;
                }
                for (auto& mip : rgba) SwapBgraToRgba(mip);
                mips = rgba;
            }
            for (UINT i = 0; i < desc.MipLevels; ++i) {
                const UINT pitch = std::max(1u, desc.Width >> i) * sizeof(Pixels::value_type);
                context.UpdateSubresource(&texture, i, nullptr, mips[i].data(), pitch, 0);
            }
            return true;
        }
    }

    bool DynamicTextureSwap::Fail(std::string_view reason) noexcept
    {
        failure_ = reason;
        return false;
    }

    bool DynamicTextureSwap::Install(void* renderer, const SurfaceInspection& inspected,
        ID3D11Device* device, ID3D11DeviceContext* context, std::span<const Pixels> mips) noexcept
    {
        if (Failed() || backupTexture_) return false;
        if (!inspected.Verified()) return Fail(Diagnostics::DescribeSurfaceFailure(inspected.failure));
        if (!device || device->GetDeviceRemovedReason() != S_OK) return Fail("D3D11 device unavailable or removed");
        if (!context || context->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) return Fail("immediate D3D11 context required");

        const auto& tex = *inspected.texDesc;
        const auto& srv = *inspected.srvDesc;
        if (tex.Usage != D3D11_USAGE_DEFAULT) return Fail("in-place upload requires DEFAULT texture usage");
        if (tex.ArraySize != 1 || tex.SampleDesc.Count != 1 || srv.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D) {
            return Fail("in-place upload requires a single non-MSAA Texture2D");
        }
        if (!IsRgba(tex.Format) && tex.Format != DXGI_FORMAT_B8G8R8A8_UNORM &&
            tex.Format != DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) return Fail("unsupported in-place upload format");

        const Slots original{inspected.layout->texture, inspected.layout->resourceView};
        if (ReadSlots(renderer) != original) return Fail("engine texture or SRV changed");
        ComPtr<ID3D11Device> sourceDevice, contextDevice;
        original.texture->GetDevice(&sourceDevice);
        context->GetDevice(&contextDevice);
        if (sourceDevice.Get() != device || contextDevice.Get() != device) return Fail("D3D11 device mismatch");

        auto backupDesc = tex;
        backupDesc.Usage = D3D11_USAGE_DEFAULT;
        backupDesc.BindFlags = 0;
        backupDesc.CPUAccessFlags = 0;
        backupDesc.MiscFlags = 0;
        ComPtr<ID3D11Texture2D> backup;
        if (FAILED(device->CreateTexture2D(&backupDesc, nullptr, &backup))) return Fail("GPU backup texture creation failed");

        renderer_ = renderer;
        description_ = tex;
        device_ = device;
        context_ = context;
        targetTexture_ = original.texture;
        targetView_ = original.view;
        backupTexture_ = std::move(backup);
        context_->CopyResource(backupTexture_.Get(), targetTexture_.Get());
        if (Upload(renderer, device, context, mips)) return true;
        Restore();
        return false;
    }

    bool DynamicTextureSwap::Check(void* current, ID3D11Device* device, ID3D11DeviceContext* context) noexcept
    {
        if (!Active() || Failed()) return false;
        if (device != device_.Get() || context != context_.Get() || device_->GetDeviceRemovedReason() != S_OK) {
            return Fail("D3D11 device or context changed or was removed");
        }
        if (current != renderer_ || ReadSlots(current) != Slots{targetTexture_.Get(), targetView_.Get()}) {
            return Fail("engine renderer, texture or SRV changed");
        }
        return true;
    }

    bool DynamicTextureSwap::Upload(void* current, ID3D11Device* device, ID3D11DeviceContext* context,
        std::span<const Pixels> mips) noexcept
    {
        if (!Check(current, device, context)) return false;
        if (!WriteMips(*context, *targetTexture_.Get(), description_, mips)) return Fail("could not prepare screen mip upload");
        return device->GetDeviceRemovedReason() == S_OK || Fail("D3D11 device removed during screen upload");
    }

    bool DynamicTextureSwap::Restore(bool canCopy) noexcept
    {
        if (canCopy && pendingGeneration_) return false;
        return FinishRestore(canCopy);
    }

    DynamicTextureSwap::RestoreResult DynamicTextureSwap::Retire(std::uint64_t generation, ID3D11Device* device,
        ID3D11DeviceContext* context, bool restore) noexcept
    {
        if (!restore) {
            FinishRestore(false);
            return RestoreResult::discarded;
        }
        if (!Active()) return pendingGeneration_ ? RestoreResult::pending : RestoreResult::discarded;
        if (device == device_.Get() && context == context_.Get()) {
            return FinishRestore(true) ? RestoreResult::restored : RestoreResult::discarded;
        }
        if ((device && device != device_.Get()) || device_->GetDeviceRemovedReason() != S_OK) {
            FinishRestore(false);
            return RestoreResult::discarded;
        }
        // Keep the one existing backup and pin its original identities across draws.
        pendingGeneration_ = generation;
        return RestoreResult::pending;
    }

    DynamicTextureSwap::RestoreResult DynamicTextureSwap::RetryRestore(ID3D11Texture2D* texture, ID3D11Device* device,
        ID3D11DeviceContext* context) noexcept
    {
        if (!pendingGeneration_) return RestoreResult::discarded;
        if ((device && device != device_.Get()) || (texture && texture != targetTexture_.Get()) ||
            device_->GetDeviceRemovedReason() != S_OK) {
            FinishRestore(false);
            return RestoreResult::discarded;
        }
        if (!device || context != context_.Get() || !texture) return RestoreResult::pending;
        return FinishRestore(true) ? RestoreResult::restored : RestoreResult::discarded;
    }

    bool DynamicTextureSwap::FinishRestore(bool canCopy) noexcept
    {
        if (!backupTexture_) return true;
        bool restored = false;
        if (canCopy && device_->GetDeviceRemovedReason() == S_OK) {
            context_->CopyResource(targetTexture_.Get(), backupTexture_.Get());
            restored = device_->GetDeviceRemovedReason() == S_OK;
        }
        backupTexture_.Reset();
        targetTexture_.Reset();
        targetView_.Reset();
        context_.Reset();
        device_.Reset();
        renderer_ = nullptr;
        pendingGeneration_.reset();
        return restored;
    }

#if defined(SCALERPHONE_GAME_RUNTIME)
    RE::BSLightingShaderProperty* FindScreenLighting(RE::BSGeometry* geometry)
    {
        if (geometry) {
            for (const auto& property : geometry->GetGeometryRuntimeData().properties) {
                if (auto* lighting = netimmerse_cast<RE::BSLightingShaderProperty*>(property.get())) return lighting;
            }
        }
        return nullptr;
    }

    namespace
    {
        using Sources = std::array<RE::NiPointer<RE::NiSourceTexture>, 2>;
        using Phase = ScreenSession::Phase;
        using Clock = PhoneHud::Clock;

        std::shared_ptr<const Sources> FindScreenSources(RE::PlayerCharacter& player)
        {
            auto sources = std::make_shared<Sources>();
            for (std::size_t i = 0; i < sources->size(); ++i) {
                auto* root = player.Get3D(i == 0);
                auto* screen = root ? root->GetObjectByName("ScalerPhoneScreen") : nullptr;
                auto* lighting = FindScreenLighting(screen ? screen->AsGeometry() : nullptr);
                if (auto* source = lighting ? lighting->GetBaseTexture() : nullptr) {
                    (*sources)[i].reset(source);
                }
            }
            return sources;
        }

        struct Request
        {
            HudSnapshot snapshot;
            Clock::time_point now, feedbackAt;
            std::uint32_t targetId;
        };

        struct RenderEnvironment
        {
            ID3D11Device* device{};
            ID3D11DeviceContext* context{};
        };

        ID3D11Texture2D* BoundTexture(const RE::NiSourceTexture* source) noexcept
        {
            const auto slots = ReadSlots(source ? source->rendererTexture : nullptr);
            return slots ? slots->texture : nullptr;
        }

        RenderEnvironment CurrentRenderer() noexcept
        {
            const auto* manager = RE::BSRenderManager::GetSingleton();
            const auto* data = manager ? &manager->GetRuntimeData() : nullptr;
            if (!Diagnostics::ReadableMemory(data, sizeof(RE::BSRenderManager::RUNTIME_DATA))) return {};
            return {data->forwarder, data->context};
        }

        class GameBridge
        {
        public:
            GameBridge(bool enabled, unsigned maxHz, bool grid) : enabled_(enabled), maxHz_(maxHz), gridMode_(grid) {}

            void Configure(bool enabled, unsigned maxHz) noexcept
            {
                Mailbox retired;
                std::optional<std::uint64_t> invalidated;
                {
                    const std::lock_guard lock(mutex_);
                    enabled_ = enabled;
                    maxHz_ = maxHz;
                    if (!enabled) invalidated = InvalidateLocked(retired);
                }
                if (invalidated) Trace("disabled; retire binding on draw", *invalidated);
            }

            void Begin(bool openingPhone) noexcept
            {
                Mailbox retired;
                std::uint64_t generation;
                {
                    const std::lock_guard lock(mutex_);
                    if (!enabled_ || !session_.Begin(openingPhone)) return;
                    std::swap(mailbox_, retired);
                    generation = session_.Generation();
                }
                Trace("begin; retire any previous binding", generation);
            }

            void Submit(RE::PlayerCharacter& player, const HudSnapshot& snapshot, Clock::time_point now,
                std::uint32_t targetId, Clock::time_point feedbackAt) noexcept
            {
                const auto generation = GenerationIf(&ScreenSession::WantsLive);
                if (!generation) return;
                try {
                    auto sources = FindScreenSources(player);
                    auto request = std::make_shared<const Request>(Request{snapshot, now, feedbackAt, targetId});
                    {
                        const std::lock_guard lock(mutex_);
                        if (Matches(*generation, &ScreenSession::WantsLive)) {
                            mailbox_.sources.swap(sources);
                            mailbox_.request.swap(request);
                            return;
                        }
                    }
                    Trace("ignored stale live submission", *generation);
                } catch (...) {
                    Degrade(*generation, "could not stage live screen content", "update");
                }
            }

            void Pause(HudSnapshot snapshot, Clock::time_point now, bool refresh) noexcept
            {
                std::shared_ptr<const Request> request;
                Mailbox retired;
                const auto generation = GenerationIf(refresh ? &ScreenSession::IsPaused : &ScreenSession::WantsLive);
                if (!generation) return;
                try {
                    request = std::make_shared<const Request>(Request{std::move(snapshot), now, {}, 0});
                } catch (...) {
                    Degrade(*generation, "could not stage paused screen content", "update");
                    return;
                }
                std::string_view result = "ignored stale or duplicate pause";
                {
                    const std::lock_guard lock(mutex_);
                    if (refresh ? session_.RefreshPause(*generation) : session_.Pause(*generation)) {
                        if (session_.Current() == Phase::inactive) {
                            std::swap(mailbox_, retired);
                            result = "closed before first upload";
                        } else {
                            mailbox_.request.swap(request);
                            result = "pause pending";
                        }
                    }
                }
                Trace(result, *generation);
            }

            bool CanPause() noexcept { return GenerationIf(&ScreenSession::WantsLive).has_value(); }
            bool IsPaused() noexcept { return GenerationIf(&ScreenSession::IsPaused).has_value(); }

            void CheckPaused(RE::PlayerCharacter& player) noexcept
            {
                const auto generation = GenerationIf(&ScreenSession::IsPaused);
                if (!generation) return;
                try {
                    auto sources = FindScreenSources(player);
                    const std::lock_guard lock(mutex_);
                    if (Matches(*generation, &ScreenSession::IsPaused)) mailbox_.sources.swap(sources);
                } catch (...) {
                    Degrade(*generation, "could not check the paused handset binding", "update");
                }
            }

            void Invalidate() noexcept
            {
                Mailbox retired;
                std::optional<std::uint64_t> generation;
                {
                    const std::lock_guard lock(mutex_);
                    generation = InvalidateLocked(retired);
                }
                if (generation) Trace("invalidate; retire binding on draw", *generation);
            }

            void Render() noexcept
            {
                ScreenSession session;
                Mailbox work;
                unsigned maxHz;
                {
                    const std::lock_guard lock(mutex_);
                    session = session_;
                    work = mailbox_;
                    maxHz = maxHz_;
                }
                const auto pending = swap_.PendingGeneration();
                if (!pending && !renderGeneration_ && (!session.WantsBinding() || !work.request || !work.sources)) return;

                const auto env = CurrentRenderer();
                if (pending) {
                    // Either handset view can expose the original texture again.
                    auto* texture = BoundTexture(source_.get());
                    auto* original = swap_.PendingTexture();
                    if (texture != original && work.sources) {
                        for (const auto& source : *work.sources) {
                            if (auto* candidate = BoundTexture(source.get())) texture = candidate;
                            if (texture == original) break;
                        }
                    }
                    const auto result = swap_.RetryRestore(texture, env.device, env.context);
                    if (result == DynamicTextureSwap::RestoreResult::pending) return;
                    source_.reset();
                    Trace(result == DynamicTextureSwap::RestoreResult::restored ? "restored pending original mips" :
                        "discarded pending capture; device or texture changed or was removed", *pending, "draw");
                }
                const auto generation = session.Generation();
                if (renderGeneration_ && (*renderGeneration_ != generation || !session.WantsBinding())) {
                    Retire(env, session.RestorePending(*renderGeneration_, swap_.Active()));
                    if (swap_.PendingGeneration()) return;
                }
                if (!session.WantsBinding() || !work.request || !work.sources) return;
                if (!env.device || !env.context) {
                    Fail(generation, "render manager, device or context unavailable", env);
                    return;
                }
                const auto phase = session.Current();
                try {
                    if (!renderGeneration_) {
                        renderGeneration_ = generation;
                        Trace("bound to draw phase", generation, "draw");
                    }
                    if (!CheckBinding(*work.sources, env, work.request->now, generation)) return;
                    if (phase == Phase::paused) return;

                    const bool pause = phase == Phase::pausePending;
                    const bool grid = gridMode_ && !pause;
                    std::shared_ptr<const ReadyFrame> frame;
                    std::vector<Pixels> gridMips;
                    if (grid) {
                        if (swap_.Active()) return;
                        gridMips = BuildMipChain(DrawGrid(size_), size_);
                    } else {
                        if (!worker_) worker_.emplace(maxHz);
                        if (maxHz != workerHz_) {
                            worker_->SetMaxHz(maxHz);
                            workerHz_ = maxHz;
                        }
                        if (submitted_ != work.request) {
                            if (pause) worker_->InvalidateSession();
                            worker_->Start();
                            const auto& request = *work.request;
                            worker_->Submit(request.snapshot, size_, request.now, request.targetId, request.feedbackAt);
                            submitted_ = work.request;
                        }
                        if (worker_->Failed()) {
                            Fail(generation, "ScreenWorker failed", env);
                            return;
                        }
                        frame = worker_->AcquireLatest(lastSequence_);
                        if (!frame) return;
                        if (frame->size != size_) {
                            Fail(generation, "screen frame size disagrees with the target", env);
                            return;
                        }
                    }

                    // The only draw consumer retires this binding before installing a
                    // newer generation. A concurrent close may retire an upload already
                    // in flight, but cannot let that upload use the next binding.
                    bool accepted;
                    {
                        const std::lock_guard lock(mutex_);
                        accepted = session_.AcceptsFrame(generation, phase) && (!pause || mailbox_.request == work.request);
                    }
                    if (!accepted) {
                        Trace("discarded superseded frame", generation, "draw");
                        return;
                    }
                    const std::span<const Pixels> mips = frame ? frame->mips : gridMips;
                    const bool installed = swap_.Active();
                    if (!(installed ? swap_.Upload(renderer_, env.device, env.context, mips) :
                            swap_.Install(renderer_, inspected_, env.device, env.context, mips))) {
                        Fail(generation, swap_.FailureReason(), env);
                        return;
                    }

                    bool current;
                    bool retired;
                    {
                        const std::lock_guard lock(mutex_);
                        current = (!pause || mailbox_.request == work.request) && session_.Uploaded(generation, phase);
                        retired = session_.RestorePending(generation, swap_.Active());
                    }
                    if (retired) {
                        Retire(env, true);
                    } else if (current && pause) {
                        worker_->InvalidateSession();
                        Trace("paused frame uploaded; holding", generation, "draw");
                    } else if (current && !installed) {
                        Trace("active; installed dynamic screen", generation, "draw");
                    }
                } catch (...) {
                    Fail(generation, "could not prepare screen content", env);
                }
            }

        private:
            struct Mailbox
            {
                std::shared_ptr<const Sources> sources;
                std::shared_ptr<const Request> request;
            };

            using Predicate = bool (ScreenSession::*)() const noexcept;

            static void Trace(std::string_view event, std::uint64_t generation, std::string_view phase = "request") noexcept
            {
                spdlog::debug("ScalerPhone dynamic screen {}: generation={} phase={} thread={}",
                    event, generation, phase, GetCurrentThreadId());
            }

            std::optional<std::uint64_t> GenerationIf(Predicate predicate) noexcept
            {
                const std::lock_guard lock(mutex_);
                return (session_.*predicate)() ? std::optional{session_.Generation()} : std::nullopt;
            }

            bool Matches(std::uint64_t generation, Predicate predicate) const noexcept
            {
                return session_.Generation() == generation && (session_.*predicate)();
            }

            std::optional<std::uint64_t> InvalidateLocked(Mailbox& retired) noexcept
            {
                const auto generation = session_.Generation();
                if (!session_.Invalidate()) return {};
                std::swap(mailbox_, retired);
                return generation;
            }

            bool CheckBinding(const Sources& sources, RenderEnvironment env, Clock::time_point requested,
                std::uint64_t generation)
            {
                if (source_) {
                    const bool stillBound = std::find(sources.begin(), sources.end(), source_) != sources.end();
                    if (!stillBound || source_->rendererTexture != renderer_) {
                        Fail(generation, "handset source or renderer changed", env);
                        return false;
                    }
                    if (swap_.Active()) {
                        if (swap_.Check(renderer_, env.device, env.context)) return true;
                        Fail(generation, swap_.FailureReason(), env);
                        return false;
                    }
                    if (verifiedDevice_.Get() == env.device && verifiedContext_.Get() == env.context &&
                        verifiedDevice_->GetDeviceRemovedReason() == S_OK) return true;
                    Fail(generation, "D3D11 device or context changed or was removed", env);
                    return false;
                }

                if (!sourceDeadline_) sourceDeadline_ = requested + std::chrono::seconds(1);
                const auto candidate = std::find_if(sources.begin(), sources.end(), [](const auto& source) {
                    return source && source->rendererTexture;
                });
                if (candidate == sources.end()) {
                    if (Clock::now() >= *sourceDeadline_) Fail(generation, "handset screen renderer unavailable", env);
                    return false;
                }
                if (FAILED(Diagnostics::QueryD3D11Interface(env.device, verifiedDevice_)) ||
                    FAILED(Diagnostics::QueryD3D11Interface(env.context, verifiedContext_)) ||
                    verifiedDevice_.Get() != env.device || verifiedContext_.Get() != env.context ||
                    verifiedDevice_->GetDeviceRemovedReason() != S_OK ||
                    verifiedContext_->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) {
                    Fail(generation, "invalid D3D11 device or immediate context", env);
                    return false;
                }
                source_ = *candidate;
                renderer_ = source_->rendererTexture;
                inspected_ = Diagnostics::InspectD3D11Surface(renderer_);
                if (!inspected_.Verified()) {
                    Fail(generation, Diagnostics::DescribeSurfaceFailure(inspected_.failure), env);
                    return false;
                }
                size_ = {inspected_.texDesc->Width, inspected_.texDesc->Height};
                spdlog::debug("ScalerPhone dynamic screen surface: generation={} {}x{} mips={} usage={} format={}",
                    generation, size_.width, size_.height, inspected_.texDesc->MipLevels,
                    static_cast<unsigned>(inspected_.texDesc->Usage), static_cast<unsigned>(inspected_.texDesc->Format));
                return true;
            }

            void Retire(RenderEnvironment env, bool restore) noexcept
            {
                if (worker_) worker_->InvalidateSession();
                if (swap_.Active()) {
                    using Result = DynamicTextureSwap::RestoreResult;
                    const auto result = swap_.Retire(*renderGeneration_, env.device, env.context, restore);
                    switch (result) {
                    case Result::restored: Trace("restored original mips and released capture", *renderGeneration_, "draw"); break;
                    case Result::pending: Trace("deferred original mip restore", *renderGeneration_, "draw"); break;
                    case Result::discarded: Trace("released capture without restoring", *renderGeneration_, "draw"); break;
                    }
                }
                swap_.ResetSession();
                submitted_.reset();
                if (!swap_.PendingGeneration()) source_.reset();
                verifiedContext_.Reset();
                verifiedDevice_.Reset();
                renderer_ = nullptr;
                inspected_ = {};
                sourceDeadline_.reset();
                renderGeneration_.reset();
            }

            void Degrade(std::uint64_t generation, std::string_view reason, std::string_view phase) noexcept
            {
                Mailbox retired;
                {
                    const std::lock_guard lock(mutex_);
                    if (!session_.Degrade(generation)) return;
                    std::swap(mailbox_, retired);
                }
                spdlog::warn("ScalerPhone dynamic screen degraded to static: generation={} phase={} thread={} reason={}",
                    generation, phase, GetCurrentThreadId(), reason);
            }

            void Fail(std::uint64_t generation, std::string_view reason, RenderEnvironment env) noexcept
            {
                Degrade(generation, reason, "draw");
                if (renderGeneration_) Retire(env, true);
            }

            // Only mailbox copies and logical transitions under this mutex. The worker,
            // COM calls and resource retirement run outside it.
            std::mutex mutex_;
            ScreenSession session_;
            Mailbox mailbox_;
            bool enabled_;
            unsigned maxHz_;

            const bool gridMode_;
            std::optional<std::uint64_t> renderGeneration_;
            std::optional<Clock::time_point> sourceDeadline_;
            RE::NiPointer<RE::NiSourceTexture> source_;
            ComPtr<ID3D11Device> verifiedDevice_;
            ComPtr<ID3D11DeviceContext> verifiedContext_;
            void* renderer_{};
            SurfaceInspection inspected_;
            SurfaceSize size_{};
            DynamicTextureSwap swap_;
            std::optional<ScreenWorker> worker_;
            unsigned workerHz_{};
            std::shared_ptr<const Request> submitted_;
            std::uint64_t lastSequence_{};
        };

        // The patched DLL and its single draw owner live until process exit. If drawing
        // stops, there is at most one retained GPU capture, restored on the next draw
        // (if any). No timer or loader-lock teardown may submit immediate-context work.
        std::atomic<GameBridge*> bridge{};
    }

    void EnableDynamicScreen(bool enabled, unsigned maxHz) noexcept
    {
        if (auto* state = bridge.load()) {
            state->Configure(enabled, maxHz);
            return;
        }
        bool grid = false;
#if defined(SCALERPHONE_M5_PROBE)
        wchar_t value[2]{};
        grid = GetEnvironmentVariableW(L"SCALERPHONE_M5_GRID", value, 2) == 1 && value[0] == L'1';
#endif
        if (auto* state = new (std::nothrow) GameBridge(enabled, maxHz, grid)) bridge.store(state);
        else spdlog::warn("ScalerPhone dynamic screen unavailable; using static screen");
    }

    void ConfigureDynamicScreen(bool enabled, unsigned maxHz) noexcept
    {
        if (auto* state = bridge.load()) state->Configure(enabled, maxHz);
    }

    void BeginDynamicSession(bool openingPhone) noexcept
    {
        if (auto* state = bridge.load()) state->Begin(openingPhone);
    }

    void UpdateDynamicScreen(RE::PlayerCharacter* player, const HudSnapshot& snapshot,
        PhoneHud::Clock::time_point now, std::uint32_t targetFormId, PhoneHud::Clock::time_point feedbackAt) noexcept
    {
        if (auto* state = bridge.load(); state && player) state->Submit(*player, snapshot, now, targetFormId, feedbackAt);
    }

    bool CanPauseDynamicScreen() noexcept
    {
        auto* state = bridge.load();
        return state && state->CanPause();
    }

    void PauseDynamicScreen(bool english, PhoneHud::Clock::time_point now, bool refresh) noexcept
    {
        if (auto* state = bridge.load()) {
            HudSnapshot paused{};
            paused.paused = true;
            paused.english = english;
            if (const auto* calendar = RE::Calendar::GetSingleton(); calendar && calendar->gameHour) {
                paused.gameMinutes = GameClockMinutes(calendar->GetHour());
            }
            state->Pause(std::move(paused), now, refresh);
        }
    }

    bool IsPauseHeld() noexcept
    {
        auto* state = bridge.load();
        return state && state->IsPaused();
    }

    void CheckPausedScreen(RE::PlayerCharacter& player) noexcept
    {
        if (auto* state = bridge.load()) state->CheckPaused(player);
    }

    void OnRenderFrame() noexcept
    {
        // The guarded Main::Draw call site provides the immediate-context phase.
        // Keep this observer single-consumer even if a chained hook re-enters.
        static std::atomic_flag drawing{};
        if (drawing.test_and_set()) return;
        struct EndDraw
        {
            std::atomic_flag& flag;
            ~EndDraw() { flag.clear(); }
        } endDraw{drawing};

        if (auto* state = bridge.load()) state->Render();
#if defined(SCALERPHONE_M5_PROBE)
        CaptureRenderView();
#endif
    }

    void InvalidateSession() noexcept
    {
        if (auto* state = bridge.load()) state->Invalidate();
    }
#endif
}
