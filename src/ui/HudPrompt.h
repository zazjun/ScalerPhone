// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <RE/B/BSPointerHandle.h>

#include <string>
#include <mutex>

namespace RE
{
    class UI;
    class UIMessage;
}

namespace ScalerPhone
{
    class HudPrompt
    {
    public:
        void Observe(const RE::UIMessage& message);
        void Clear();
        RE::NiPointer<RE::TESObjectREFR> Target(RE::UI& ui) const;

    private:
        mutable std::mutex mutex_;
        RE::ObjectRefHandle shown_;
        std::string text_;
    };
}
