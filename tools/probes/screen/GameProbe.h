#pragma once

#include "PhoneHud.h"

namespace RE { class PlayerCharacter; }

namespace ScalerPhone::Screen
{
    void CaptureView(RE::PlayerCharacter* player, const HudSnapshot& snapshot, PhoneHud::Clock::time_point now);
    void CaptureRenderView() noexcept;
    void EndCapture();
}
