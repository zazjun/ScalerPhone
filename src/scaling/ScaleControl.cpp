// SPDX-License-Identifier: Apache-2.0
#include "ScaleControl.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>

namespace ScalerPhone
{
    std::optional<double> EstimateHeightMeters(const ActorState& actor, std::optional<double> actual)
    {
        if (!actor.human || !actual || !std::isfinite(*actual) || *actual <= 0.0) {
            return {};
        }
        return *actual * 1.82;
    }

    namespace
    {
        constexpr auto steps = std::array{ 0.01, 0.10, 1.00 };
        constexpr double epsilon = 1e-10;

        struct NativeRange
        {
            double quantum;
            double safeCeiling;

            double Floor(const ScaleOptions& options) const
            {
                return std::max(1.0, std::ceil(options.minimum / quantum - epsilon));
            }

            double Ceiling(const ScaleOptions& options) const
            {
                return options.maximum > 0.0
                    ? std::min(safeCeiling, std::floor(options.maximum / quantum + epsilon)) : safeCeiling;
            }

            bool Safe(double raw) const
            {
                return raw >= 1.0 - epsilon && raw <= safeCeiling + epsilon;
            }

            bool Allows(double from, double to, const ScaleOptions& options) const
            {
                return Safe(to) && (to > from ? to <= Ceiling(options) + epsilon
                    : to < from ? to >= Floor(options) - epsilon : true);
            }
        };

        std::optional<NativeRange> Range(const NativeScale& sample)
        {
            const auto quantum = sample.overallPerReference / 100.0;
            if (!std::isfinite(quantum) || quantum <= 0 || sample.actual == 0
                || !std::isfinite(quantum * std::max<double>(sample.actual, 1000.0))
                || (sample.personalLimit && (!std::isfinite(*sample.personalLimit) || *sample.personalLimit <= 0.0))) {
                return {};
            }
            const auto ceiling = sample.personalLimit
                ? std::min(1000.0, std::floor(*sample.personalLimit / quantum + epsilon)) : 1000.0;
            return ceiling >= 1.0 ? std::optional(NativeRange{quantum, ceiling}) : std::nullopt;
        }

    }

    bool ValidPhoneBound(double value)
    {
        return std::isfinite(value) && value >= 0.0 && value <= std::numeric_limits<float>::max();
    }

    bool EligibleActor(const Observation& sample)
    {
        const auto& actor = sample.actor;
        const auto& player = sample.playerScene;
        return actor.id && actor.isActor && actor.alive
            && actor.scene.loaded && player.loaded && actor.scene.id
            && actor.scene.id == player.id && actor.scene.interior == player.interior;
    }

