// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "HandsetState.h"
#include <utility>

namespace ScalerPhone
{
    enum class PowerState : std::uint8_t { awaitingEquip = 0, grantPending = 1, complete = 2 };

    template <class IsPlayer>
    bool IsHandsetEquipEvent(std::uint32_t base, std::uint32_t handset, IsPlayer isPlayer)
    {
        return base == handset && isPlayer();
    }

    struct GrantState
    {
        PowerState powerState{PowerState::awaitingEquip};

        // Only a readback from one actual hand slot can establish eligibility.
        bool ObserveEquipped(HandsetEquipment equipment)
        {
            if (powerState != PowerState::awaitingEquip || equipment.bothEquipped ||
                equipment.equipped == PhoneHand::none) return false;
            powerState = PowerState::grantPending;
            return true;
        }

        void ReconcileLoaded(HandsetEquipment equipment, bool hasPower)
        {
            if (hasPower) {
                powerState = PowerState::complete;
            } else {
                ObserveEquipped(equipment);
            }
        }

        template <class HasPower, class AddPower>
        void TryGrantPower(HasPower hasPower, AddPower addPower)
        {
            if (powerState != PowerState::grantPending) return;
            if (!hasPower()) {
                addPower();
                if (!hasPower()) return;
            }
            powerState = PowerState::complete;
        }
    };

    class EquipGrantCheck
    {
    public:
        using Clock = std::chrono::steady_clock;

        // Only Pending is read without the current save's grant lock.
        void Request(Clock::time_point now)
        {
            ++sequence_;
            deadline_.store(now + std::chrono::milliseconds(150));
        }
        void Clear()
        {
            ++sequence_;
            deadline_.store({});
        }
        bool Pending() const { return deadline_.load() != Clock::time_point{}; }
        std::uint64_t Sequence() const { return sequence_; }

        std::optional<std::uint64_t> OnEquipEvent(const GrantState& state, bool equipped,
            bool correctingDualEquip, Clock::time_point now)
        {
            if (state.powerState != PowerState::awaitingEquip) return {};
            if (!equipped) {
                // Removing the old slot during our dual-equip correction is expected.
                if (!correctingDualEquip) Clear();
                return {};
            }
            Request(now);
            return sequence_;
        }

        bool Poll(GrantState& state, HandsetEquipment equipment, Clock::time_point now, std::uint64_t sequence)
        {
            const auto deadline = deadline_.load();
            if (sequence != sequence_ || deadline == Clock::time_point{}) return false;
            // Expiry ends repeat polling after one final slot verification.
            state.ObserveEquipped(equipment);
            if (now >= deadline || state.powerState != PowerState::awaitingEquip) Clear();
            return state.powerState == PowerState::grantPending;
        }

    private:
        std::uint64_t sequence_{};
        std::atomic<Clock::time_point> deadline_{};
    };

    enum class GrantRuntimeState { awaitingDataLoaded, ready, terminated };

    class GrantRetryTimer
    {
    public:
        template <class CancelTimer>
        void Cancel(CancelTimer cancel)
        {
            if (id_) cancel(std::exchange(id_, 0));
        }

        template <class StartTimer, class CancelTimer>
        bool Schedule(GrantRuntimeState runtime, unsigned generation, StartTimer start, CancelTimer cancel)
        {
            if (runtime == GrantRuntimeState::terminated) {
                Cancel(cancel);
                return true;
            }
            if (id_ && generation_ == generation) return true;
            Cancel(cancel);
            generation_ = generation;
            id_ = start();
            return id_ != 0;
        }

        template <class CancelTimer>
        std::optional<unsigned> Take(std::uintptr_t id, CancelTimer cancel)
        {
            if (!id_ || id_ != id) return {};
            Cancel(cancel);
            return generation_;
        }

    private:
        std::uintptr_t id_{};
        unsigned generation_{};
    };
}
