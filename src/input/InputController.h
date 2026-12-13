// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "InputDispatch.h"
#include "HandsetState.h"
#include "Settings.h"

namespace RE { class ButtonEvent; }

namespace ScalerPhone
{
    struct HandsetAttackState
    {
        HandsetEquipment equipment;
        HandsetAttackKeys keys;
        std::uint64_t probeEpoch{};
        unsigned generation{};
        PhoneHand lastValidHand{};
        bool drawn{};
        bool gameplayMapping{};
        bool hudActive{};

        PhoneHand ProbeHand() const
        {
            return hudActive ? ResolveProbeHand(equipment.equipped, lastValidHand) : PhoneHand::none;
        }
    };

    struct PhoneAttackEvent
    {
        HandsetAttackRoute route;
        std::string_view event, mapped, action;
        bool attack{};
    };

    HandsetAttackKeys ReadHandsetAttackKeys();
    PhoneAttackEvent RoutePhoneAttack(const RE::ButtonEvent& button, const HandsetAttackState& state);

    bool RouteScaleInput(const RE::ButtonEvent& button, ScaleInputBridge::Permit permit,
                         const InputRouting& input, WheelPoll& wheel, bool rawWheel, ScaleInputBridge& scaleInputs);
}
