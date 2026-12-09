// SPDX-License-Identifier: Apache-2.0
#include "InputDispatch.h"
#include "HandsetState.h"
#include "ScaleControl.h"

#include <utility>

namespace ScalerPhone
{
    namespace
    {
        bool RequiresTarget(ScaleInputKind kind)
        {
            return kind != ScaleInputKind::step && kind != ScaleInputKind::unbind;
        }
    }

    std::string_view HandsetAttackKeys::Resolve(unsigned device, unsigned key, AttackUserEvents attacks) const
    {
        if (device >= devices.size() || key == unmapped || key >= 0xFFFF) return {};
        const auto& keys = devices[device];
        if (key == keys.left) return attacks.left;
        if (key == keys.right) return attacks.right;
        if (key == keys.dual) return attacks.dual;
        return {};
    }

    PhoneHand ResolveProbeHand(PhoneHand equipped, PhoneHand lastValidHand)
    {
        if (equipped != PhoneHand::none) return equipped;
        return lastValidHand != PhoneHand::none ? lastValidHand : PhoneHand::right;
    }

    HandsetAttackRoute RouteHandsetAttack(HandsetEquipment equipment, bool drawn, PhoneHand probeHand, std::string_view action,
                                          AttackUserEvents attacks, bool down)
    {
        if (action.empty()) return {};
        const bool protectDrawn = drawn && (equipment.bothEquipped || equipment.equipped != PhoneHand::none);
        // The individual attack owns the edge. A combined attack would also fire the protected hand.
        if (action == attacks.dual) return {protectDrawn || probeHand != PhoneHand::none, false};
        const auto hand = action == attacks.left ? PhoneHand::left : action == attacks.right ? PhoneHand::right : PhoneHand::none;
        if (hand == PhoneHand::none) return {};
        const bool probe = hand == probeHand;
        const bool physical = protectDrawn && (equipment.bothEquipped || hand == equipment.equipped);
        return {probe || physical, probe && down};
    }

    void WheelPoll::Begin(std::int32_t delta)
    {
        raw_ = delta;
        consumed_ = 0;
    }

    std::optional<int> WheelPoll::Press(int direction)
    {
        if (consumed_ || !raw_ || direction != (raw_ > 0 ? 1 : -1)) {
            return {};
        }
        consumed_ = direction;
        return detents_.Accumulate(std::exchange(raw_, 0), true);
    }

    void WheelPoll::End()
    {
        if (raw_ != 0) {
            Cancel();
        }
    }

    void WheelPoll::Cancel()
    {
        raw_ = 0;
        consumed_ = 0;
        detents_.Accumulate(0, false);
    }

    ScaleInputBridge::Permit ScaleInputBridge::Current(Clock::time_point now)
    {
        std::scoped_lock lock(mutex_);
        return now < expires_ ? Permit{ id_, canNudge_, canHold_ } : Permit{};
    }

    bool ScaleInputBridge::Submit(Permit permit, Clock::time_point now, std::optional<ScaleInput> event)
    {
        std::scoped_lock lock(mutex_);
        if (permit.id != id_ || now >= expires_) {
            return false;
        }
        if (event) {
            if ((!canHold_ && RequiresTarget(event->kind)) || (!canNudge_ && event->kind == ScaleInputKind::wheel)) {
                return false;
            }
            if (pending_.size >= pending_.events.size()) {
                ++id_;
                expires_ = {};
                pending_.size = 0;
                return false;
            }
            pending_.events[pending_.size++] = *event;
        }
        return true;
    }

    ScaleInputBridge::Batch ScaleInputBridge::Refresh(Clock::time_point now, bool canNudge)
    {
        return Refresh(now, canNudge, {canNudge, canNudge});
    }

    ScaleInputBridge::Batch ScaleInputBridge::Refresh(Clock::time_point now, bool canHold, ScaleDirections directions)
    {
        std::scoped_lock lock(mutex_);
        const bool canNudge = canHold && (directions.grow || directions.shrink);
        Batch batch{};
        if (now >= expires_) {
            ++id_;
            batch.restarted = true;
        } else if (canNudge_ != canNudge || canHold_ != canHold) {
            ++id_;
            batch.restarted = canHold_ != canHold;
            for (std::size_t i = 0; i < pending_.size; ++i) {
                const auto kind = pending_.events[i].kind;
                if (!RequiresTarget(kind) || (!batch.restarted && kind != ScaleInputKind::wheel)) {
                    batch.events[batch.size++] = pending_.events[i];
                }
            }
        } else {
            batch = pending_;
        }
        pending_.size = 0;
        expires_ = now + lease;
        canNudge_ = canNudge;
        canHold_ = canHold;
        return batch;
    }

    void ScaleInputBridge::OnResetAccepted(HoldRepeat& hold)
    {
        // Submit and the reset boundary share the lock. Keep the lease so later
        // events in the same dispatch can still enqueue with their permit.
        std::scoped_lock lock(mutex_);
        std::size_t retained = 0;
        for (std::size_t i = 0; i < pending_.size; ++i) {
            const auto& action = pending_.events[i];
            if (!RequiresTarget(action.kind)) {
                pending_.events[retained++] = action;
            }
        }
        pending_.size = retained;
        hold.Cancel();
    }

    void ScaleInputBridge::Revoke()
    {
        std::scoped_lock lock(mutex_);
        ++id_;
        expires_ = {};
        pending_.size = 0;
    }

    bool RouteScaleWheel(ScaleInputBridge& bridge, ScaleInputBridge::Permit permit,
                         ScaleInputBridge::Clock::time_point now, WheelPoll& wheel,
                         bool rawWheel, int direction, bool pressed, bool down)
    {
        if (!permit.canNudge) {
            return false;
        }
        std::optional<ScaleInput> action;
        if (pressed) {
            if (const auto detents = wheel.Press(direction)) {
                if (*detents) {
                    action = ScaleInput{ ScaleInputKind::wheel, *detents };
                }
            } else if (!rawWheel && down) {
                action = ScaleInput{ ScaleInputKind::wheel, direction };
            }
        }
        return bridge.Submit(permit, now, action);
    }
}
