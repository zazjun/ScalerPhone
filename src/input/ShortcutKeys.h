// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <string>

namespace ScalerPhone
{
    constexpr unsigned WindowsScanCode(unsigned key)
    {
        return key & 0x80 ? 0xE000 | (key & 0x7F) : key;
    }

    // GetKeyNameText uses a scan code in bits 16–23 and the extended flag in bit 24.
    template<class KeyNameProvider>
    std::string ResolveShortcutName(unsigned key, KeyNameProvider&& lookup)
    {
        if (!key || key >= 255) return {};
        std::string name(lookup(((key & 0x7F) << 16) | ((key & 0x80) << 17)));
        return name.empty() ? "#" + std::to_string(key) : name;
    }

    struct ArrowDirection { int x{}, y{}; };

    constexpr ArrowDirection ShortcutArrow(unsigned key)
    {
        switch (key) {
        case 200: return {0, -1};
        case 203: return {-1, 0};
        case 205: return {1, 0};
        case 208: return {0, 1};
        default: return {};
        }
    }

    constexpr int ShortcutNumpadDigit(unsigned key)
    {
        switch (key) {
        case 71: return 7;
        case 72: return 8;
        case 73: return 9;
        case 75: return 4;
        case 76: return 5;
        case 77: return 6;
        case 79: return 1;
        case 80: return 2;
        case 81: return 3;
        case 82: return 0;
        default: return -1;
        }
    }

    inline constexpr std::array shortcutPickerOrder{
        30u, 48u, 46u, 32u, 18u, 33u, 34u, 35u, 23u, 36u, 37u, 38u, 50u,
        49u, 24u, 25u, 16u, 19u, 31u, 20u, 22u, 47u, 17u, 45u, 21u, 44u,
        11u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u,
        59u, 60u, 61u, 62u, 63u, 64u, 65u, 66u, 67u, 68u, 87u, 88u,
        200u, 203u, 208u, 205u,
        199u, 207u, 201u, 209u, 210u, 211u,
        12u, 13u, 26u, 27u, 39u, 40u, 43u, 51u, 52u, 53u, 57u
    };

    constexpr bool ShortcutKeyChoice(unsigned key)
    {
        if ((key >= 2 && key <= 13) || (key >= 16 && key <= 27)
            || (key >= 30 && key <= 40) || (key >= 43 && key <= 53)
            || (key >= 59 && key <= 68) || key == 87 || key == 88) {
            return true;
        }
        switch (key) {
        case 57: // Space
        case 199: case 200: case 201: case 203: case 205:
        case 207: case 208: case 209: case 210: case 211: // Navigation cluster
            return true;
        default:
            return false;
        }
    }
}
