// SPDX-License-Identifier: Apache-2.0
#include "GtsMotion.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace ScalerPhone
{
    namespace
    {
        constexpr unsigned resetStagnationLimit = 4;
        constexpr float gtsHardFloor = 0.01F;
        constexpr float gts3550NaturalFloor = 0.0075F;

        bool Positive(double value) { return std::isfinite(value) && value > 0.0; }

        float EffectiveFloor(const GtsScaleSample& sample, double minimum)
        {
            const auto threshold = std::max<double>(minimum, gtsHardFloor);
            auto floor = static_cast<float>(threshold);
            const auto factor = sample.CurrentNatural();
            for (int i = 0; i < 4 && (floor < threshold || (floor / factor) * factor < threshold); ++i) {
                floor = std::nextafter(floor, std::numeric_limits<float>::infinity());
            }
            return floor;
        }

        std::optional<double> GtsCeiling(const GtsScaleSample& sample, std::optional<double> configuredLimit)
        {
            const auto factor = sample.CurrentNatural();
            if (!Positive(sample.visual) || !Positive(sample.target) || !Positive(sample.personalLimit)
                || !Positive(sample.naturalWithoutReference) || !Positive(sample.currentReference)
                || !Positive(factor) || (configuredLimit && !ValidPhoneBound(*configuredLimit))) {
                return {};
            }
            // Below this denominator floor, 3.5.5.0 writes and reads in different coordinates.
            if (sample.cap == GtsCapSemantics::overall && factor < gts3550NaturalFloor) return {};
            const double personal = sample.personalLimit;
            const auto userLimit = configuredLimit.value_or(0.0);
            const auto overall = std::min(personal, userLimit > 0.0 ? userLimit : personal);
            // The legacy setter compares the converted command to the unconverted max.
            return sample.cap == GtsCapSemantics::overall ? overall : std::min(overall, personal * factor);
        }

        bool WithinCeiling(const GtsScaleSample& sample, float command, double ceiling)
        {
            const auto factor = sample.CurrentNatural();
            const auto relative = command / factor;
            return command <= ceiling && relative * factor <= ceiling
                && (sample.cap == GtsCapSemantics::overall || relative <= sample.personalLimit);
        }

        bool GtsSafetyAllows(const GtsScaleSample& sample, float command)
        {
            const auto ceiling = GtsCeiling(sample, {});
            if (!ceiling || !Positive(command) || command < gtsHardFloor || !WithinCeiling(sample, command, *ceiling)) {
                return false;
            }
            return (command / sample.CurrentNatural()) * sample.CurrentNatural() >= gtsHardFloor;
        }
    }

    GtsCapSemantics GtsCapForBinary(bool is3550, std::string_view sha256)
    {
        // GTS_3.5.5.0_DIY and GTS_3.5.5.0_DIY_CN were verified at the V1 setter.
        // SKSE version metadata and the V1 interface are shared by unverified DIY builds.
        constexpr auto diy = "7fa86292cd8f1bbc59bc28c6caa222b6f0456eaac21782048b9e2ccbdf151762";
        constexpr auto diyCn = "da82733401ee068e6659248c70fb1379d1cfc9bfb8fa38330c5a8b3c8300116f";
        return is3550 && (sha256 == diy || sha256 == diyCn)
            ? GtsCapSemantics::overall : GtsCapSemantics::legacyConservative;
    }

    std::optional<float> GtsEffectiveLimit(const GtsScaleSample& sample, std::optional<double> configuredLimit)
    {
        const auto ceiling = GtsCeiling(sample, configuredLimit);
        if (!ceiling) return {};
        auto limit = static_cast<float>(*ceiling);
        // Adjacent commands can round to the same converted value.
        for (int i = 0; i < 4 && !WithinCeiling(sample, limit, *ceiling); ++i) {
            limit = std::nextafter(limit, 0.0F);
        }
        return Positive(limit) && WithinCeiling(sample, limit, *ceiling) ? std::optional(limit) : std::nullopt;
    }

    bool GtsWriteAllowed(const GtsScaleSample& sample, float command, double minimum,
                         std::optional<double> configuredLimit, bool canGrow)
    {
        if (!GtsSafetyAllows(sample, command)) return false;
        const auto applied = (command / sample.CurrentNatural()) * sample.CurrentNatural();
        if (!canGrow && std::max(command, applied) > std::min(sample.target, sample.visual)) return false;
        if (command > sample.target) {
            const auto ceiling = GtsCeiling(sample, configuredLimit);
            return ceiling && std::max(sample.target, sample.visual) < *ceiling && applied >= sample.target
                && WithinCeiling(sample, command, *ceiling);
        }
        if (command < sample.target) {
            const auto floor = EffectiveFloor(sample, minimum);
            return std::min(sample.target, sample.visual) > floor && command >= floor
                && applied <= sample.target && applied >= std::max<double>(minimum, gtsHardFloor);
        }
        return applied == sample.target;
    }

    bool GtsMotion::Configure(const ScaleOptions& options, std::optional<double> maximum)
    {
        if (!ValidPhoneBound(options.minimum) || !ValidPhoneBound(maximum.value_or(0.0))
            || InvertedPhoneBounds(options.minimum, maximum.value_or(0.0))
            || (options.mode != ScaleMode::immediate
                && (!Positive(options.unitsPerSecond) || options.unitsPerSecond < 0.01 || options.unitsPerSecond > 10.0))) {
            return false;
        }
        Cancel();
        options_ = options;
        maximum_ = maximum && *maximum > 0.0 ? maximum : std::nullopt;
        return true;
    }

    std::optional<float> GtsMotion::Limit(const GtsScaleSample& sample) const
    {
        const auto limit = GtsEffectiveLimit(sample, maximum_);
        return limit && *limit >= gtsHardFloor ? limit : std::nullopt;
    }

    std::optional<float> GtsMotion::Minimum(const GtsScaleSample& sample) const
    {
        const auto hardLimit = GtsEffectiveLimit(sample, {});
        const auto floor = EffectiveFloor(sample, options_.minimum);
        return hardLimit && floor <= *hardLimit ? std::optional(floor) : std::nullopt;
    }

    bool GtsMotion::CanWrite(const GtsScaleSample& sample, float command, bool canGrow, bool holdVisual) const
    {
        if (!holdVisual && IsResetting() && options_.reset == ResetMode::natural) {
            const auto baseline = sample.NaturalResetScale();
            if (!baseline || *baseline != *requested_) return false;
        }
        return IsResetting() || holdVisual ? GtsSafetyAllows(sample, command)
            : GtsWriteAllowed(sample, command, options_.minimum, maximum_, canGrow);
    }

    bool GtsMotion::Matches(const GtsScaleSample& sample) const
    {
        // GTS can adjust its outstanding target slightly between consecutive reads.
        // Preserve the absolute user goal across small drift, but yield to external changes.
        const float tolerance = std::min(0.002F, confirmedTarget_ * 0.001F);
        return sample.CurrentNatural() == natural_ && Positive(sample.target)
            && std::abs(sample.target - confirmedTarget_) <= tolerance;
    }

    bool GtsMotion::Queue(const GtsScaleSample& sample, float goal, bool canGrow, bool reset)
    {
        if (pending_ || !(reset ? GtsSafetyAllows(sample, goal)
            : GtsWriteAllowed(sample, goal, options_.minimum, maximum_, canGrow))) {
            return false;
        }
        const auto from = canGrow ? sample.target : std::min(sample.target, sample.visual);
        if (reset || IsResetting() || !moving_ || !Matches(sample)) {
            confirmedTarget_ = sample.target;
            natural_ = sample.CurrentNatural();
            trajectory_ = from;
        }
        if (reset) {
            resetBestDistance_ = std::abs(trajectory_ - goal);
            resetStalledTicks_ = 0;
            lastWrite_.reset();
        }
        resetStalled_ = false;
        requested_ = goal;
        direction_ = (goal > from) - (goal < from);
        resetting_ = reset;
        moving_ = true;
        return true;
    }

    std::optional<float> GtsMotion::NudgeGoal(const GtsScaleSample& sample, int count, double step, bool canGrow,
                                             bool keepGoal) const
    {
        if (pending_ || !count || !Positive(step) || (count > 0 && !canGrow)) return {};
        const bool grow = count > 0;
        const auto bound = grow ? Limit(sample) : Minimum(sample);
        if (!bound) return {};
        const bool matched = Matches(sample);
        const bool accumulate = moving_ && !IsResetting()
            && (matched || (keepGoal && sample.CurrentNatural() == natural_));
        double from = accumulate ? *requested_ : sample.target;
        if (!canGrow) {
            from = std::min<double>(from, sample.visual);
        }
        if (grow ? std::max({from, double(sample.target), double(sample.visual)}) >= *bound
            : std::min({from, double(sample.target), double(sample.visual)}) <= *bound) return {};
        const auto next = from + count * step;
        const auto goal = static_cast<float>(grow ? std::min(next, double(*bound)) : std::max(next, double(*bound)));
        if (goal == static_cast<float>(from)
            || (accumulate && sample.target != confirmedTarget_ && (grow ? goal <= sample.target : goal >= sample.target))
            || !GtsWriteAllowed(sample, goal, options_.minimum, maximum_, canGrow)) return {};
        return goal;
    }

    ScaleDirections GtsMotion::Directions(const GtsScaleSample& sample, double step, bool canGrow, bool keepGoal) const
    {
        return {NudgeGoal(sample, 1, step, canGrow, keepGoal).has_value(),
                NudgeGoal(sample, -1, step, canGrow, keepGoal).has_value()};
    }

    bool GtsMotion::Nudge(const GtsScaleSample& sample, int count, double step, bool canGrow, bool keepGoal)
    {
        const auto goal = NudgeGoal(sample, count, step, canGrow, keepGoal);
        return goal && Queue(sample, *goal, canGrow);
    }

    bool GtsMotion::NudgeFromVisible(GtsScaleSample sample, int count, double step, bool canGrow)
    {
        if (!NudgeGoal(sample, count, step, canGrow, false)) return false;
        auto planned = *this;
        planned.Cancel();
        sample.target = sample.visual;
        if (!planned.Nudge(sample, count, step, canGrow)) return false;
        *this = std::move(planned);
        return true;
    }

    bool GtsMotion::Reset(const GtsScaleSample& sample)
    {
        if (options_.reset == ResetMode::natural) {
            const auto goal = sample.NaturalResetScale();
            return goal && Queue(sample, *goal, true, true);
        }
        return Queue(sample, 1.0F, true, true);
    }

    bool GtsMotion::Resume(const GtsScaleSample& sample, bool canGrow)
    {
        const bool reset = IsResetting();
        canGrow = canGrow || reset;
        const auto from = canGrow ? sample.target : std::min(sample.target, sample.visual);
        if (!requested_ || pending_) {
            Cancel();
            return false;
        }
        const auto direction = (*requested_ > from) - (*requested_ < from);
        if (sample.CurrentNatural() != natural_ || (!reset && direction != 0 && direction != direction_)
            || !CanWrite(sample, static_cast<float>(*requested_), canGrow)) {
            Cancel();
            return false;
        }
        confirmedTarget_ = sample.target;
        natural_ = sample.CurrentNatural();
        trajectory_ = from;
        if (reset) {
            resetBestDistance_ = std::abs(trajectory_ - *requested_);
            resetStalledTicks_ = 0;
        }
        return true;
    }

    std::optional<float> GtsMotion::StopOwnedTransition(const GtsScaleSample& sample)
    {
        // Only the exact target acknowledged for our own write is eligible for a hold.
        const auto last = std::exchange(lastWrite_, std::nullopt);
        if (!last || sample.target != *last || sample.CurrentNatural() != lastWriteNatural_
            || std::abs(sample.visual - sample.target) <= 0.0001F || !CanWrite(sample, sample.visual, true, true)) {
            return {};
        }
        return sample.visual;
    }

    void GtsMotion::ObserveTarget(const std::optional<GtsScaleSample>& sample)
    {
        if (lastWrite_ && (!sample || sample->target != *lastWrite_ || sample->CurrentNatural() != lastWriteNatural_)) {
            lastWrite_.reset();
        }
    }

    std::optional<float> GtsMotion::Advance(const GtsScaleSample& sample, double seconds, bool canGrow)
    {
        const bool reset = IsResetting();
        canGrow = canGrow || reset;
        if (!moving_ || pending_) {
            return {};
        }
        const auto goal = static_cast<float>(*requested_);
        const auto from = canGrow ? sample.target : std::min(sample.target, sample.visual);
        const auto direction = (goal > from) - (goal < from);
        if ((reset ? sample.CurrentNatural() != natural_ : !Matches(sample) || (direction != 0 && direction != direction_))
            || !CanWrite(sample, goal, canGrow)) {
            Cancel();
            return {};
        }
        const bool immediate = options_.mode == ScaleMode::immediate;
        if (reset && !immediate && Positive(seconds)) {
            // Compare live targets across ticks. A confirmed write alone may be undone before the next tick.
            const auto distance = std::abs(static_cast<double>(sample.target) - goal);
            if (distance < resetBestDistance_) {
                resetBestDistance_ = distance;
                resetStalledTicks_ = 0;
            } else if (sample.target != confirmedTarget_ || resetStalledTicks_ != 0) {
                // Once interference starts, repeated or alternating targets must beat the last best distance.
                if (++resetStalledTicks_ == resetStagnationLimit) {
                    Cancel();
                    resetStalled_ = true;
                    return {};
                }
            }
        }
        if (sample.target != confirmedTarget_) {
            trajectory_ = canGrow ? sample.target : std::min(sample.target, sample.visual);
            confirmedTarget_ = sample.target;
        }
        if (immediate) {
            trajectory_ = goal;
        } else {
            if (!Positive(seconds)) {
                return {};
            }
            const auto delta = options_.unitsPerSecond * std::min(seconds, maxMotionTick);
            trajectory_ += std::clamp(goal - trajectory_, -delta, delta);
        }
        const auto command = static_cast<float>(trajectory_);
        moving_ = command != goal;
        const bool sameTarget = command == confirmedTarget_ && !(reset && immediate);
        const bool writable = CanWrite(sample, command, canGrow);
        if (sameTarget || !writable) {
            if (reset && (!writable || !moving_)) {
                Cancel();
            } else if (!moving_) {
                requested_.reset();
            }
            return {};
        }
        pending_ = command;
        return pending_;
    }

    bool GtsMotion::Confirm(float acknowledgedTarget)
    {
        if (!pending_ || !Positive(acknowledgedTarget)
            || std::abs(acknowledgedTarget - *pending_) > std::max(1.0e-4F, std::abs(*pending_) * 1.0e-4F)) {
            Cancel();
            return false;
        }
        if (IsResetting() && !moving_) {
            Cancel();
            return true;
        }
        confirmedTarget_ = acknowledgedTarget;
        lastWrite_ = acknowledgedTarget;
        lastWriteNatural_ = natural_;
        pending_.reset();
        if (!moving_) {
            requested_.reset();
        }
        return true;
    }

    void GtsMotion::Cancel()
    {
        resetting_ = false;
        resetStalled_ = false;
        resetStalledTicks_ = 0;
        moving_ = false;
        pending_.reset();
        requested_.reset();
        lastWrite_.reset();
    }
}
