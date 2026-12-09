// SPDX-License-Identifier: Apache-2.0
#include "ScreenWorker.h"
#include "ScreenPresentation.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <array>
#include <atomic>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <thread>

namespace ScalerPhone::Screen
{
    namespace
    {
        using Clock = ScreenWorker::Clock;
        using namespace std::chrono;

        static_assert(std::atomic<std::uint64_t>::is_always_lock_free);

        Clock::duration FrameInterval(unsigned maxHz)
        {
            return ceil<Clock::duration>(duration<double>(1.0 / std::clamp(maxHz, 1u, 60u)));
        }

        struct Job
        {
            HudSnapshot sample;
            SurfaceSize size;
            std::uint64_t epoch;
            std::uint32_t targetId;
            std::optional<Clock::time_point> expiry;
            bool urgent;
        };

        bool SameNumber(double a, double b)
        {
            return a == b || (std::isnan(a) && std::isnan(b));
        }

        bool SameNumber(std::optional<double> a, std::optional<double> b)
        {
            return a.has_value() == b.has_value() && (!a || SameNumber(*a, *b));
        }

        bool PriorityChange(const Job& before, const HudSnapshot& b, SurfaceSize size, std::uint32_t targetId)
        {
            const auto& a = before.sample;
            return before.targetId != targetId || before.size != size || a.name != b.name
                || a.screenPreview != b.screenPreview || a.paused != b.paused || Positive(a.actual) != Positive(b.actual) || a.sex != b.sex
                || a.english != b.english || a.timeFormat != b.timeFormat || !SameNumber(a.step, b.step) || a.immediate != b.immediate
                || a.deferredScale != b.deferredScale || a.awaitingSettle != b.awaitingSettle || a.gts != b.gts
                || a.gtsReference != b.gtsReference || a.backendFallback != b.backendFallback
                || a.writesBlocked != b.writesBlocked || a.canGrow != b.canGrow
                || a.playerComparison != b.playerComparison
                || (b.playerComparison && (a.targetIsPlayer != b.targetIsPlayer || a.playerSex != b.playerSex
                    || Positive(a.playerComparisonScale) != Positive(b.playerComparisonScale)));
        }

        bool SameReadouts(const HudSnapshot& a, const HudSnapshot& b)
        {
            return SameNumber(a.actual, b.actual) && SameNumber(a.backendTarget, b.backendTarget)
                && SameNumber(a.requested, b.requested) && SameNumber(a.estimatedHeightMeters, b.estimatedHeightMeters)
                && SameNumber(a.personalLimit, b.personalLimit) && SameNumber(a.effectiveLimit, b.effectiveLimit)
                && a.gameMinutes == b.gameMinutes
                && (!b.playerComparison || SameNumber(a.playerComparisonScale, b.playerComparisonScale));
        }
    }

    struct ScreenWorker::Impl
    {
        struct Slot
        {
            mutable std::mutex mutex;
            std::shared_ptr<const ReadyFrame> frame;
        };

        explicit Impl(unsigned maxHz) :
            interval(FrameInterval(maxHz)),
            wake(CreateEventW(nullptr, FALSE, FALSE, nullptr))
        {
            if (!wake) throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "ScreenWorker CreateEvent");
        }

        ~Impl() { CloseHandle(wake); }

        void ClearReady()
        {
            published.store(0);
            for (auto& slot : slots) {
                const std::lock_guard lock(slot.mutex);
                slot.frame.reset();
            }
        }

        void Publish(std::shared_ptr<const ReadyFrame> frame)
        {
            auto& slot = slots[frame->frameSequence % slots.size()];
            const std::lock_guard lock(slot.mutex);
            if (frame->sessionEpoch != epoch.load() || !running.load()) return;
            const auto sequence = frame->frameSequence;
            slot.frame = std::move(frame);
            published.store(sequence, std::memory_order_release);
        }

