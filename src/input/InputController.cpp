// SPDX-License-Identifier: Apache-2.0
#include <RE/Skyrim.h>
#include <Windows.h>
#include <spdlog/spdlog.h>

#include "InputController.h"

namespace ScalerPhone
{
    namespace
    {
        constexpr std::uint32_t wheelUp = 8;
        constexpr std::uint32_t wheelDown = 9;
        constexpr AttackUserEvents attackEvents{"Left Attack/Block", "Right Attack/Block", "Dual Attack"};
        static_assert(RE::ControlMap::kInvalid == HandsetAttackKeys::unmapped);
        static_assert(RE::INPUT_DEVICE::kKeyboard == 0 && RE::INPUT_DEVICE::kMouse == 1 && RE::INPUT_DEVICE::kGamepad == 2);
    }

    HandsetAttackKeys ReadHandsetAttackKeys()
    {
        HandsetAttackKeys keys;
        const auto* map = RE::ControlMap::GetSingleton();
        const auto* events = RE::UserEvents::GetSingleton();
        if (!map || !events) return keys;
        for (unsigned index = 0; index < keys.devices.size(); ++index) {
            const auto device = static_cast<RE::INPUT_DEVICE>(index);
            const auto mapped = [&](std::string_view action) -> std::uint16_t {
                const auto key = map->GetMappedKey(action, device);
                // An ambiguous raw code cannot override the engine's choice of action.
                return key < 0xFFFF && key != HandsetAttackKeys::unmapped && map->GetUserEventName(key, device) == action
                    ? static_cast<std::uint16_t>(key) : HandsetAttackKeys::unmapped;
            };
            keys.devices[index] = {mapped(events->leftAttack), mapped(events->rightAttack), mapped(events->dualAttack)};
        }
        return keys;
    }

    PhoneAttackEvent RoutePhoneAttack(const RE::ButtonEvent& button, const HandsetAttackState& state)
    {
        if (!state.hudActive && !(state.drawn && (state.equipment.equipped != PhoneHand::none || state.equipment.bothEquipped))) {
            return {};
        }
        const std::string_view event = button.QUserEvent();
        const auto mapped = state.keys.Resolve(static_cast<unsigned>(button.GetDevice()), button.GetIDCode(), attackEvents);
        const auto action = ResolveHandsetAction(event, mapped, state.gameplayMapping);
        return {RouteHandsetAttack(state.equipment, state.drawn, state.ProbeHand(), action, attackEvents, button.IsDown()), event, mapped, action,
            action == attackEvents.left || action == attackEvents.right || action == attackEvents.dual};
    }

    bool RouteScaleInput(const RE::ButtonEvent& button, ScaleInputBridge::Permit permit,
                         const InputRouting& input, WheelPoll& wheel, bool rawWheel, ScaleInputBridge& scaleInputs)
    {
        // The dispatch owns this event. Queue only values through the revocable permit.
        if (!permit.id) {
            return false;
        }
        const auto key = button.GetIDCode();
        std::optional<ScaleInput> action;
        if (button.GetDevice() == RE::INPUT_DEVICE::kKeyboard && input.arrows && key != 0) {
            if (key == input.stepDown || key == input.stepUp) {
                if (button.IsDown()) {
                    action = key == input.stepUp ? ScaleInput{ ScaleInputKind::step, 1 }
                                                 : ScaleInput{ ScaleInputKind::unbind, 0 };
                }
            } else if (key == input.grow || key == input.shrink) {
                const int direction = key == input.grow ? 1 : -1;
                if (permit.canHold && (button.IsDown() || button.IsUp())) {
                    action = ScaleInput{ button.IsDown() ? ScaleInputKind::press : ScaleInputKind::release, direction };
                }
            } else {
                return false;
            }
        } else if (button.GetDevice() == RE::INPUT_DEVICE::kMouse && input.wheel
                   && (key == wheelUp || key == wheelDown)) {
            return RouteScaleWheel(scaleInputs, permit, ScaleInputBridge::Clock::now(), wheel,
                                   rawWheel, key == wheelUp ? 1 : -1, button.IsPressed(), button.IsDown());
        } else {
            return false;
        }
        if (!scaleInputs.Submit(permit, ScaleInputBridge::Clock::now(), action)) {
            return false;
        }
        if (action) {
            spdlog::debug("Scale input queued: key={} kind={} value={} thread={}",
                          key, static_cast<int>(action->kind), action->direction, GetCurrentThreadId());
        }
        return true;
    }

}
