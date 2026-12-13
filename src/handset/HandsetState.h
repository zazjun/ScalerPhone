// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "InputDispatch.h"

#include <atomic>
#include <chrono>
#include <optional>
#include <type_traits>

namespace ScalerPhone
{
    constexpr bool NeedsPhoneTimer(bool ready, bool sessionBlocked, bool hud, bool settingsMenu, bool optionalKey,
                                   bool equipped = false)
    {
        return ready && !sessionBlocked && (hud || settingsMenu || optionalKey || equipped);
    }
    enum class PhoneHand { none, left, right };

    constexpr PhoneHand HeldPhoneHand(bool left, bool right, bool usablePose)
    {
        if (!usablePose || left == right) {
            return PhoneHand::none;
        }
        return left ? PhoneHand::left : PhoneHand::right;
    }

    constexpr bool SameHeldHand(PhoneHand opened, PhoneHand current)
    {
        return opened != PhoneHand::none && opened == current;
    }

    struct HandsetEquipment
    {
        PhoneHand equipped{};
        bool bothEquipped{};
    };

    constexpr HandsetEquipment ReadHandsetEquipment(bool leftIsPhone, bool rightIsPhone)
    {
        return {HeldPhoneHand(leftIsPhone, rightIsPhone, true), leftIsPhone && rightIsPhone};
    }

    enum class PhoneAccess { equipped, held, unequipped };

    constexpr bool PhoneSessionAllowed(PhoneAccess access, PhoneHand opened, HandsetEquipment equipment,
                                       bool drawn, bool usablePose, bool allowUnequipped)
    {
        if (equipment.bothEquipped) return false;
        if (access == PhoneAccess::unequipped) return allowUnequipped && equipment.equipped == PhoneHand::none;
        return SameHeldHand(opened, equipment.equipped) && (!drawn || usablePose)
            && (access != PhoneAccess::held || drawn);
    }

    constexpr bool PhoneControlsAllowed(bool activeSession, bool equipChangePending)
    {
        return activeSession && !equipChangePending;
    }

    constexpr bool HandsetScreenEligible(HandsetEquipment equipment, bool drawn, bool usablePose)
    {
        return !equipment.bothEquipped && equipment.equipped != PhoneHand::none && drawn && usablePose;
    }

    class HandsetEquipChange
    {
    public:
        void Mark(ScaleInputBridge& input)
        {
            pending_.store(true);
            input.Revoke();
        }

        bool Pending() const { return pending_.load(); }
        bool Consume() { return pending_.exchange(false); }

    private:
        std::atomic_bool pending_{};
    };

    // If a save starts with both hands occupied, retain the right hand.
    constexpr PhoneHand OldPhoneHand(PhoneHand lastSingle)
    {
        return lastSingle == PhoneHand::right ? PhoneHand::right : PhoneHand::left;
    }

    template<class Lists, class Markers>
    auto FindUniqueWornHandset(PhoneHand side, Lists& lists, Markers markers)
    {
        std::remove_cvref_t<decltype(*lists.begin())> match{};
        for (auto* extra : lists) {
            if (!extra) continue;
            const auto worn = markers(*extra);
            // Combined markers claim both sides, so even a separate match is ambiguous.
            if (worn.bothEquipped) return decltype(match){};
            if (SameHeldHand(side, worn.equipped)) {
                if (match) return decltype(match){};
                match = extra;
            }
        }
        return match;
    }

    class HandsetExclusivity
    {
    public:
        using Clock = std::chrono::steady_clock;

        void Observe(HandsetEquipment equipment)
        {
            bothEquipped_ = equipment.bothEquipped;
            if (!bothEquipped_) {
                lastEquippedHand_ = equipment.equipped;
                nextAttempt_ = {};
            }
        }

        bool TryBegin(Clock::time_point now)
        {
            if (!bothEquipped_ || now < nextAttempt_) return false;
            nextAttempt_ = now + std::chrono::milliseconds(250);
            return true;
        }

        bool BothEquipped() const { return bothEquipped_; }
        PhoneHand LastEquippedHand() const { return lastEquippedHand_; }

    private:
        Clock::time_point nextAttempt_{};
        PhoneHand lastEquippedHand_{};
        bool bothEquipped_{};
    };

    enum class StanceAction { none, open, close };

    class PhoneStance
    {
    public:
        StanceAction Observe(bool drawn, bool equipped, bool mayOpen, bool hudOpen)
        {
            const bool entered = previous_ == false && drawn;
            const bool exited = previous_ == true && !drawn;
            previous_ = drawn;
            if (!drawn || !equipped || hudOpen) pending_ = false;
            else if (entered) pending_ = true;
            if (exited && hudOpen) return StanceAction::close;
            return pending_ && mayOpen ? StanceAction::open : StanceAction::none;
        }

        void CancelOpen() { pending_ = false; }

    private:
        std::optional<bool> previous_;
        bool pending_{};
    };
}
