// SPDX-License-Identifier: Apache-2.0
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>

#include "NativeScale.h"
#include "RuntimeProfile.h"

#include <array>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <thread>
#include <vector>

namespace ScalerPhone
{
    namespace
    {
        bool MainThread()
        {
            const auto* main = RE::Main::GetSingleton();
            return main && main->threadID == GetCurrentThreadId();
        }

        Scene SceneOf(const RE::Actor& actor)
        {
            const auto* cell = actor.GetParentCell();
            if (!cell || !actor.Is3DLoaded()) {
                return {};
            }
            if (cell->IsInteriorCell()) {
                return { cell->GetFormID(), true, true };
            }
            const auto* world = actor.GetWorldspace();
            return { world ? world->GetFormID() : 0, false, true };
        }

        bool HasRaceKeyword(const RE::TESRace& race, FormID id)
        {
            const auto* keyword = RE::TESForm::LookupByID<RE::BGSKeyword>(id);
            return keyword && race.HasKeyword(keyword);
        }

        bool GiantRace(const RE::TESRace* race)
        {
            // The vanilla giant race has ActorTypeCreature but lacks ActorTypeGiant.
            return race && (race->GetFormID() == 0x131F9 || HasRaceKeyword(*race, 0x10E984));
        }

        bool HumanRace(const RE::TESRace* race, bool giant)
        {
            if (!race) {
                return false;
            }
            const auto has = [race](FormID id) { return HasRaceKeyword(*race, id); };
            const bool monster = giant || has(0x13795) || has(0x13798)
                || has(0x35D59) || has(0x13797) || has(0x1397A);
            return IsHumanGrowthRace(has(0x13794), monster, race->IsChildRace());
        }

