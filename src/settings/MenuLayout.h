// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <cmath>

namespace ScalerPhone::MenuLayout
{
    struct Row
    {
        bool labelBeside{};
        float labelGap{};
        float controlWidth{};
    };

    [[nodiscard]] inline Row PlanRow(float available, float font, float widestLabel)
    {
        if (!std::isfinite(available) || !std::isfinite(font) || !std::isfinite(widestLabel)
            || available <= 0.0F || font <= 0.0F || widestLabel < 0.0F) {
            return {};
        }
        const float gap = font * 0.45F;
        const float leftWidth = std::min(available * 0.70F, available - gap - widestLabel);
        if (leftWidth >= std::max(available * 0.62F, font * 9.5F)) {
            return {true, gap, leftWidth};
        }
        return {false, 0.0F, available};
    }

    enum class CheckboxLabel { native, wrapped, stacked };

    [[nodiscard]] inline CheckboxLabel PlanCheckboxLabel(float available, float font, float frame,
                                                          float label, bool canWrapAndClick)
    {
        if (!canWrapAndClick || !std::isfinite(available) || !std::isfinite(font) || !std::isfinite(frame)
            || !std::isfinite(label) || available <= 0.0F || font <= 0.0F || frame <= 0.0F || label < 0.0F) {
            return CheckboxLabel::native;
        }
        const float remaining = available - frame - font * 0.45F;
        if (label <= remaining) return CheckboxLabel::native;
        return remaining >= font * 3.0F ? CheckboxLabel::wrapped : CheckboxLabel::stacked;
    }

    struct AdjacentPair
    {
        bool beside{};
        float gap{};
    };

    [[nodiscard]] inline AdjacentPair PlanAdjacentPair(float available, float font, float firstWidth,
                                                       float secondWidth, float chrome)
    {
        if (!std::isfinite(available) || !std::isfinite(font) || !std::isfinite(firstWidth)
            || !std::isfinite(secondWidth) || !std::isfinite(chrome) || available <= 0.0F || font <= 0.0F
            || firstWidth < 0.0F || secondWidth < 0.0F || chrome < 0.0F) {
            return {};
        }
        const float gap = font * 0.65F;
        if (firstWidth + gap + secondWidth + chrome > available) return {};
        return {true, gap};
    }
}
