// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "GtsMotion.h"
#include "BackendPolicy.h"

namespace RE { class Actor; }
namespace GTSPluginAPI { class GTSPluginAPIV1; }

namespace ScalerPhone
{
    struct GtsWriteResult
    {
        std::optional<float> command;
        std::optional<float> target;
        bool submitted{};
    };

    template <class Write, class Read>
    GtsWriteResult SubmitGtsTarget(float command, Write write, Read read)
    {
        if (!write(command)) return {command, {}, false};
        return {command, read(), true};
    }

    template <class Read, class Write>
    GtsWriteResult ApplyGtsReset(const GtsScaleSample& before, GtsMotion& motion, double seconds,
                                Read read, Write write)
    {
        const auto goal = motion.IsResetting() ? motion.Requested() : std::nullopt;
        if (!goal || !motion.CanWrite(before, static_cast<float>(*goal), true)) {
            motion.Cancel();
            return {};
        }
        const auto sameCoordinate = [&](const std::optional<GtsScaleSample>& sample) {
            return sample && sample->CurrentNatural() == before.CurrentNatural();
        };
        auto current = read();
        if (!sameCoordinate(current) || !motion.CanWrite(*current, static_cast<float>(*goal), true)) {
            motion.Cancel();
            return {};
        }
        if (current->target != before.target) {
            // One fresh snapshot is permitted for target drift. Plan once, using the latest target.
            current = read();
            if (!sameCoordinate(current)) {
                motion.Cancel();
                return {};
            }
        }
        if (const auto command = motion.Advance(*current, seconds, true)) {
            return write(*command);
        }
        return {};
    }

    class GtsScaleBackend
    {
    public:
        GtsRuntimeStatus Connect();
        std::optional<float> PersonalLimit(RE::Actor& actor) const;
        std::optional<float> VisualScale(RE::Actor& actor) const;
        std::optional<GtsScaleSample> Read(RE::Actor& actor, NaturalBaseline baseline) const;
        GtsWriteResult Apply(RE::Actor& actor, const GtsScaleSample& before,
                             const GtsMotion& motion, float command, bool canGrow, bool holdVisual = false) const;
        GtsWriteResult ApplyReset(RE::Actor& actor, const GtsScaleSample& before, GtsMotion& motion, double seconds) const;

    private:
        GtsWriteResult WriteTarget(RE::Actor& actor, float command) const;
        GTSPluginAPI::GTSPluginAPIV1* api_{};
        GtsCapSemantics cap_{GtsCapSemantics::legacyConservative};
    };
}
