// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <span>

namespace ScalerPhone
{
    // Use the existing CommonLib entry view. In particular, lower_bound on an
    // ID is not evidence that the ID actually exists, and duplicates are unsafe.
    template<class Entries>
    std::uintptr_t CheckedAddress(const Entries& entries, std::uint64_t id, std::uintptr_t rva,
        std::uintptr_t base, std::size_t imageSize, std::size_t length)
    {
        if (!base || !rva || !length || rva >= imageSize || length > imageSize - rva ||
            rva > (std::numeric_limits<std::uintptr_t>::max)() - base ||
            length - 1 > (std::numeric_limits<std::uintptr_t>::max)() - (base + rva)) return 0;
        bool found = false;
        for (const auto& entry : entries) {
            if (entry.id != id) continue;
            if (found || entry.offset != rva) return 0;
            found = true;
        }
        return found ? base + rva : 0;
    }

    inline bool AddressLibraryStructureOkay(std::span<const unsigned char> bytes,
        std::uint32_t format, const std::array<std::uint32_t, 4>& runtimeVersion)
    {
        if (bytes.size() < 32) return false;
        const auto word = [bytes](std::size_t n) {
            return std::uint32_t(bytes[n]) | std::uint32_t(bytes[n + 1]) << 8 |
                std::uint32_t(bytes[n + 2]) << 16 | std::uint32_t(bytes[n + 3]) << 24;
        };
        if (word(0) != format) return false;
        for (std::size_t i = 0; i != runtimeVersion.size(); ++i)
            if (word(4 + i * 4) != runtimeVersion[i]) return false;
        const auto nameLength = word(20);
        if (nameLength > 512 || 32u + nameLength >= bytes.size() || word(24u + nameLength) != 8) return false;
        const auto count = word(28u + nameLength);
        std::size_t cursor = 32u + nameLength;
        if (!count || count > 2'000'000 || count > bytes.size() - cursor) return false;
        // Read tags and lengths only: no second relocation table and no decoding of addresses.
        // Widths are those of the packed SE/AE records checked by tools/verification/audit_runtime.py.
        constexpr std::array<std::size_t, 8> widths{8, 0, 1, 1, 2, 2, 2, 4};
        for (std::uint32_t i = 0; i < count; ++i) {
            if (cursor >= bytes.size()) return false;
            const auto tag = bytes[cursor++];
            const auto idKind = tag & 0xFu;
            if (idKind >= widths.size()) return false;
            const auto length = widths[idKind] + widths[(tag >> 4u) & 7u];
            if (length > bytes.size() - cursor) return false;
            cursor += length;
        }
        return cursor == bytes.size();
    }

    template<std::size_t N>
    bool AddressSignatureMatches(std::span<const unsigned char> actual, const std::array<unsigned char, N>& expected)
    {
        return std::ranges::equal(actual, expected);
    }
}
