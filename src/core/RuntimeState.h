// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include "GtsScale.h"
#include "HandsetState.h"
#include "DeferredScale.h"
#include "InputController.h"
#include "NativeScale.h"
#include "HudPrompt.h"
#include "PhoneHud.h"
#include "SettingsMenu.h"

#include <atomic>
#include <unordered_set>

namespace ScalerPhone::RuntimeDetail
{
    using Clock = std::chrono::steady_clock;

    struct Context
    {
        RE::PlayerCharacter* player{};
        RE::UI* ui{};
        bool gameplay{};
        bool console{};
        bool targetMenu{};
        bool endSession{};
        bool loadingMenu{};
        bool gameplayAttackMapping{};
    };

    struct TargetSample
    {
        Observation native;
        std::optional<GtsScaleSample> gts;
        std::optional<ModelScale> model;
    };

    struct HandsetSample
    {
        HandsetEquipment equipment;
        RE::FormID left{};
        RE::FormID right{};
        RE::WEAPON_STATE weaponState{};
        bool usablePose{};
        bool sampled{};

        bool Drawn() const { return weaponState == RE::WEAPON_STATE::kDrawn; }
        bool ScreenEligible() const { return HandsetScreenEligible(equipment, Drawn(), usablePose); }
    };

    // Shared state remains private to the runtime translation units. Game-state
    // access is main-thread only except for atomic event and serialization state.
    extern Settings settings;
    extern std::atomic_bool settingsMenuOpen, loadingSave, resetRequested, menuOpened;
    extern std::atomic<GrantRuntimeState> runtimeState;
    inline bool RuntimeReady() { return runtimeState.load() == GrantRuntimeState::ready; }
    extern HandsetEquipChange handsetEquipChanged;
    extern HandsetExclusivity handsetExclusivity;
    extern thread_local bool correctingHandsetSlot;
    extern std::atomic_uint64_t targetMenuEpoch;
    extern std::atomic_uint loadGeneration, queuedPower;
    extern std::atomic<BindingRecord> rememberedBinding;
    extern Clock::time_point nextTargetDiagnostics, nextHudUpdate, lastFrame;
    extern BackendStatus backendStatus;
    extern NativeScaleBackend backend;
    extern GtsScaleBackend gtsBackend;
    extern GtsMotion gtsMotion;
    extern NativeWriteGuard nativeWrites;
    extern GtsRuntimeStatus gtsStatus;
    extern bool nativeVerified, backendsProbed;
    extern ScaleBackend activeBackend;
    extern std::unordered_set<FormID> unconfirmedGtsWrites;
    extern ScaleControl control;
    extern HoldRepeat hold;
    extern DeferredScale deferredScale;
    extern ScaleInputBridge scaleInputs;
    extern PhoneHud phoneHud;
    extern HudPrompt prompt;
    extern int feedback;
    extern bool armed, hudReadyLogged;
    extern RE::ActorHandle targetHandle;
    extern const RE::TESObjectWEAP* handset;
    extern PhoneHand openedHand;

    bool MainThread();
    Context CurrentContext();
    void WakePhone();
    void RefreshPhoneTimer();
    void Notify(TextKey key, std::initializer_list<std::string_view> args = {});
    void ShowFeedback(int action);
    void UpdatePhone(Clock::time_point now);
    void ReportNativeConflict(FormID target);
    bool TryBind(RE::TESObjectREFR* ref, RE::PlayerCharacter& player, const char* source,
                 std::optional<std::uint64_t> probe = {});
    RE::Actor* FindRemoteTarget(RE::PlayerCharacter& player, std::uint64_t trace);

    void ClosePhone();
    void ClearRemoteProbeHud();
    void EndSession();
    HandsetSample InspectHandset(RE::PlayerCharacter* player);
    bool EnforceHandsetExclusivity(const Context& context, Clock::time_point now);
    void UpdatePhoneStance(const Context& context, Clock::time_point now);
    bool HasActivePhoneSession(RE::PlayerCharacter* player);
    void CheckHandset(RE::PlayerCharacter* player);
    bool ToggleControls(const Context& context, bool fromHotkey = false);
    void ProcessPowerRequest();
    bool RegisterPowerBinding(RE::BSScript::IVirtualMachine* vm);

    void StopMotion();
    bool NativeCoexistence();
    BackendChoice BackendForTarget(std::optional<bool> humanoidSkeleton);
    void SelectBackend(std::optional<bool> humanoidSkeleton = {});
    TargetSample Inspect(RE::PlayerCharacter& player);
    void CheckTargetBinding(FormID deleted = 0);
    bool CanControl(const TargetSample& sample);
    bool CanUsePhoneControls(const Context& context, Clock::time_point now);
    bool RequestReset(const Context& context, const char* route);
    void TickScaleInput(Clock::time_point now);

    void UpdateTargetDiagnostics(Clock::time_point now);
    bool QueueTargetRequest(TargetRequest request);
}
