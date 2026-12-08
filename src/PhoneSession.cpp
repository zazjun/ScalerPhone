#include "RuntimeState.h"
#include "../m5/DynamicScreenBridge.h"
#if defined(SCALERPHONE_M5_PROBE)
#include "../m5/GameProbe.h"
#endif

#include <algorithm>
#include <cmath>
#include <utility>

namespace ScalerPhone::RuntimeDetail
{
    HudPrompt prompt;
    PhoneHud phoneHud;
    std::atomic_uint queuedPower{};
    HandsetEquipChange handsetEquipChanged;
    HandsetExclusivity handsetExclusivity;
    thread_local bool correctingHandsetSlot{};
    const RE::TESObjectWEAP* handset{};
    PhoneHand openedHand{};
    bool armed{};
    namespace
    {
        PhoneStance stance;
        PhoneAccess openedAccess{};

        bool OpenPhone(PhoneAccess access, const HandsetSample& sample, Clock::time_point now)
        {
            if (!sample.sampled || sample.equipment.bothEquipped || handsetEquipChanged.Pending() ||
                loadingSave.load() || resetRequested.load()) return false;
            if (!phoneHud.Open(now)) return false;
            openedHand = sample.equipment.equipped;
            openedAccess = access;
            armed = true;
            if (sample.ScreenEligible()) {
                Screen::BeginDynamicSession(true);
                if (handsetEquipChanged.Pending()) Screen::InvalidateSession();
            }
            stance.CancelOpen();
            ++targetMenuEpoch;
            hudReadyLogged = false;
            nextHudUpdate = {};
            lastFrame = {};
            StopMotion();
            return true;
        }
    }

    void ClosePhone()
    {
        const bool wasArmed = std::exchange(armed, false);
        const auto hand = std::exchange(openedHand, PhoneHand::none);
        ClearRemoteProbeHud();
        if (wasArmed) ++targetMenuEpoch;
        stance.CancelOpen();
        feedback = 0;
        phoneHud.Close();
        StopMotion();

        if (wasArmed && Screen::CanPauseDynamicScreen()) {
            const auto context = CurrentContext();
            const auto sample = InspectHandset(context.player);
            if (!loadingSave.load() && !resetRequested.load() && !handsetEquipChanged.Pending() &&
                !context.endSession && !context.loadingMenu && sample.ScreenEligible() &&
                sample.equipment.equipped == hand) {
                Screen::PauseDynamicScreen(true, Clock::now());
            } else {
                Screen::InvalidateSession();
            }
        } else if (wasArmed) {
            Screen::InvalidateSession();
        }
#if defined(SCALERPHONE_M5_PROBE)
        Screen::EndCapture();
#endif
    }

    void EndSession()
    {
        Screen::InvalidateSession();
        ClosePhone();
        handsetEquipChanged.Consume();
        stance = {};
        queuedPower.store(0);
        targetHandle.reset();
        control.Forget();
        SelectBackend();
        unconfirmedGtsWrites.clear();
        nativeWrites.ClearSession();
        handsetExclusivity = {};
        prompt.Clear();
    }

    HandsetSample InspectHandset(RE::PlayerCharacter* player)
    {
        if (!handset || !player || !player->Is3DLoaded() || player->IsDead(false)) {
            return {};
        }
        auto* left = player->GetEquippedObject(true);
        auto* right = player->GetEquippedObject(false);
        HandsetSample sample;
        sample.sampled = true;
        sample.left = left ? left->GetFormID() : 0;
        sample.right = right ? right->GetFormID() : 0;
        const auto* state = player->AsActorState();
        sample.weaponState = state->GetWeaponState();
        sample.equipment = ReadHandsetEquipment(left == handset, right == handset);
        if (left != handset && right != handset) {
            return sample;
        }
        auto* other = left == handset ? right : left;
        const auto* otherWeapon = other ? other->As<RE::TESObjectWEAP>() : nullptr;
        const bool twoHanded = otherWeapon && (otherWeapon->IsTwoHandedSword() || otherWeapon->IsTwoHandedAxe()
            || otherWeapon->IsBow() || otherWeapon->IsCrossbow());
        const auto* otherSpell = other ? other->As<RE::SpellItem>() : nullptr;
        sample.usablePose = !state->IsSwimming() && !player->IsOnMount() && !player->GetOccupiedFurniture()
            && !player->IsInKillMove() && !twoHanded && !(otherSpell && otherSpell->IsTwoHanded());
        return sample;
    }