        PlacedIndexLoad LoadPlacedFile(const std::filesystem::path& path)
        {
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            if (!file) return {{}, "could not open file"};
            const auto size = file.tellg();
            if (size <= 0 || size > 384 * 1024 * 1024) {
                return {{}, "empty file or file exceeds 384 MiB"};
            }
            std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
            file.seekg(0);
            if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
                return {{}, "could not read complete file"};
            }
            auto index = IndexPlacedScales(bytes);
            return {std::move(index), index ? nullptr : "invalid plugin record structure"};
        }
    }

    void NativeScaleBackend::ReplaceOriginals(OriginalTable records)
    {
        const std::scoped_lock lock(originalsMutex_);
        originals_ = std::move(records);
    }

    OriginalTable NativeScaleBackend::SavedOriginals() const
    {
        const std::scoped_lock lock(originalsMutex_);
        return originals_;
    }

    NaturalBaseline NativeScaleBackend::PlacedOriginal(const RE::Actor& target) const
    {
        const auto* owner = target.GetFile(0);
        const auto* winner = target.GetFile();
        if (!owner || !winner || winner->masterCount > 0xFD) {
            return {};
        }
        auto master = winner->masterCount;
        if (winner != owner) {
            if (!winner->masterPtrs) {
                return {};
            }
            auto* end = winner->masterPtrs + winner->masterCount;
            const auto* found = std::find(winner->masterPtrs, end, owner);
            if (found == end) {
                return {};
            }
            master = static_cast<std::uint32_t>(found - winner->masterPtrs);
        }
        const auto local = target.GetFormID() & (owner->IsLight() ? 0xFFFu : 0xFFFFFFu);
        const auto diskID = (master << 24) | local;
        try {
            const std::filesystem::path name(winner->GetFilename());
            if (name.empty() || name != name.filename()) {
                return {};
            }
            const auto path = "Data" / name;
            if (loadIndex_.valid() && loadIndex_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                auto result = loadIndex_.get();
                if (result.index) {
                    spdlog::info("Placed actor index {}: {} record slots", loadingFile_.string(), result.index->size());
                } else {
                    spdlog::warn("Placed actor index failed for {}: {}", loadingFile_.string(), result.error);
                }
                placedFiles_.emplace(loadingFile_, std::move(result.index));
            }
            const auto file = placedFiles_.find(path);
            if (file == placedFiles_.end()) {
                if (!loadIndex_.valid()) {
                    // Pin our worker code for the SKSE process lifetime. A packaged-task future
                    // never joins at DLL teardown, and the worker owns its path and result.
                    HMODULE module{};
                    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                        reinterpret_cast<LPCWSTR>(&LoadPlacedFile), &module)) {
                        spdlog::warn("Could not start placed actor index for {}: plugin pin failed", path.string());
                        placedFiles_.emplace(path, std::nullopt);
                        return {};
                    }
                    loadingFile_ = path;
                    std::packaged_task<PlacedIndexLoad()> task([path] { return LoadPlacedFile(path); });
                    auto future = task.get_future();
                    std::thread(std::move(task)).detach();
                    loadIndex_ = std::move(future);
                }
                return IndexedBaseline(nullptr, diskID);
            }
            return IndexedBaseline(&file->second, diskID);
        } catch (const std::exception& error) {
            spdlog::warn("Original reference index unavailable: {}", error.what());
            return {};
        }
    }

    bool NativeScaleBackend::Initialize()
    {
        setScale_ = nullptr;
        addresses_ = nullptr;
        const auto* profile = FindRuntimeProfile(REL::Module::get().version());
        if (!profile || !profile->addresses || !MainThread()) {
            return false;
        }
        const auto& layout = *profile->addresses;
        const auto address = REL::ID(layout.setScaleID).address();
        if (address != REL::Module::get().base() + layout.setScaleRva
            || std::memcmp(reinterpret_cast<const void*>(address), layout.setScaleBytes.data(), layout.setScaleBytes.size()) != 0) {
            return false;
        }
        addresses_ = profile->addresses;
        setScale_ = reinterpret_cast<SetScale>(address);
        return true;
    }

    Observation NativeScaleBackend::Inspect(RE::Actor& target, RE::Actor& player) const
    {
        if (!MainThread()) {
            return {};
        }
        Observation sample{};
        sample.playerScene = SceneOf(player);
        const auto* base = target.GetActorBase();
        const auto* race = target.GetRace();
        const auto sex = base ? (base->IsFemale() ? Sex::female : Sex::male) : Sex::unknown;
        const auto alive = !target.IsDeleted() && !target.IsDisabled() && !target.IsDead(false);
        const bool giant = GiantRace(race);
        sample.actor = { target.GetFormID(), SceneOf(target), sex, true, HumanRace(race, giant), alive, giant,
                         alive ? HumanoidSkeleton(target) : std::nullopt };
        if (alive && target.Is3DLoaded() && base && race) {
            NaturalBaseline saved;
            {
                const std::scoped_lock lock(originalsMutex_);
                saved = SavedBaseline(originals_, sample.actor.id, base->GetFormID(), race->GetFormID());
            }
            sample.scale.baseline = SelectNaturalBaseline(sample.actor.id, saved, base->race == race,
                [&] { return PlacedOriginal(target); });
            const auto raw = target.GetReferenceRuntimeData().refScale;
            const auto factor = static_cast<double>(base->GetHeight());
            const auto measured = static_cast<double>(target.GetScale());
            const auto expected = factor * raw / 100.0;
            if (raw && std::isfinite(factor) && factor > 0 && std::isfinite(measured)
                && std::abs(measured - expected) <= std::max(0.0001, expected * 0.0001)) {
                sample.scale.overallPerReference = factor;
                sample.scale.actual = raw;
            }
        }
        return sample;
    }

    std::optional<bool> NativeScaleBackend::HumanoidSkeleton(const RE::Actor& target) const
    {
        if (!MainThread()) return {};
        auto* root = target.Is3DLoaded() ? target.Get3D(false) : nullptr;
        if (!root) {
            if (skeletonActor_ == target.GetFormID()) skeletonRoot_ = 0;
            return {};
        }
        const auto actorId = target.GetFormID();
        const auto* race = target.GetRace();
        const auto raceId = race ? race->GetFormID() : 0;
        const auto rootId = reinterpret_cast<std::uintptr_t>(root);
        if (skeletonActor_ == actorId && skeletonRace_ == raceId && skeletonRoot_ == rootId) {
            return humanoidSkeleton_;
        }

        const auto has = [root](const char* name) { return root->GetObjectByName(name) != nullptr; };
        const HumanoidSkeletonNodes bones{
            has("NPC Root [Root]"), has("NPC Pelvis [Pelv]"),
            has("NPC Spine [Spn0]") || has("NPC Spine1 [Spn1]") || has("NPC Spine2 [Spn2]"),
            has("NPC Head [Head]"), has("NPC L Hand [LHnd]"), has("NPC R Hand [RHnd]")
        };
        const auto* base = target.GetActorBase();
        const auto* model = race ? race->skeletonModels[base && base->IsFemale() ? 1 : 0].GetModel() : nullptr;
        humanoidSkeleton_ = ClassifyHumanoidSkeleton(bones, model ? model : "");
        skeletonActor_ = actorId;
        skeletonRace_ = raceId;
        skeletonRoot_ = rootId;
        return humanoidSkeleton_;
    }

    std::optional<ModelScale> NativeScaleBackend::ReadModel(RE::Actor& target) const
    {
        if (!MainThread() || !target.Is3DLoaded() || target.IsDead(false) || target.IsDeleted() || target.IsDisabled()) {
            return {};
        }
        const auto* root = target.Get3D(false);
        if (!root || !std::isfinite(root->local.scale) || root->local.scale <= 0) {
            return {};
        }
        return ModelScale{reinterpret_cast<std::uintptr_t>(root), root->local.scale};
    }

    NativeWriteResult NativeScaleBackend::Apply(RE::Actor& target, RE::Actor& player,
                                                const ScaleControl& control, const Observation& before,
                                                ReferenceScale command, bool writable)
    {
        if (!addresses_ || !setScale_ || !writable || command < 1 || command > 1000 || control.PendingWrite() != command
            || std::memcmp(reinterpret_cast<const void*>(setScale_), addresses_->setScaleBytes.data(),
                           addresses_->setScaleBytes.size()) != 0) {
            return {};
        }
        auto current = Inspect(target, player);
        // The caller refreshes the GTS cap immediately before entering this native write path.
        current.scale.personalLimit = before.scale.personalLimit;
        if (!control.CanWrite(current, writable) || current.actor.id != before.actor.id
            || current.actor.humanoidSkeleton != before.actor.humanoidSkeleton
            || current.scale.actual != before.scale.actual || current.scale.overallPerReference != before.scale.overallPerReference
            || !control.AllowsPendingWrite(current, command)) {
            return {};
        }
        const auto* baseBefore = target.GetActorBase();
        const auto* raceBefore = target.GetRace();
        setScale_(&target, static_cast<float>(command) / 100.0F);
        const auto after = Inspect(target, player);
        const auto original = current.scale.baseline.TrustedReference();
        if (after.scale.actual == command && original && after.scale.actual != current.scale.actual) {
            const auto* base = target.GetActorBase();
            const auto* race = target.GetRace();
            const auto id = target.GetFormID();
            if (base && race && base == baseBefore && race == raceBefore) {
                const std::scoped_lock lock(originalsMutex_);
                UpdateOriginal(originals_, {id, base->GetFormID(), race->GetFormID(), *original}, after.scale.actual);
            }
        }
        return {true, after.scale.actual ? std::optional<ReferenceScale>(after.scale.actual) : std::nullopt};
    }
}