        void Run()
        {
            std::optional<ScreenRenderer> renderer;
            std::optional<Job> displayedFeedback;
            std::uint64_t currentEpoch{};
            std::optional<Clock::time_point> lastRender;
            while (running.load()) {
                const auto now = Clock::now();
                auto deadline = Clock::time_point::max();
                std::optional<Job> job;
                const auto latestEpoch = epoch.load();
                if (currentEpoch != latestEpoch) {
                    currentEpoch = latestEpoch;
                    lastRender.reset();
                    displayedFeedback.reset();
                    ClearReady();
                }
                const auto expires = displayedFeedback ? *displayedFeedback->expiry : Clock::time_point::max();
                {
                    const std::lock_guard lock(mailboxMutex);
                    // A producer may already have submitted for a newer epoch.
                    if (pending && pending->epoch < currentEpoch) pending.reset();
                    if (lastSubmitted && lastSubmitted->epoch < currentEpoch) lastSubmitted.reset();
                    if (pending && pending->epoch == currentEpoch) {
                        const auto nextOrdinary = lastRender ? *lastRender + interval : Clock::time_point::min();
                        if (pending->urgent || now >= nextOrdinary || now >= expires) {
                            job = std::move(pending);
                            pending.reset();
                        } else {
                            deadline = nextOrdinary;
                        }
                    }
                }
                if (!job && now >= expires) {
                    job = std::move(displayedFeedback);
                    displayedFeedback.reset();
                }
                if (!job) {
                    deadline = std::min(deadline, expires);
                    const auto timeout = deadline == Clock::time_point::max() ? INFINITE :
                        static_cast<DWORD>(std::max(0LL, ceil<milliseconds>(deadline - Clock::now()).count()));
                    if (WaitForSingleObject(wake, timeout) == WAIT_FAILED) {
                        failedEpoch.store(currentEpoch);
                        return;
                    }
                    continue;
                }
                if (job->epoch != epoch.load() || !running.load()) continue;
                const auto started = Clock::now();
                if (job->expiry) {
                    const auto remaining = ceil<milliseconds>(*job->expiry - started).count();
                    job->sample.feedbackAgeMs = std::clamp(feedbackDurationMs - remaining, 0LL, feedbackDurationMs);
                }
                try {
                    if (!renderer) renderer.emplace();
                    auto mips = BuildMipChain(renderer->Draw(job->sample, job->size), job->size);
                    Publish(std::make_shared<const ReadyFrame>(ReadyFrame{
                        job->epoch, ++nextSequence, job->size, std::move(mips)}));
                    failedEpoch.store(0);
                    lastRender = started;
                    displayedFeedback.reset();
                    if (job->expiry && FeedbackRecent(job->sample)) displayedFeedback = std::move(job);
                } catch (...) {
                    failedEpoch.store(job->epoch);
                }
            }
        }

