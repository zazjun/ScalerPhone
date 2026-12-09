// SPDX-License-Identifier: Apache-2.0
#include "PlacedScale.h"

#include <cmath>
#include <cstring>
#include <string_view>
#include <vector>
#include <zlib.h>

namespace ScalerPhone
{
    namespace
    {
        template<class T>
        T Read(std::span<const std::uint8_t> data, std::size_t at)
        {
            T value{};
            std::memcpy(&value, data.data() + at, sizeof(value));
            return value;
        }

        bool Tag(std::span<const std::uint8_t> data, std::size_t at, std::string_view type)
        {
            return std::memcmp(data.data() + at, type.data(), type.size()) == 0;
        }

        std::optional<ReferenceScale> Reference(std::span<const std::uint8_t> data)
        {
            std::optional<float> value;
            std::optional<std::uint32_t> extended;
            for (std::size_t at = 0; at < data.size();) {
                if (data.size() - at < 6) return {};
                const auto length = extended.value_or(Read<std::uint16_t>(data, at + 4));
                if (length > data.size() - at - 6) return {};
                if (Tag(data, at, "XXXX")) {
                    if (extended || length != 4) return {};
                    extended = Read<std::uint32_t>(data, at + 6);
                } else {
                    if (Tag(data, at, "XSCL")) {
                        if (value || length != sizeof(float)) return {};
                        value = Read<float>(data, at + 6);
                    }
                    extended.reset();
                }
                at += 6 + length;
            }
            if (extended) return {};
            const auto raw = std::round(static_cast<double>(value.value_or(1.0F)) * 100.0);
            return std::isfinite(raw) && raw >= 1 && raw <= 1000
                ? std::optional(static_cast<ReferenceScale>(raw)) : std::nullopt;
        }

        std::optional<ReferenceScale> CompressedReference(std::span<const std::uint8_t> data)
        {
            constexpr uLong maxPayload = 4 * 1024 * 1024;
            if (data.size() <= sizeof(std::uint32_t) || data.size() - 4 > maxPayload) return {};
            const auto expected = Read<std::uint32_t>(data, 0);
            if (!expected || expected > maxPayload) return {};
            std::vector<std::uint8_t> expanded(expected);
            uLongf decoded = expected;
            uLong consumed = static_cast<uLong>(data.size() - 4);
            if (uncompress2(expanded.data(), &decoded, data.data() + 4, &consumed) != Z_OK
                || decoded != expected || consumed != data.size() - 4) return {};
            return Reference(expanded);
        }

        bool Scan(std::span<const std::uint8_t> data, PlacedScaleIndex& entries, unsigned depth)
        {
            if (depth > 24) return false;
            for (std::size_t at = 0; at < data.size();) {
                if (data.size() - at < 24) return false;
                const auto size = Read<std::uint32_t>(data, at + 4);
                const auto remaining = data.size() - at;
                if (Tag(data, at, "GRUP")) {
                    if (size < 24 || size > remaining) return false;
                    if ((depth || Tag(data, at + 8, "CELL") || Tag(data, at + 8, "WRLD") || Tag(data, at + 8, "ACHR"))
                        && !Scan(data.subspan(at + 24, size - 24), entries, depth + 1)) return false;
                    at += size;
                    continue;
                }
                if (size > remaining - 24) return false;
                if (Tag(data, at, "ACHR")) {
                    constexpr std::uint32_t deleted = 0x20, compressed = 0x40000;
                    const auto id = Read<FormID>(data, at + 12);
                    const auto flags = Read<std::uint32_t>(data, at + 8);
                    const auto payload = data.subspan(at + 24, size);
                    std::optional<ReferenceScale> scale;
                    if (!(flags & deleted)) {
                        scale = flags & compressed ? CompressedReference(payload) : Reference(payload);
                    }
                    if (id && !entries.emplace(id, scale.value_or(0)).second) {
                        entries[id] = 0;  // Multiple definitions in one file are ambiguous.
                    }
                }
                at += 24 + size;
            }
            return true;
        }
    }

    std::optional<PlacedScaleIndex> IndexPlacedScales(std::span<const std::uint8_t> data)
    {
        PlacedScaleIndex entries;
        if (data.size() < 24 || !Tag(data, 0, "TES4") || !Scan(data, entries, 0)) {
            return {};
        }
        return entries;
    }

    NaturalBaseline IndexedBaseline(const std::optional<PlacedScaleIndex>* file, FormID diskID)
    {
        if (!file) return {NaturalSource::indexPending, {}};
        if (!*file) return {};
        const auto entry = (*file)->find(diskID);
        return entry != (*file)->end() && entry->second
            ? NaturalBaseline{NaturalSource::authored, entry->second} : NaturalBaseline{};
    }
}
