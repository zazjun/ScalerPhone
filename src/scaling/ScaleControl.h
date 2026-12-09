// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace ScalerPhone
{
    using ReferenceScale = std::uint16_t;  // Stored hundredths of the native reference factor.
    using FormID = std::uint32_t;

    enum class Sex { unknown, female, male };
    enum class ScaleMode { smooth, delayed, immediate };
    enum class ResetMode { natural, overallOne };
    enum class NaturalSource { unknown, authored, savedAuthored, indexPending, dynamicWithoutBaseline };

    struct NaturalBaseline
    {
        NaturalSource source{};  // Unknown includes observations with only a live reference scale.
        std::optional<ReferenceScale> reference;

        [[nodiscard]] std::optional<ReferenceScale> TrustedReference() const
        {
            return (source == NaturalSource::authored || source == NaturalSource::savedAuthored)
                && reference && *reference >= 1 && *reference <= 1000 ? reference : std::nullopt;
        }
    };

    constexpr bool IsDynamicReference(FormID reference) { return (reference >> 24) == 0xFF; }

    struct Scene
    {
        FormID id{};
        bool interior{};
        bool loaded{};
    };

    struct ActorState
    {
        FormID id{};
        Scene scene{};
        Sex sex{};
        bool isActor{};
        bool human{};
        bool alive{};
        bool giant{};
        std::optional<bool> humanoidSkeleton{};
    };

    std::optional<double> EstimateHeightMeters(const ActorState& actor, std::optional<double> actual);

    struct NativeScale
    {
        double overallPerReference{};
        ReferenceScale actual{};
        NaturalBaseline baseline;
        std::optional<double> personalLimit;
    };

    struct Observation
    {
        ActorState actor;
        Scene playerScene;
        NativeScale scale;
    };

    bool EligibleActor(const Observation& sample);
    constexpr bool IsHumanGrowthRace(bool actorTypeNpc, bool monster, bool child)
    {
        return actorTypeNpc && !monster && !child;
    }

    struct HumanoidSkeletonNodes
    {
        bool root{}, pelvis{}, spine{}, head{}, leftHand{}, rightHand{};
    };

    bool ClassifyHumanoidSkeleton(const HumanoidSkeletonNodes& bones, std::string_view model = {});

    inline constexpr double maxMotionTick = 0.10;
    inline constexpr double defaultScaleMinimum = 0.10;
    inline constexpr double defaultScaleMaximum = 100.00;

    bool ValidPhoneBound(double value);
    constexpr bool InvertedPhoneBounds(double minimum, double maximum)
    {
        return minimum > 0.0 && maximum > 0.0 && minimum > maximum;
    }

    struct ScaleDirections
    {
        bool grow{};
        bool shrink{};
        bool operator==(const ScaleDirections&) const = default;
    };

    struct ScaleOptions
    {
        double minimum = defaultScaleMinimum;
        double maximum = defaultScaleMaximum;
        double unitsPerSecond = 1.0;
        ScaleMode mode = ScaleMode::smooth;
        ResetMode reset = ResetMode::natural;
        bool onlyFemaleGrowth = true;
        bool operator==(const ScaleOptions&) const = default;
    };

    class ScaleControl
    {
    public:
        bool Configure(const ScaleOptions& options);
        bool Bind(const Observation& sample, bool open);
        void Forget();
        void CancelMotion();
        bool CycleStep(int direction, bool open);
        bool SetStep(double value);
        bool Nudge(const Observation& sample, int notches, bool writable, bool keepGoal = false);
        bool Resume(const Observation& sample, bool writable);
        bool Reset(const Observation& sample, bool writable);
        std::optional<ReferenceScale> Advance(const Observation& sample, double seconds, bool writable);
        bool Confirm(ReferenceScale actual);

        [[nodiscard]] FormID Target() const { return target_; }
        [[nodiscard]] double Step() const;
        [[nodiscard]] bool UsesNaturalReset() const { return options_.reset == ResetMode::natural; }
        [[nodiscard]] std::optional<double> Requested() const { return requested_; }
        [[nodiscard]] std::optional<ReferenceScale> PendingWrite() const { return pending_; }
        [[nodiscard]] bool IsMoving() const { return advancing_ || pending_.has_value(); }
        [[nodiscard]] bool CanWrite(const Observation& sample, bool writable) const;
        [[nodiscard]] bool AllowsPendingWrite(const Observation& sample, ReferenceScale command) const;
        [[nodiscard]] bool CanGrow(const ActorState& actor) const;
        [[nodiscard]] ScaleDirections Directions(const Observation& sample, bool keepGoal = false) const;
        [[nodiscard]] bool AllowsPendingGrowth(const ActorState& actor) const
        {
            return (pending_ && resetting_) || CanGrow(actor);
        }
        [[nodiscard]] std::optional<double> EffectiveMinimum(const Observation& sample) const;
        [[nodiscard]] std::optional<double> EffectiveMaximum(const Observation& sample) const;

    private:
        [[nodiscard]] std::optional<double> NudgeGoal(const Observation& sample, int notches, bool keepGoal) const;
        [[nodiscard]] bool MatchesNaturalReset(const NativeScale& scale) const;
        bool Queue(const Observation& sample, double goal, bool reset = false);

        ScaleOptions options_;
        FormID target_{};
        int stepIndex_ = 1;
        bool advancing_ = false;
        ReferenceScale confirmed_{};
        std::optional<ReferenceScale> pending_;
        bool resetting_{};
        int direction_{};
        std::optional<double> requested_;
        double trajectory_{};
        double factor_{};
    };

    class HoldRepeat
    {
    public:
        bool Configure(double delay, double interval);
        bool Press(int direction);
        void Release(int direction);
        void Cancel();
        int Advance(double seconds);
        [[nodiscard]] bool Held() const { return direction_ != 0; }

    private:
        int direction_{};
        double untilRepeat_{};
        double delay_ = 0.35;
        double interval_ = 0.10;
    };
}