    bool EnforceHandsetExclusivity(const Context& context, Clock::time_point now)
    {
        if (context.endSession || context.loadingMenu || loadingSave.load() || resetRequested.load()) return false;

        const auto sample = InspectHandset(context.player);
        if (!sample.sampled) return false;
        handsetExclusivity.Observe(sample.equipment);
        if (!sample.equipment.bothEquipped) return false;

        Screen::InvalidateSession();
        if (armed) ClosePhone();
        stance = {};
        if (!handsetExclusivity.TryBegin(now)) return true;

        // The opposite hand is the new equip. A loaded dual equip has no event history.
        const auto oldHand = OldPhoneHand(handsetExclusivity.LastEquippedHand());
        const bool oldLeft = oldHand == PhoneHand::left;
        const auto* slot = RE::TESForm::LookupByID<RE::BGSEquipSlot>(oldLeft ? 0x13F43 : 0x13F42);
        auto* manager = RE::ActorEquipManager::GetSingleton();
        if (!slot || !manager) return true;

        auto* weapon = const_cast<RE::TESObjectWEAP*>(handset);
        auto inventory = context.player->GetInventory([weapon](RE::TESBoundObject& object) { return &object == weapon; });
        const auto entry = inventory.find(weapon);
        if (entry == inventory.end() || !entry->second.second || !entry->second.second->extraLists) return true;
        auto* extra = FindUniqueWornHandset(oldHand, *entry->second.second->extraLists, [](const RE::ExtraDataList& list) {
            return ReadHandsetEquipment(list.HasType(RE::ExtraDataType::kWornLeft), list.HasType(RE::ExtraDataType::kWorn));
        });
        if (!extra) return true;

        const auto removed = [&] {
            struct RestoreFlag {
                bool previous;
                ~RestoreFlag() { correctingHandsetSlot = previous; }
            } restore{std::exchange(correctingHandsetSlot, true)};
            return manager->UnequipObject(context.player, weapon, extra, 1, slot, false, false, false, false);
        }();
        const auto readback = InspectHandset(context.player);
        if (readback.sampled) handsetExclusivity.Observe(readback.equipment);
        spdlog::debug("Dual handset: old-hand={} removal={} left={:08X} right={:08X}",
                      oldLeft ? "left" : "right", removed, readback.left, readback.right);
        // Keep this update closed even when the engine has already resolved the slots.
        return true;
    }

    bool HasActivePhoneSession(RE::PlayerCharacter* player)
    {
        if (!armed) return false;
        const auto sample = InspectHandset(player);
        return sample.sampled && PhoneSessionAllowed(openedAccess, openedHand, sample.equipment,
            sample.Drawn(), sample.usablePose, settings.allowUnequippedHUD);
    }

    void CheckHandset(RE::PlayerCharacter* player)
    {
        if (armed && !HasActivePhoneSession(player)) {
            ClosePhone();
            spdlog::info("Phone HUD closed: the opening equipment or pose is no longer valid");
        }
    }

    void UpdatePhoneStance(const Context& context, Clock::time_point now)
    {
        if (context.endSession) {
            EndSession();
            return;
        }
        if (!context.player || !context.player->Is3DLoaded()) return;
        const auto sample = InspectHandset(context.player);
        const bool equipped = sample.equipment.equipped != PhoneHand::none;
        if (!equipped && !armed) {
            stance = {};
            return;
        }
        switch (stance.Observe(sample.Drawn(), equipped, context.gameplay && sample.usablePose, armed)) {
        case StanceAction::open:
            if (OpenPhone(PhoneAccess::held, sample, now)) spdlog::info("Phone HUD opened on weapon draw");
            break;
        case StanceAction::close:
            ClosePhone();
            spdlog::info("Phone HUD closed on weapon sheathe");
            break;
        case StanceAction::none: break;
        }
    }

