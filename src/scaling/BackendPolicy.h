// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ScaleControl.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace ScalerPhone
{
    enum class ScaleBackend { native, gts, blocked };
    enum class GtsAvailability { absent, compatible, incompatible };
    enum class BackendStatus { unavailable, vanilla, gtsV1, forcedVanilla, fallbackVanilla, vanillaRejected, inputRejected, creatureVanilla };

    struct GtsRuntimeStatus
    {
        GtsAvailability availability{GtsAvailability::absent};
        bool dllLoaded{};
        bool espLoaded{};
    };

    struct BackendChoice
    {
        ScaleBackend backend;
        BackendStatus status;
    };

    constexpr BackendChoice ChooseBackend(GtsAvailability gts, bool forceNative, bool nativeVerified,
                                          std::optional<bool> humanoidSkeleton = {})
    {
        const bool creature = humanoidSkeleton == false;
        if (!forceNative && !creature && gts == GtsAvailability::compatible) {
            return {ScaleBackend::gts, BackendStatus::gtsV1};
        }
        if (!nativeVerified) {
            return {ScaleBackend::blocked, BackendStatus::vanillaRejected};
        }
        if (forceNative) {
            return {ScaleBackend::native, BackendStatus::forcedVanilla};
        }
        if (creature && gts == GtsAvailability::compatible) {
            return {ScaleBackend::native, BackendStatus::creatureVanilla};
        }
        return {ScaleBackend::native, gts == GtsAvailability::incompatible ? BackendStatus::fallbackVanilla : BackendStatus::vanilla};
    }

    struct ModelScale
    {
        std::uintptr_t identity;
        float localScale;
    };

    class NativeWriteGuard
    {
    public:
        void Record(FormID actor, ReferenceScale reference, std::optional<ModelScale> model, std::uint32_t instance = 0)
        {
            observed_.insert_or_assign(Key(actor, instance), Reading{reference, model});
        }

        // Return true only when detecting the first conflict for this actor.
        bool Observe(FormID actor, ReferenceScale reference, std::optional<ModelScale> model, std::uint32_t instance = 0)
        {
            const auto it = observed_.find(Key(actor, instance));
            if (it == observed_.end()) {
                return false;
            }
            auto& previous = it->second;
            if (reference != previous.reference) {
                return Block(actor, instance);
            }
            if (!model) {
                return false;
            }
            if (!previous.model || model->identity != previous.model->identity) {
                // A refreshed 3D object has a new local transform. Continue checking reference scale.
                previous.model = model;
                return false;
            }
            const auto tolerance = std::max(0.0001F, std::abs(previous.model->localScale) * 0.0001F);
            return std::abs(model->localScale - previous.model->localScale) > tolerance && Block(actor, instance);
        }

        bool Block(FormID actor, std::uint32_t instance = 0)
        {
            const auto key = Key(actor, instance);
            observed_.erase(key);
            return blocked_.insert(key).second;
        }

        [[nodiscard]] bool Blocked(FormID actor, std::uint32_t instance = 0) const { return blocked_.contains(Key(actor, instance)); }
        void ClearObservations() { observed_.clear(); }
        void ClearSession() { observed_.clear(); blocked_.clear(); }

    private:
        static constexpr std::uint64_t Key(FormID actor, std::uint32_t instance)
        {
            // Plugin references retain their conflict block through 3D reloads.
            // Dynamic FormIDs can be reused, so include the engine's actor handle.
            return (static_cast<std::uint64_t>(IsDynamicReference(actor) ? instance : 0) << 32) | actor;
        }

        struct Reading
        {
            ReferenceScale reference;
            std::optional<ModelScale> model;
        };
        std::unordered_map<std::uint64_t, Reading> observed_;
        std::unordered_set<std::uint64_t> blocked_;
    };
}