    bool ClassifyHumanoidSkeleton(const HumanoidSkeletonNodes& bones, std::string_view model)
    {
        if ((bones.root || bones.pelvis) && bones.spine && bones.head && (bones.leftHand || bones.rightHand)) {
            return true;
        }
        std::string path(model);
        for (auto& c : path) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            if (c == '/') c = '\\';
        }
        std::string_view relative(path);
        if (relative.starts_with("meshes\\")) relative.remove_prefix(7);
        constexpr auto character = std::string_view("actors\\character\\");
        if (!relative.starts_with(character)) return false;
        relative.remove_prefix(character.size());
        return relative == "character assets\\skeleton.nif"
            || relative == "character assets\\skeleton_female.nif"
            || relative == "character assets female\\skeleton_female.nif";
    }

    bool ScaleControl::Configure(const ScaleOptions& options)
    {
        if (!ValidPhoneBound(options.minimum) || !ValidPhoneBound(options.maximum)
            || InvertedPhoneBounds(options.minimum, options.maximum) || (options.mode != ScaleMode::immediate
                && (!std::isfinite(options.unitsPerSecond) || options.unitsPerSecond < 0.01 || options.unitsPerSecond > 10.0))) {
            return false;
        }
        if (!resetting_ && (options.minimum != options_.minimum || options.maximum != options_.maximum
            || options.onlyFemaleGrowth != options_.onlyFemaleGrowth)) {
            CancelMotion();
        }
        options_ = options;
        return true;
    }

    bool ScaleControl::Bind(const Observation& sample, bool open)
    {
        if (!open || !EligibleActor(sample)) {
            return false;
        }
        CancelMotion();
        target_ = sample.actor.id;
        return true;
    }

    void ScaleControl::Forget()
    {
        target_ = 0;
        CancelMotion();
    }

    void ScaleControl::CancelMotion()
    {
        advancing_ = false;
        resetting_ = false;
        pending_.reset();
        requested_.reset();
    }

    bool ScaleControl::CycleStep(int direction, bool open)
    {
        if (!open || (direction != -1 && direction != 1)) {
            return false;
        }
        stepIndex_ = (stepIndex_ + direction + 3) % 3;
        return true;
    }

    double ScaleControl::Step() const
    {
        return steps[static_cast<std::size_t>(stepIndex_)];
    }

    bool ScaleControl::SetStep(double value)
    {
        const auto found = std::find(steps.begin(), steps.end(), value);
        if (found == steps.end()) {
            return false;
        }
        stepIndex_ = static_cast<int>(found - steps.begin());
        return true;
    }

    bool ScaleControl::CanWrite(const Observation& sample, bool writable) const
    {
        return writable && target_ == sample.actor.id && EligibleActor(sample)
            && Range(sample.scale).has_value();
    }

    bool ScaleControl::CanGrow(const ActorState& actor) const
    {
        return actor.isActor && actor.alive
            && (!options_.onlyFemaleGrowth || actor.sex == Sex::female);
    }

    std::optional<double> ScaleControl::EffectiveMinimum(const Observation& sample) const
    {
        const auto range = Range(sample.scale);
        if (!range || !range->Safe(range->Floor(options_))) return {};
        return range->Floor(options_) * range->quantum;
    }

    std::optional<double> ScaleControl::EffectiveMaximum(const Observation& sample) const
    {
        const auto range = Range(sample.scale);
        if (!range || !range->Safe(range->Ceiling(options_))) return {};
        return range->Ceiling(options_) * range->quantum;
    }

    bool ScaleControl::AllowsPendingWrite(const Observation& sample, ReferenceScale command) const
    {
        const auto range = Range(sample.scale);
        return pending_ == command && range && range->Safe(command)
            && MatchesNaturalReset(sample.scale)
            && (resetting_ || (range->Allows(sample.scale.actual, command, options_)
                && (command <= sample.scale.actual || CanGrow(sample.actor))));
    }

    bool ScaleControl::MatchesNaturalReset(const NativeScale& scale) const
    {
        if (!resetting_ || !UsesNaturalReset()) return true;
        const auto original = scale.baseline.TrustedReference();
        return original && requested_ == *original * (scale.overallPerReference / 100.0);
    }

    bool ScaleControl::Queue(const Observation& sample, double goal, bool reset)
    {
        const auto& scale = sample.scale;
        const auto range = *Range(scale);
        if (pending_) return false;
        const auto actual = range.quantum * scale.actual;
        if (!requested_ || confirmed_ != scale.actual || factor_ != scale.overallPerReference) {
            confirmed_ = scale.actual;
            factor_ = scale.overallPerReference;
            trajectory_ = actual;
        }
        requested_ = goal;
        direction_ = (goal > actual) - (goal < actual);
        resetting_ = reset;
        advancing_ = true;
        return true;
    }

    std::optional<double> ScaleControl::NudgeGoal(const Observation& sample, int notches, bool keepGoal) const
    {
        if (!notches || pending_ || !CanWrite(sample, true) || (notches > 0 && !CanGrow(sample.actor))) {
            return {};
        }
        const auto& scale = sample.scale;
        const auto range = *Range(scale);
        const auto actual = scale.actual * range.quantum;
        const bool matched = confirmed_ == scale.actual && factor_ == scale.overallPerReference;
        const auto from = requested_ && !resetting_ && (matched || (keepGoal && factor_ == scale.overallPerReference))
            ? *requested_ : actual;
        const bool grow = notches > 0;
        const auto bound = (grow ? range.Ceiling(options_) : range.Floor(options_)) * range.quantum;
        if (grow ? std::max(actual, from) >= bound : std::min(actual, from) <= bound) return {};
        const auto next = from + notches * Step();
        const auto goal = grow ? std::min(next, bound) : std::max(next, bound);
        if (goal == from || (from != actual && !matched && (grow ? goal <= actual : goal >= actual))
            || !range.Allows(scale.actual, goal / range.quantum, options_)) return {};
        return goal;
    }

    ScaleDirections ScaleControl::Directions(const Observation& sample, bool keepGoal) const
    {
        return {NudgeGoal(sample, 1, keepGoal).has_value(), NudgeGoal(sample, -1, keepGoal).has_value()};
    }

    bool ScaleControl::Nudge(const Observation& sample, int notches, bool writable, bool keepGoal)
    {
        const auto goal = writable ? NudgeGoal(sample, notches, keepGoal) : std::nullopt;
        return goal && Queue(sample, *goal);
    }

    bool ScaleControl::Resume(const Observation& sample, bool writable)
    {
        if (!requested_ || pending_ || !CanWrite(sample, writable) || sample.scale.overallPerReference != factor_
            || !MatchesNaturalReset(sample.scale)) {
            CancelMotion();
            return false;
        }
        const auto range = *Range(sample.scale);
        const auto raw = *requested_ / range.quantum;
        const auto actual = sample.scale.actual * range.quantum;
        const auto direction = (*requested_ > actual) - (*requested_ < actual);
        if (!range.Safe(raw) || (!resetting_ && (!range.Allows(sample.scale.actual, raw, options_)
            || (direction != 0 && direction != direction_) || (direction > 0 && !CanGrow(sample.actor))))) {
            CancelMotion();
            return false;
        }
        confirmed_ = sample.scale.actual;
        trajectory_ = actual;
        return true;
    }

    bool ScaleControl::Reset(const Observation& sample, bool writable)
    {
        if (!CanWrite(sample, writable)) {
            return false;
        }
        const auto range = *Range(sample.scale);
        if (options_.reset == ResetMode::natural) {
            const auto authored = sample.scale.baseline.TrustedReference();
            if (!authored || !range.Safe(*authored)) {
                return false;
            }
            return Queue(sample, *authored * range.quantum, true);
        }
        if (!range.Safe(1.0 / range.quantum)) {
            return false;
        }
        return Queue(sample, 1.0, true);
    }

    std::optional<ReferenceScale> ScaleControl::Advance(const Observation& sample, double seconds, bool writable)
    {
        if (!IsMoving()) {
            return {};
        }
        if (!CanWrite(sample, writable) || sample.scale.actual != confirmed_
            || sample.scale.overallPerReference != factor_ || !MatchesNaturalReset(sample.scale)) {
            CancelMotion();
            return {};
        }
        if (pending_) {
            return {};
        }
        const auto range = *Range(sample.scale);
        const auto goal = *requested_;
        if (!range.Safe(goal / range.quantum) || (!resetting_ && (!range.Allows(confirmed_, goal / range.quantum, options_)
            || (!CanGrow(sample.actor) && goal > range.quantum * confirmed_)))) {
            CancelMotion();
            return {};
        }
        const bool increasing = goal >= trajectory_;
        if (options_.mode == ScaleMode::immediate) {
            trajectory_ = goal;
            advancing_ = false;
        } else {
            if (!std::isfinite(seconds) || seconds <= 0) return {};
            const auto amount = options_.unitsPerSecond * std::min(seconds, maxMotionTick);
            if (std::abs(goal - trajectory_) <= amount + epsilon) {
                trajectory_ = goal;
                advancing_ = false;
            } else {
                trajectory_ += increasing ? amount : -amount;
            }
        }

        const auto raw = trajectory_ / range.quantum;
        if (!range.Safe(raw)) {
            return {};
        }
        auto next = std::round(raw);
        if (advancing_) {
            next = increasing ? std::max<double>(confirmed_, std::floor(raw + epsilon))
                              : std::min<double>(confirmed_, std::ceil(raw - epsilon));
        }
        const auto command = static_cast<ReferenceScale>(std::clamp(next, 1.0, range.safeCeiling));
        if (command == confirmed_) {
            if (!advancing_) {
                requested_.reset();
            }
            return {};
        }
        pending_ = command;
        if (!AllowsPendingWrite(sample, command)) {
            CancelMotion();
            return {};
        }
        return command;
    }

    bool ScaleControl::Confirm(ReferenceScale actual)
    {
        if (!pending_ || actual != *pending_) {
            CancelMotion();
            return false;
        }
        confirmed_ = actual;
        pending_.reset();
        if (!advancing_) {
            requested_.reset();
        }
        return true;
    }

    bool HoldRepeat::Configure(double delay, double interval)
    {
        if (!std::isfinite(delay) || delay < 0.05 || delay > 2.0
            || !std::isfinite(interval) || interval < 0.02 || interval > 1.0) {
            return false;
        }
        Cancel();
        delay_ = delay;
        interval_ = interval;
        return true;
    }

    bool HoldRepeat::Press(int direction)
    {
        if ((direction != -1 && direction != 1) || direction == direction_) {
            return false;
        }
        direction_ = direction;
        untilRepeat_ = delay_;
        return true;
    }

    void HoldRepeat::Release(int direction)
    {
        if (direction == direction_) {
            Cancel();
        }
    }

    void HoldRepeat::Cancel()
    {
        direction_ = 0;
        untilRepeat_ = 0.0;
    }

    int HoldRepeat::Advance(double seconds)
    {
        if (!direction_ || !std::isfinite(seconds) || seconds <= 0) {
            return 0;
        }
        untilRepeat_ -= std::min(seconds, maxMotionTick);
        if (untilRepeat_ > epsilon) {
            return 0;
        }
        const auto repeats = 1 + static_cast<int>(std::floor((epsilon - untilRepeat_) / interval_));
        untilRepeat_ += repeats * interval_;
        return direction_ * repeats;
    }
}
