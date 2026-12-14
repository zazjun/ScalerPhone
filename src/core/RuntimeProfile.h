// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <REL/Relocation.h>
#include <array>

namespace ScalerPhone
{
    inline constexpr REL::Version version{1, 0, 2, 0};

    struct RuntimeAddresses
    {
        std::uintptr_t setScaleID, setScaleRva, pollID, pollRva, dispatchRva, mouseID, mouseRva, readID, readRva;
        std::uintptr_t hudTableID, hudTableRva, hudMessageRva;
        std::size_t dispatchOffset, mouseOffset, readOffset, hudSlot;
        std::array<std::uint8_t, 21> setScaleBytes;
        std::array<std::uint8_t, 5> dispatchBytes, mouseBytes;
        std::array<std::uint8_t, 6> readBytes;
        std::array<std::uint8_t, 13> hudBytes;
        std::uintptr_t drawCallerID, drawCallerRva, drawTargetRva;
        std::size_t drawOffset;
        std::array<std::uint8_t, 5> drawBytes;
        std::uintptr_t renderManagerID, renderManagerRva;
    };

    inline constexpr RuntimeAddresses se1597{
        19239, 0x28CCB0, 67315, 0xC150B0, 0xC15E00, 67491, 0xC1A8C0, 67375, 0xC16650,
        268816, 0x16B2868, 0x87D580, 0x7B, 0x5F, 0x5B, 4,
        {0x40, 0x53, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x8B, 0xD9, 0x0F, 0x29,
         0x74, 0x24, 0x40, 0x48, 0x8B, 0x49, 0x40, 0x0F, 0x28, 0xF1},
        {0xE8, 0xD0, 0x0C, 0, 0}, {0xE8, 0x2C, 0xBD, 0xFF, 0xFF},
        {0x48, 0x8B, 0xCB, 0xFF, 0x50, 0x48},
        {0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57},
        35559, 0x5B1710, 0x5B1860, 0x11D, {0xE8, 0x2E, 0x00, 0x00, 0x00},
        524907, 0x3028490
    };

    inline constexpr RuntimeAddresses ae161170{
        19665, 0x2E0A10, 68617, 0xCD8F40, 0xCD9E00, 68802, 0xCDE920, 68677, 0xCDA670,
        215362, 0x18F7EA8, 0x91CE90, 0x7B, 0x74, 0x5B, 4,
        {0x40, 0x53, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x8B, 0xD9, 0x0F, 0x29,
         0x74, 0x24, 0x40, 0x48, 0x8B, 0x49, 0x40, 0x0F, 0x28, 0xF1},
        {0xE8, 0x40, 0x0E, 0x00, 0x00}, {0xE8, 0xD7, 0xBC, 0xFF, 0xFF},
        {0x48, 0x8B, 0xCB, 0xFF, 0x50, 0x48},
        {0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57},
        36558, 0x644360, 0x6444B0, 0x11D, {0xE8, 0x2E, 0x00, 0x00, 0x00},
        411393, 0x32887C0
    };

    struct RuntimeProfile
    {
        REL::Version game;
        const char* addressLibrary;
        const RuntimeAddresses* addresses;
        bool probeOnly = false;
    };

    // Gameplay profiles require verified ABI and call-site signatures.
    inline constexpr std::array supportedRuntimes{
        RuntimeProfile{{1, 5, 97, 0}, "Data/SKSE/Plugins/version-1-5-97-0.bin", &se1597, false},
#if defined(SCALERPHONE_AE_PROBE)
        RuntimeProfile{{1, 6, 1170, 0}, "Data/SKSE/Plugins/versionlib-1-6-1170-0.bin", nullptr, true},
#else
        RuntimeProfile{{1, 6, 1170, 0}, "Data/SKSE/Plugins/versionlib-1-6-1170-0.bin", &ae161170, false},
#endif
    };

    inline constexpr const RuntimeProfile* FindRuntimeProfile(REL::Version game)
    {
        for (const auto& profile : supportedRuntimes) {
            if (profile.game == game) return &profile;
        }
        return nullptr;
    }

    // Match complete version tuples, including the distribution/build nibble.
    // 2.2.7's loader conflicts with the pinned CommonLib runtime selection.
    inline constexpr bool AcceptsSKSE(REL::Version game, REL::Version skse)
    {
        if (game == REL::Version{1, 5, 97, 0}) {
            return skse == REL::Version{2, 0, 20, 0} ||
                   skse == REL::Version{2, 0, 19, 0} ||
                   skse == REL::Version{2, 0, 18, 0};
        }
        if (game == REL::Version{1, 6, 1170, 0}) {
            return skse == REL::Version{2, 2, 6, 0} || skse == REL::Version{2, 2, 8, 0};
        }
        return false;
    }

    inline constexpr auto advertisedVersions = [] {
        std::array<REL::Version, supportedRuntimes.size()> versions{};
        for (std::size_t i = 0; i < versions.size(); ++i) versions[i] = supportedRuntimes[i].game;
        return versions;
    }();
}