        Clock::duration interval; // Protected by mailboxMutex.
        const HANDLE wake;
        std::mutex lifecycleMutex;
        std::thread thread;
        std::atomic<bool> running{};
        std::atomic<std::uint64_t> epoch{1}, published{}, failedEpoch{};
        std::uint64_t nextSequence{};
        std::mutex mailboxMutex;
        std::optional<Job> lastSubmitted, pending;
        std::array<Slot, 2> slots;
    };

    ScreenWorker::ScreenWorker(unsigned maxHz) : impl_(std::make_unique<Impl>(maxHz)) {}

    ScreenWorker::~ScreenWorker() { Stop(); }

    void ScreenWorker::Start()
    {
        const std::lock_guard lock(impl_->lifecycleMutex);
        if (impl_->thread.joinable()) {
            if (impl_->running.load()) return;
            impl_->thread.join();
        }
        impl_->failedEpoch.store(0);
        impl_->running.store(true);
        try {
            impl_->thread = std::thread([state = impl_.get()] {
                try {
                    state->Run();
                } catch (...) {
                    state->failedEpoch.store(state->epoch.load());
                }
                state->running.store(false);
            });
        } catch (...) {
            impl_->running.store(false);
            throw;
        }
    }

    void ScreenWorker::Stop()
    {
        const std::lock_guard lock(impl_->lifecycleMutex);
        if (!impl_->thread.joinable()) return;
        impl_->running.store(false);
        InvalidateSession();
        impl_->thread.join();
        const std::lock_guard mailboxLock(impl_->mailboxMutex);
        impl_->lastSubmitted.reset();
        impl_->pending.reset();
        impl_->ClearReady();
    }

    void ScreenWorker::InvalidateSession() noexcept
    {
        // Epoch filters both slots and in-flight work immediately. The worker reclaims them on wake.
        impl_->epoch.fetch_add(1);
        SetEvent(impl_->wake);
    }

    void ScreenWorker::SetMaxHz(unsigned maxHz) noexcept
    {
        const auto interval = FrameInterval(maxHz);
        const std::lock_guard lock(impl_->mailboxMutex);
        if (impl_->interval == interval) return;
        impl_->interval = interval;
        if (impl_->pending) SetEvent(impl_->wake);
    }

    void ScreenWorker::Submit(const HudSnapshot& snapshot, SurfaceSize size, Clock::time_point now)
    {
        Submit(snapshot, size, now, 0);
    }

    void ScreenWorker::Submit(const HudSnapshot& snapshot, SurfaceSize size, Clock::time_point now, std::uint32_t targetId,
        Clock::time_point feedbackAt)
    {
        const auto epoch = impl_->epoch.load();
        {
            const std::lock_guard lock(impl_->mailboxMutex);
            if (!impl_->running.load() || epoch != impl_->epoch.load()) return;
            std::optional<Clock::time_point> expiry;
            if (FeedbackRecent(snapshot)) {
                const auto trigger = feedbackAt != Clock::time_point{} ? feedbackAt : now - milliseconds(snapshot.feedbackAgeMs);
                expiry = trigger + milliseconds(feedbackDurationMs);
            }
            bool urgent = true;
            const auto& previous = impl_->lastSubmitted;
            if (previous && previous->epoch == epoch) {
                // Reconstruct the trigger from the submitted age. Millisecond rounding can shift
                // repeated observations of a single trigger by less than one millisecond.
                const auto rounding = feedbackAt == Clock::time_point{} ? milliseconds(1) : milliseconds(0);
                const bool newFeedback = expiry && (!previous->expiry || snapshot.feedback != previous->sample.feedback
                    || *expiry > *previous->expiry + rounding);
                if (!newFeedback && expiry && previous->expiry) expiry = previous->expiry;
                const bool priority = PriorityChange(*previous, snapshot, size, targetId);
                const bool hadFeedback = previous->expiry && now < *previous->expiry;
                const bool hasFeedback = expiry && now < *expiry;
                // The worker already schedules the fade when feedback reaches its deadline.
                if (!priority && !newFeedback && hadFeedback == hasFeedback && SameReadouts(previous->sample, snapshot)) {
                    return;
                }
                urgent = newFeedback || priority
                    || (impl_->pending && impl_->pending->epoch == epoch && impl_->pending->urgent);
            }
            Job job{snapshot, size, epoch, targetId, expiry, urgent};
            impl_->lastSubmitted = job;
            impl_->pending = std::move(job);
        }
        SetEvent(impl_->wake);
    }

    std::shared_ptr<const ReadyFrame> ScreenWorker::AcquireLatest(std::uint64_t& lastConsumedSeq) const noexcept
    {
        const auto epoch = impl_->epoch.load();
        const auto seq = impl_->published.load(std::memory_order_acquire);
        if (!impl_->running.load() || seq <= lastConsumedSeq) return {};
        const auto& slot = impl_->slots[seq % impl_->slots.size()];
        const std::unique_lock lock(slot.mutex, std::try_to_lock);
        if (!lock || !slot.frame || slot.frame->frameSequence != seq || slot.frame->sessionEpoch != epoch
            || impl_->published.load(std::memory_order_acquire) != seq || impl_->epoch.load() != epoch) return {};
        lastConsumedSeq = seq;
        return slot.frame;
    }

    bool ScreenWorker::Failed() const noexcept
    {
        const auto failed = impl_->failedEpoch.load();
        return failed != 0 && (failed == impl_->epoch.load() || !impl_->running.load());
    }
}
