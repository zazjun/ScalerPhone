// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <chrono>
#include <cstdint>

namespace ScalerPhone
{
    class HudAck
    {
    public:
        using Clock = std::chrono::steady_clock;
        void Begin(Clock::time_point now) { first_ = sent_ + 1; last_ = now; observed_ = 0; }
        void Close() { first_ = 0; }
        std::uint64_t Next() { return ++sent_; }

        void Observe(std::uint64_t sequence, Clock::time_point now)
        {
            if (first_ && sequence >= first_ && sequence <= sent_ && sequence > observed_) {
                observed_ = sequence;
                last_ = now;
            }
        }

        bool Expired(Clock::time_point now) const { return first_ && now - last_ >= std::chrono::seconds(2); }
        bool HasAcknowledged() const { return first_ && observed_ >= first_; }
        bool Ready(Clock::time_point now) const { return HasAcknowledged() && !Expired(now); }

    private:
        std::uint64_t sent_{};
        std::uint64_t first_{};
        std::uint64_t observed_{};
        Clock::time_point last_{};
    };
}