    bool ToggleControls(const Context& context, bool fromHotkey)
    {
        if (resetRequested.exchange(false) || context.endSession) {
            EndSession();
            return false;
        }
        if (!context.gameplay) {
            spdlog::info("Phone HUD toggle ignored outside gameplay");
            return false;
        }
        const auto sample = InspectHandset(context.player);
        const auto equipped = sample.equipment.equipped;
        const bool drawn = sample.Drawn();
        const bool allowUnequipped = fromHotkey && settings.allowUnequippedHUD;
        const auto access = !sample.equipment.bothEquipped && equipped == PhoneHand::none && allowUnequipped
            ? PhoneAccess::unequipped
            : fromHotkey && !allowUnequipped ? PhoneAccess::held : PhoneAccess::equipped;
        if (!PhoneSessionAllowed(access, equipped, sample.equipment, drawn, sample.usablePose, allowUnequipped)) {
            if (sample.equipment.bothEquipped) Screen::InvalidateSession();
            CheckHandset(context.player);
            spdlog::info("Phone HUD toggle refused: left={:08X} right={:08X} weapon-state={} usable-pose={}",
                         sample.left, sample.right, static_cast<unsigned>(sample.weaponState), sample.usablePose);
            if (access == PhoneAccess::held && equipped != PhoneHand::none && !drawn) {
                Notify(TextKey::notify_draw_phone);
            } else {
                Notify(TextKey::notify_equip_phone);
            }
            return true;
        }
        // A manual toggle takes precedence when a draw and a shortcut land in the same update.
        stance.Observe(drawn, equipped != PhoneHand::none, false, true);
        if (armed) {
            ClosePhone();
        } else {
            if (!OpenPhone(access, sample, Clock::now())) {
                spdlog::warn("Phone HUD open refused: view unavailable, DOM not ready, or another view owns focus");
                Notify(TextKey::notify_hud_not_ready);
                return true;
            }
        }
        lastFrame = {};
        spdlog::info("Phone HUD {}", !armed ? "closed" : openedHand == PhoneHand::none
            ? "opened without an equipped handset, awaiting render acknowledgement" : "opened, awaiting render acknowledgement");
        UpdatePhone(Clock::now());
        RefreshPhoneTimer();
        return true;
    }

    void ProcessPowerRequest()
    {
        if (!MainThread()) {
            return;
        }
        const auto request = queuedPower.exchange(0);
        if (!request || request != loadGeneration.load() + 1 || resetRequested.load()) {
            return;
        }
        try {
            spdlog::info("Size Scaler power request reached main thread");
            ToggleControls(CurrentContext());
        } catch (const std::exception& error) {
            EndSession();
            spdlog::error("Phone power toggle failed: {}", error.what());
        }
    }

    void RequestPowerToggle(RE::StaticFunctionTag*, RE::Actor* caster, RE::Actor* target)
    {
        const auto* player = RE::PlayerCharacter::GetSingleton();
        if (!RuntimeReady() || !player || caster != player || target != player) {
            return;
        }
        queuedPower.store(loadGeneration.load() + 1);
        spdlog::info("Size Scaler power effect started for the player; queuing HUD request");
        if (const auto* tasks = SKSE::GetTaskInterface()) {
            tasks->AddTask(ProcessPowerRequest);
        }
    }

    bool RegisterPowerBinding(RE::BSScript::IVirtualMachine* vm)
    {
        vm->RegisterFunction("RequestToggle", "ScalerPhoneNative", RequestPowerToggle);
        return true;
    }
}
