// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "HandsetGrant.h"
#include "ScaleControl.h"
#include <atomic>
#include <unordered_map>

namespace ScalerPhone
{
    struct BindingRecord
    {
        FormID reference{};
        FormID base{};

        explicit operator bool() const { return reference != 0 && base != 0; }
    };

    inline FormID BoundTarget(const ScaleControl& control, BindingRecord remembered)
    {
        return control.Target() ? control.Target() : remembered.reference;
    }

    // An absent lookup alone does not prove that Skyrim has deleted the reference.
    inline bool InvalidBinding(BindingRecord remembered, std::optional<FormID> actorBase, bool invalidReference)
    {
        return invalidReference || (remembered && actorBase && *actorBase != remembered.base);
    }

    template <class Handle>
    std::optional<FormID> ClearBinding(ScaleControl& control, Handle& handle, std::atomic<BindingRecord>& remembered)
    {
        const auto saved = remembered.exchange({});
        const auto active = control.Target();
        if (!active && !handle && !saved) {
            return {};
        }
        auto id = active ? active : saved.reference;
        if (!id) {
            if (const auto ref = handle.get()) {
                id = ref->GetFormID();
            }
        }
        handle.reset();
        control.Forget();
        return id;
    }

    template <class Handle>
    std::optional<FormID> ClearInvalidBinding(ScaleControl& control, Handle& handle,
        std::atomic<BindingRecord>& remembered, BindingRecord saved, FormID invalidReference)
    {
        if (!invalidReference || BoundTarget(control, saved) != invalidReference
            || !remembered.compare_exchange_strong(saved, {})) return {};
        handle.reset();
        control.Forget();
        return invalidReference;
    }

    static_assert(sizeof(BindingRecord) == 8);
    inline constexpr std::uint32_t bindingOwner = 0x5350484E;  // SPHN
    inline constexpr std::uint32_t bindingTag = 0x54415247;    // TARG
    inline constexpr std::uint32_t bindingVersion = 1;
    inline constexpr std::uint32_t originalTag = 0x4F524947;  // ORIG
    inline constexpr std::uint32_t grantTag = 0x47524E54;  // GRNT
    inline constexpr std::uint32_t acquisitionGrantVersion = 2;
    inline constexpr std::uint32_t grantVersion = 3;
    inline constexpr std::size_t maxOriginals = 4096;

    struct OriginalRecord
    {
        FormID reference{}, base{}, race{};
        ReferenceScale raw{};
        std::uint16_t reserved{};
    };
    static_assert(sizeof(OriginalRecord) == 16);
    using OriginalTable = std::unordered_map<FormID, OriginalRecord>;

    inline NaturalBaseline SavedBaseline(const OriginalTable& records, FormID reference, FormID base, FormID race)
    {
        const auto entry = records.find(reference);
        if (entry != records.end() && entry->second.base == base && entry->second.race == race) {
            return {NaturalSource::savedAuthored, entry->second.raw};
        }
        return {};
    }

    inline void UpdateOriginal(OriginalTable& records, OriginalRecord original, ReferenceScale confirmed)
    {
        // Dynamic actors have no plugin record from which to recover a trusted original.
        if (confirmed == original.raw && !IsDynamicReference(original.reference)) {
            records.erase(original.reference);
        } else if (records.contains(original.reference) || records.size() < maxOriginals) {
            records.insert_or_assign(original.reference, original);
        }
    }

    struct AcquisitionGrantRecord
    {
        std::uint8_t itemGranted{};
        std::uint8_t powerState{};
    };
    static_assert(sizeof(AcquisitionGrantRecord) == 2);

    struct BindingLoad
    {
        BindingRecord target;
        const char* status;
        OriginalTable originals{};
        GrantState grant;
    };

    template <class Serialization>
    bool SaveGrant(Serialization& stream, GrantState grant)
    {
        return stream.WriteRecord(grantTag, grantVersion, static_cast<std::uint8_t>(grant.powerState));
    }

    template <class Serialization>
    bool SaveBinding(Serialization& stream, BindingRecord target)
    {
        return !target || stream.WriteRecord(bindingTag, bindingVersion, target);
    }

    template <class Serialization>
    bool SaveOriginals(Serialization& stream, const OriginalTable& originals)
    {
        for (const auto& [id, entry] : originals) {
            if (!stream.WriteRecord(originalTag, bindingVersion, entry)) {
                return false;
            }
        }
        return true;
    }

    template <class Serialization>
    BindingLoad LoadBinding(Serialization& stream)
    {
        std::uint32_t type{}, recordVersion{}, size{};
        bool seen = false;
        BindingRecord target;
        OriginalTable originals;
        bool badOriginals = false;
        std::optional<GrantState> grant;
        const char* badTarget = nullptr;
        while (stream.GetNextRecordInfo(type, recordVersion, size)) {
            if (type == grantTag) {
                if (!grant && recordVersion == grantVersion) {
                    std::uint8_t state{};
                    if (size == sizeof(state) && stream.ReadRecordData(state) == sizeof(state)
                        && state <= static_cast<std::uint8_t>(PowerState::complete)) {
                        grant = GrantState{static_cast<PowerState>(state)};
                    }
                } else if (!grant && recordVersion == acquisitionGrantVersion) {
                    AcquisitionGrantRecord record;
                    constexpr std::uint8_t complete = 2; // v2's wire value for a confirmed spell grant.
                    if (size == sizeof(record) && stream.ReadRecordData(record) == sizeof(record)
                        && record.itemGranted <= 1 && record.powerState <= complete) {
                        grant = GrantState{record.powerState == complete ? PowerState::complete : PowerState::awaitingEquip};
                    }
                }
                // v1 was only a starter delivery marker. SKSE skips its payload.
                continue;
            }
            if (type == originalTag) {
                OriginalRecord stored, entry;
                if (recordVersion != bindingVersion || size != sizeof(stored) || originals.size() >= maxOriginals
                    || stream.ReadRecordData(stored) != sizeof(stored) || stored.reserved || stored.raw < 1 || stored.raw > 1000) {
                    badOriginals = true;
                    continue;
                }
                if (!stored.reference || !stored.base || !stored.race
                    || !stream.ResolveFormID(stored.reference, entry.reference) || !entry.reference
                    || !stream.ResolveFormID(stored.base, entry.base) || !entry.base
                    || !stream.ResolveFormID(stored.race, entry.race) || !entry.race) {
                    badOriginals = true;
                    continue;
                }
                entry.raw = stored.raw;
                if (!originals.emplace(entry.reference, entry).second) badOriginals = true;
                continue;
            }
            if (type != bindingTag || badTarget) {
                continue;
            }
            if (seen) {
                badTarget = "duplicate target record";
                continue;
            }
            BindingRecord stored;
            if (recordVersion != bindingVersion || size != sizeof(stored)) {
                badTarget = "unsupported version or record size";
            } else if (stream.ReadRecordData(stored) != sizeof(stored) || !stored) {
                badTarget = "incomplete binding identity";
            } else if (!stream.ResolveFormID(stored.reference, target.reference)
                || !stream.ResolveFormID(stored.base, target.base) || !target) {
                badTarget = "could not remap reference or actor base";
            }
            seen = true;
        }
        const auto grantState = grant.value_or(GrantState{});
        if (badTarget) {
            return {{}, badTarget, std::move(originals), grantState};
        }
        if (badOriginals) {
            return {target, "skipped invalid or excess original-scale entries", std::move(originals), grantState};
        }
        return {target, target ? "remapped" : "no target record", std::move(originals), grantState};
    }
}
