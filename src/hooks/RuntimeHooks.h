// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

namespace RE
{
    class InputEvent;
    class UIMessage;
}

namespace ScalerPhone
{
    using InputDispatcher = void (*)(void*, RE::InputEvent**);
    using InputFrame = void (*)(InputDispatcher, void*, RE::InputEvent**, std::int32_t rawWheel);
    using HudObserver = void (*)(const RE::UIMessage&);

    bool InstallInputHooks(InputFrame frame);
    bool InstallHudObserver(HudObserver observer);
    using RenderFrameObserver = void (*)() noexcept;
    bool InstallRenderFrameHook(RenderFrameObserver observer);
}
