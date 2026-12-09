// SPDX-License-Identifier: Apache-2.0
#pragma once

namespace ScalerPhone
{
    // ImGui's default focus restores keyboard selection; explicit centering also
    // covers mouse-opened popups and only runs on their appearing frame.
    struct MenuComboFocus
    {
        void (*setDefaultFocus)(){};
        bool (*isAppearing)(){};
        void (*scrollHereY)(float){};

        void OnOption(bool current) const
        {
            if (!current || (isAppearing && !isAppearing())) return;
            if (setDefaultFocus) setDefaultFocus();
            if (isAppearing && scrollHereY) scrollHereY(0.5F);
        }
    };
}
