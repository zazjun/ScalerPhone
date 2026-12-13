// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <chrono>
#include <optional>

namespace ScalerPhone
{
    class DeferredScale
    {
    public:
        using Clock = std::chrono::steady_clock;
        static constexpr auto settle = std::chrono::milliseconds(350);

        void Adjusted(Clock::time_point now) { readyAt_ = now + settle; }
        void Cancel() { readyAt_.reset(); }
        [[nodiscard]] bool Pending() const { return readyAt_.has_value(); }
        [[nodiscard]] bool Waiting(Clock::time_point now, bool holding) const
        {
            return readyAt_ && (holding || now < *readyAt_);
        }

    private:
        std::optional<Clock::time_point> readyAt_;
    };
}
