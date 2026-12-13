// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

namespace ScalerPhone::Screen
{
    enum class Content { inactive, preview, live, paused, hold, degraded };

    constexpr Content HandsetContent(bool eligible, bool drawn, bool sheathing, bool armed, bool gameplay)
    {
        if (!eligible) return Content::inactive;
        if (sheathing) return Content::hold;
        if (!drawn) return Content::preview;
        return armed && gameplay ? Content::live : Content::paused;
    }

    // A generation owns the GPU backup. Changing what is painted on the same
    // handset keeps that backup; equipment, loading and disable retire it.
    class ScreenSession
    {
    public:
        bool Present(Content content, bool retry = false) noexcept
        {
            if (content == Content::inactive) return Invalidate();
            if (content == Content::degraded || (phase_ == Content::degraded && !retry) ||
                (content == Content::hold && !WantsBinding()) || phase_ == content) return false;
            if (!WantsBinding()) ++generation_;
            ++revision_;
            phase_ = content;
            return true;
        }

        bool Invalidate() noexcept
        {
            if (phase_ == Content::inactive) return false;
            ++generation_;
            ++revision_;
            phase_ = Content::inactive;
            return true;
        }

        bool Degrade(std::uint64_t expected) noexcept
        {
            if (expected != generation_ || !WantsBinding()) return false;
            ++revision_;
            phase_ = Content::degraded;
            return true;
        }

        [[nodiscard]] bool AcceptsFrame(std::uint64_t expected, Content phase) const noexcept
        {
            return generation_ == expected && phase_ == phase && WantsBinding() && phase != Content::hold;
        }

        [[nodiscard]] bool WantsBinding() const noexcept
        {
            return phase_ != Content::inactive && phase_ != Content::degraded;
        }
        [[nodiscard]] bool RestorePending(std::uint64_t owner, bool hasSwap) const noexcept
        {
            return hasSwap && (owner != generation_ || !WantsBinding());
        }
        [[nodiscard]] std::uint64_t Revision() const noexcept { return revision_; }
        [[nodiscard]] Content Current() const noexcept { return phase_; }
        [[nodiscard]] std::uint64_t Generation() const noexcept { return generation_; }

    private:
        std::uint64_t generation_{};
        std::uint64_t revision_{};
        Content phase_{Content::inactive};
    };
}
