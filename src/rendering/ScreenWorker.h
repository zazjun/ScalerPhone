// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ScreenFrame.h"

#include <chrono>

namespace ScalerPhone::Screen
{
    struct ReadyFrame
    {
        std::uint64_t sessionEpoch;
        std::uint64_t frameSequence;
        SurfaceSize size;
        std::vector<Pixels> mips;
    };

    class ScreenWorker
    {
    public:
        using Clock = std::chrono::steady_clock;

        explicit ScreenWorker(unsigned maxHz = 15);
        ~ScreenWorker();
        ScreenWorker(const ScreenWorker&) = delete;
        ScreenWorker& operator=(const ScreenWorker&) = delete;

        void Start();
        void Stop();
        void SetMaxHz(unsigned maxHz) noexcept;
        void InvalidateSession() noexcept;
        void Submit(const HudSnapshot& snapshot, SurfaceSize size, Clock::time_point now);
        // The FormID distinguishes targets with the same name. An exact feedback trigger avoids age rounding.
        void Submit(const HudSnapshot& snapshot, SurfaceSize size, Clock::time_point now, std::uint32_t targetId,
            Clock::time_point feedbackAt = {});

        // Null if nothing newer is available. Acquired frames remain immutable after publication.
        std::shared_ptr<const ReadyFrame> AcquireLatest(std::uint64_t& lastConsumedSeq) const noexcept;
        bool Failed() const noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}
