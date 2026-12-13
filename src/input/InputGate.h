// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

namespace ScalerPhone
{
    constexpr bool IsWheel(std::uint32_t key) noexcept
    {
        return key == 8 || key == 9;
    }

    constexpr bool ConsumeWheel(bool mouse, std::uint32_t key, bool visiblePreview,
                                bool gameplay, bool configOpen, bool foreground) noexcept
    {
        return mouse && IsWheel(key) && visiblePreview && gameplay && !configOpen && foreground;
    }
}
