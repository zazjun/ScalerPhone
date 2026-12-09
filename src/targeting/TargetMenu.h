// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ScaleControl.h"
#include "BackendPolicy.h"

#include <string>

namespace ScalerPhone
{
    enum class TargetAction { bindPlayer, bindConsole, unbind };
    enum class TargetActionResult { ready, waiting, applied, unavailable, changed, failed };

    struct TargetSelection
    {
        std::uint64_t epoch{};
        FormID bound{}, player{}, console{};
        bool available{};
    };

    struct TargetRequest
    {
        TargetAction action{};
        std::uint64_t epoch{};
        FormID expectedBound{}, expectedTarget{};
    };

    constexpr FormID TargetFor(TargetAction action, const TargetSelection& selection)
    {
        switch (action) {
        case TargetAction::bindPlayer: return selection.player;
        case TargetAction::bindConsole: return selection.console;
        case TargetAction::unbind: return selection.bound;
        }
        return 0;
    }

    constexpr TargetActionResult CheckTargetRequest(const TargetRequest& request, const TargetSelection& live)
    {
        if (request.epoch != live.epoch) {
            return TargetActionResult::changed;
        }
        if (!live.available) {
            return TargetActionResult::unavailable;
        }
        if (!request.expectedTarget || request.expectedBound != live.bound
            || request.expectedTarget != TargetFor(request.action, live)) {
            return TargetActionResult::changed;
        }
        return TargetActionResult::ready;
    }

    struct TargetDiagnostics
    {
        TargetSelection selection;
        std::string targetName;
        std::string consoleName;
        FormID targetScene{};
        BackendStatus backend{};
        GtsRuntimeStatus gtsStatus{};
        std::optional<bool> humanoidSkeleton;
        NaturalSource naturalSource{};
        Sex sex{};
        std::string language = "en";
        bool staged{}, loaded{}, sameScene{}, alive{}, readbackBlocked{}, nativeBlocked{}, gtsReference{}, needsModel{};
        std::optional<double> actual, natural, personalMaximum, minimum, effectiveMaximum;
    };
}
