#pragma once

namespace ScalerPhone
{
    constexpr unsigned WindowsScanCode(unsigned key)
    {
        return key & 0x80 ? 0xE000 | (key & 0x7F) : key;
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
