#pragma once

#include "ScreenFrame.h"
#include "ScreenProbeDiag.h"

#include <cstdint>
#include <optional>
#include <span>

#if defined(SCALERPHONE_GAME_RUNTIME)
namespace RE { class BSGeometry; class BSLightingShaderProperty; class PlayerCharacter; }
#endif

namespace ScalerPhone::Screen
{
    // The game bridge pins the source and runs this only in the engine draw phase.
    class DynamicTextureSwap
    {
    public:
        enum class RestoreResult { restored, pending, discarded };

        DynamicTextureSwap() = default;
        DynamicTextureSwap(const DynamicTextureSwap&) = delete;
        DynamicTextureSwap& operator=(const DynamicTextureSwap&) = delete;

        bool Install(void* renderer, const Diagnostics::SurfaceInspection& inspected,
            ID3D11Device* device, ID3D11DeviceContext* context, std::span<const Pixels> mips) noexcept;
        bool Check(void* current, ID3D11Device* device, ID3D11DeviceContext* context) noexcept;
        bool Upload(void* current, ID3D11Device* device, ID3D11DeviceContext* context,
            std::span<const Pixels> mips) noexcept;
        // Immediate restore targets the pinned resource. A deferred capture requires
        // RetryRestore to verify the current identity, or Restore(false) to clear it.
        bool Restore(bool canCopy = true) noexcept;
        RestoreResult Retire(std::uint64_t generation, ID3D11Device* device,
            ID3D11DeviceContext* context, bool restore = true) noexcept;
        RestoreResult RetryRestore(ID3D11Texture2D* texture, ID3D11Device* device,
            ID3D11DeviceContext* context) noexcept;
        void ResetSession() noexcept { failure_ = {}; }
        bool Active() const noexcept { return backupTexture_ != nullptr && !pendingGeneration_; }
        std::optional<std::uint64_t> PendingGeneration() const noexcept { return pendingGeneration_; }
        ID3D11Texture2D* PendingTexture() const noexcept { return pendingGeneration_ ? targetTexture_.Get() : nullptr; }
        bool Failed() const noexcept { return !failure_.empty(); }
        std::string_view FailureReason() const noexcept { return failure_; }

    private:
        bool Fail(std::string_view reason) noexcept;
        bool FinishRestore(bool canCopy) noexcept;

        const void* renderer_{};
        D3D11_TEXTURE2D_DESC description_{};
        Microsoft::WRL::ComPtr<ID3D11Device> device_;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> targetTexture_, backupTexture_;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> targetView_;
        std::optional<std::uint64_t> pendingGeneration_;
        std::string_view failure_;
    };

#if defined(SCALERPHONE_GAME_RUNTIME)
    RE::BSLightingShaderProperty* FindScreenLighting(RE::BSGeometry* geometry);
    void EnableDynamicScreen(bool enabled, unsigned maxHz) noexcept;
    void ConfigureDynamicScreen(bool enabled, unsigned maxHz) noexcept;
    void BeginDynamicSession(bool openingPhone = false) noexcept;
    void UpdateDynamicScreen(RE::PlayerCharacter* player, const HudSnapshot& snapshot,
        PhoneHud::Clock::time_point now, std::uint32_t targetFormId, PhoneHud::Clock::time_point feedbackAt) noexcept;
    bool CanPauseDynamicScreen() noexcept;
    void PauseDynamicScreen(bool english, PhoneHud::Clock::time_point now, bool refresh = false) noexcept;
    bool IsPauseHeld() noexcept;
    void CheckPausedScreen(RE::PlayerCharacter& player) noexcept;
    void OnRenderFrame() noexcept;
    void InvalidateSession() noexcept;
#endif
}
