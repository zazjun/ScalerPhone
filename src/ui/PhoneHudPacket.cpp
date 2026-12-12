// SPDX-License-Identifier: Apache-2.0
#include "PhoneHud.h"

#include <format>

#ifndef SCALERPHONE_CANDIDATE
#define SCALERPHONE_CANDIDATE ""
#endif

namespace ScalerPhone
{
    namespace
    {
        std::string Number(std::optional<double> value)
        {
            return value && std::isfinite(*value) && *value > 0.0 ? std::format("{}", *value) : "null";
        }

        const char* SexName(Sex sex)
        {
            return sex == Sex::female ? "female" : sex == Sex::male ? "male" : "unknown";
        }
    }

    std::string BuildHudPacket(const HudSnapshot& sample, std::uint64_t sequence, std::array<unsigned, 4> version)
    {
        const auto& language = sample.english.Get();
        return std::format(
            R"({{"seq":{},"name":{},"actual":{},"estimatedHeightMeters":{},"lengthUnit":{},"requested":{},"backendTarget":{},"personalLimit":{},"effectiveLimit":{},"step":{},"gts":{},"gtsReference":{},"backendFallback":{},"writesBlocked":{},"canGrow":{},"canShrink":{},"sex":"{}","immediate":{},"deferredScale":{},"awaitingSettle":{},"gameMinutes":{},"gameClock":{},"appVersion":"{}.{}.{}","appBuild":{},"appCandidate":"{}","language":{},"strings":{},"paused":{},"hudScale":{},"hudCorner":{},"marginX":{},"marginY":{},"feedback":{},"feedbackAgeMs":{},"playerComparison":{},"playerComparisonScale":{},"targetIsPlayer":{},"playerSex":"{}"}})",
            sequence, JsonString(sample.name), Number(sample.actual), Number(sample.estimatedHeightMeters.meters),
            static_cast<int>(sample.estimatedHeightMeters.unit), Number(sample.requested),
            Number(sample.backendTarget), Number(sample.personalLimit), Number(sample.effectiveLimit), Number(sample.step),
            sample.gts, sample.gtsReference, sample.backendFallback, sample.writesBlocked,
            sample.canGrow.grow, sample.canGrow.shrink, SexName(sample.sex),
            sample.immediate, sample.deferredScale, sample.awaitingSettle, sample.gameMinutes.value_or(-1),
            JsonString(FormatGameClock(sample.gameMinutes, sample.timeFormat, language)),
            version[0], version[1], version[2], version[3], SCALERPHONE_CANDIDATE, JsonString(language.Id()), language.HudStringsJson(), sample.paused,
            sample.hudScale, sample.hudCorner, sample.marginX, sample.marginY,
            sample.feedback, sample.feedbackAgeMs, sample.playerComparison, Number(sample.playerComparisonScale),
            sample.targetIsPlayer, SexName(sample.playerSex));
    }
}
