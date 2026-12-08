#pragma once

#include <cstdint>

namespace ScalerPhone::Screen
{
    // Desired state. The renderer keeps at most one binding, tagged with its owning
    // generation. A retired binding is RestorePending until that renderer drains it.
    class ScreenSession
    {
    public:
        enum class Phase { inactive, awaitingSource, active, pausePending, paused, degraded };

        bool Begin(bool openingPhone = false) noexcept
        {
            if (phase_ != Phase::inactive && !IsPaused() && !(openingPhone && phase_ == Phase::degraded)) return false;
            ++generation_;
            phase_ = Phase::awaitingSource;
            return true;
        }

        bool Invalidate() noexcept
        {
            if (phase_ == Phase::inactive) return false;
            ++generation_;
            phase_ = Phase::inactive;
            return true;
        }

        bool Pause(std::uint64_t expected) noexcept
        {
            if (expected != generation_) return false;
            if (phase_ == Phase::awaitingSource) return Invalidate();
            if (phase_ != Phase::active) return false;
            phase_ = Phase::pausePending;
            return true;
        }

        bool RefreshPause(std::uint64_t expected) noexcept
        {
            if (expected != generation_ || !IsPaused()) return false;
            phase_ = Phase::pausePending;
            return true;
        }

        bool Degrade(std::uint64_t expected) noexcept
        {
            if (expected != generation_ || !WantsBinding()) return false;
            phase_ = Phase::degraded;
            return true;
        }

        bool Uploaded(std::uint64_t expected, Phase phase) noexcept
        {
            if (!AcceptsFrame(expected, phase)) return false;
            phase_ = phase == Phase::pausePending ? Phase::paused : Phase::active;
            return true;
        }

        [[nodiscard]] bool AcceptsFrame(std::uint64_t expected, Phase phase) const noexcept
        {
            return generation_ == expected && phase_ == phase && (WantsLive() || phase == Phase::pausePending);
        }

        [[nodiscard]] bool WantsLive() const noexcept { return phase_ == Phase::awaitingSource || phase_ == Phase::active; }
        [[nodiscard]] bool IsPaused() const noexcept { return phase_ == Phase::pausePending || phase_ == Phase::paused; }
        [[nodiscard]] bool WantsBinding() const noexcept { return WantsLive() || IsPaused(); }
        [[nodiscard]] bool RestorePending(std::uint64_t owner, bool hasSwap) const noexcept
        {
            return hasSwap && (owner != generation_ || !WantsBinding());
        }

        [[nodiscard]] Phase Current() const noexcept { return phase_; }
        [[nodiscard]] std::uint64_t Generation() const noexcept { return generation_; }

    private:
        std::uint64_t generation_{};
        Phase phase_{Phase::inactive};
    };
}
