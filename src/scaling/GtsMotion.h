// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ScaleControl.h"

namespace ScalerPhone
{
    enum class GtsCapSemantics { legacyConservative, overall };
    GtsCapSemantics GtsCapForBinary(bool is3550, std::string_view sha256);

    struct GtsScaleSample
    {
        float visual{};
        float target{};
        float personalLimit{};
        float naturalWithoutReference{};
        float currentReference{};
        NaturalBaseline baseline;
        GtsCapSemantics cap{GtsCapSemantics::legacyConservative};

        [[nodiscard]] float CurrentNatural() const { return naturalWithoutReference * currentReference; }
        [[nodiscard]] std::optional<float> NaturalResetScale() const
        {
            const auto original = baseline.TrustedReference();
            return original ? std::optional(naturalWithoutReference * (*original / 100.0F)) : std::nullopt;
        }
    };

    std::optional<float> GtsEffectiveLimit(const GtsScaleSample& sample, std::optional<double> configuredLimit);
    bool GtsWriteAllowed(const GtsScaleSample& sample, float command, double minimum,
                         std::optional<double> configuredLimit, bool canGrow);

    class GtsMotion
    {
    public:
        bool Configure(const ScaleOptions& options, std::optional<double> maximum);
        bool Nudge(const GtsScaleSample& sample, int count, double step, bool canGrow, bool keepGoal = false);
        bool NudgeFromVisible(GtsScaleSample sample, int count, double step, bool canGrow);
        bool Reset(const GtsScaleSample& sample);
        bool Resume(const GtsScaleSample& sample, bool canGrow);
        void ObserveTarget(const std::optional<GtsScaleSample>& sample);
        std::optional<float> StopOwnedTransition(const GtsScaleSample& sample);
        std::optional<float> Advance(const GtsScaleSample& sample, double seconds, bool canGrow);
        bool Confirm(float acknowledgedTarget);
        void Cancel();

        [[nodiscard]] bool IsMoving() const { return moving_ || pending_.has_value(); }
        [[nodiscard]] bool CanWrite(const GtsScaleSample& sample, float command, bool canGrow, bool holdVisual = false) const;
        [[nodiscard]] ScaleDirections Directions(const GtsScaleSample& sample, double step, bool canGrow,
                                                  bool keepGoal = false) const;
        [[nodiscard]] std::optional<float> Minimum(const GtsScaleSample& sample) const;
        [[nodiscard]] std::optional<float> Limit(const GtsScaleSample& sample) const;
        [[nodiscard]] bool IsResetting() const { return resetting_ && requested_.has_value(); }
        [[nodiscard]] bool ResetStalled() const { return resetStalled_; }
        [[nodiscard]] std::optional<double> Requested() const { return requested_; }

    private:
        [[nodiscard]] std::optional<float> NudgeGoal(const GtsScaleSample& sample, int count, double step,
                                                     bool canGrow, bool keepGoal) const;
        bool Queue(const GtsScaleSample& sample, float goal, bool canGrow, bool reset = false);
        [[nodiscard]] bool Matches(const GtsScaleSample& sample) const;

        ScaleOptions options_;
        std::optional<double> maximum_;
        bool resetting_{};
        int direction_{};
        std::optional<double> requested_;
        std::optional<float> pending_;
        float confirmedTarget_{};
        float natural_{};
        double trajectory_{};
        bool moving_{};
        std::optional<float> lastWrite_;
        float lastWriteNatural_{};
        double resetBestDistance_{};
        unsigned resetStalledTicks_{};
        bool resetStalled_{};
    };

    inline ScaleDirections NudgeDirections(const ScaleControl& control, const GtsMotion& motion,
        const Observation& native, const std::optional<GtsScaleSample>& gts, bool keepGoal)
    {
        return gts ? motion.Directions(*gts, control.Step(), control.CanGrow(native.actor), keepGoal)
                   : control.Directions(native, keepGoal);
    }
}
