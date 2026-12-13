// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "BackendPolicy.h"
#include "BindingRecord.h"
#include "PlacedScale.h"
#include <RE/B/BSPointerHandle.h>

#include <filesystem>
#include <future>
#include <mutex>

namespace RE
{
    class Actor;
    class TESObjectREFR;
}

namespace ScalerPhone
{
    struct RuntimeAddresses;
    struct PlacedIndexLoad
    {
        std::optional<PlacedScaleIndex> index;
        const char* error{};
    };

    struct NativeWriteResult
    {
        bool attempted{};
        std::optional<ReferenceScale> readback;
    };

    class NativeScaleBackend
    {
    public:
        bool Initialize();
        void ReplaceOriginals(OriginalTable records);
        [[nodiscard]] OriginalTable SavedOriginals() const;
        Observation Inspect(RE::Actor& target, RE::Actor& player) const;
        std::optional<bool> HumanoidSkeleton(const RE::Actor& target) const;
        std::optional<ModelScale> ReadModel(RE::Actor& target) const;
        NativeWriteResult Apply(RE::Actor& target, RE::Actor& player,
                                const ScaleControl& control, const Observation& before,
                                ReferenceScale command, bool writable);

    private:
        using SetScale = void (*)(RE::TESObjectREFR*, float);
        SetScale setScale_ = nullptr;
        const RuntimeAddresses* addresses_ = nullptr;
        // Keep only the last classification. A rebuilt 3D root is classified again.
        mutable FormID skeletonActor_{}, skeletonRace_{};
        mutable std::uintptr_t skeletonRoot_{};
        mutable bool humanoidSkeleton_{};
        NaturalBaseline PlacedOriginal(const RE::Actor& target) const;
        mutable std::mutex originalsMutex_;
        OriginalTable originals_;
        mutable std::unordered_map<std::filesystem::path, std::optional<PlacedScaleIndex>> placedFiles_;
        mutable std::filesystem::path loadingFile_;
        mutable std::future<PlacedIndexLoad> loadIndex_;
    };
}
