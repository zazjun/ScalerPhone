// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "HudAck.h"
#include "Localization.h"
#include "Settings.h"
#include "PrismaViewV1.h"

#include <array>
#include <atomic>
#include <cmath>
#include <format>
#include <optional>
#include <string>

namespace ScalerPhone
{
    inline std::optional<int> GameClockMinutes(double hour)
    {
        if (!std::isfinite(hour) || hour < 0.0 || hour > 24.0) {
            return std::nullopt;
        }
        return static_cast<int>(hour * 60.0) % (24 * 60);
    }

    inline std::string FormatGameClock(std::optional<int> minutes, TimeFormat format, const Language& language = Language::BuiltInEnglish())
    {
        if (!minutes || *minutes < 0 || *minutes >= 1440) return language.Text(TextKey::hud_unavailable_time);
        const int hour = *minutes / 60;
        const int minute = *minutes % 60;
        if (format == TimeFormat::twentyFourHour) return std::format("{:02}:{:02}", hour, minute);
        return std::format("{}:{:02} {}", (hour + 11) % 12 + 1, minute,
            language.Text(hour < 12 ? TextKey::hud_am : TextKey::hud_pm));
    }

    struct HeightReadout
    {
        std::optional<double> meters;
        LengthUnit unit = LengthUnit::metric;

        HeightReadout& operator=(std::optional<double> estimate)
        {
            meters = estimate;
            return *this;
        }

        bool operator==(const HeightReadout&) const = default;

        // ScreenWorker compares readouts through SameNumber. Include the unit in
        // that comparison so unit changes pass through the normal frame queue.
        friend bool SameNumber(const HeightReadout& a, const HeightReadout& b)
        {
            return a.unit == b.unit && (a.meters == b.meters ||
                (a.meters && b.meters && std::isnan(*a.meters) && std::isnan(*b.meters)));
        }
    };

    class HudLanguage
    {
    public:
        const Language& Get() const { return language_ ? *language_ : Language::BuiltInEnglish(); }
        HudLanguage& operator=(const Language& language) noexcept
        {
            language_ = &language;
            return *this;
        }
        // The existing paused-screen entry point passes a bool. Capture the current
        // catalog selection on the producer thread, before the frame enters the queue.
        HudLanguage& operator=(bool) noexcept
        {
            language_ = pauseLanguage_.load();
            return *this;
        }
        static void SetPauseLanguage(const Language& language) noexcept { pauseLanguage_.store(&language); }
        bool operator==(const HudLanguage&) const = default;

    private:
        const Language* language_{};
        static inline std::atomic<const Language*> pauseLanguage_{};
    };

    struct HudSnapshot
    {
        std::string name;
        std::optional<double> actual;
        HeightReadout estimatedHeightMeters;
        std::optional<double> requested;
        std::optional<double> backendTarget;
        std::optional<double> personalLimit;
        std::optional<double> effectiveLimit;
        double step{};
        bool gts{};
        bool gtsReference{};
        bool backendFallback{};
        bool writesBlocked{};
        ScaleDirections canGrow; // The existing ScreenWorker comparison also tracks shrink permission.
        Sex sex{};
        bool playerComparison{};
        std::optional<double> playerComparisonScale;
        bool targetIsPlayer{};
        Sex playerSex{};
        bool immediate{};
        bool deferredScale{};
        bool awaitingSettle{};
        std::optional<int> gameMinutes;
        TimeFormat timeFormat = TimeFormat::twelveHour;
        HudLanguage english; // Retain the field used by the existing M5 bridge and priority comparison.
        bool paused{};
        bool screenPreview{};
        int hudScale = 100;
        int hudCorner = 0;
        int marginX = 3;
        int marginY = 4;
        int feedback{}; // 1 grow, -1 shrink, 2 reset, 3 step.
        long long feedbackAgeMs{};
        bool operator==(const HudSnapshot&) const = default;
    };

    std::string BuildHudPacket(const HudSnapshot& sample, std::uint64_t sequence, std::array<unsigned, 4> version);

    class PhoneHud
    {
    public:
        using Clock = HudAck::Clock;
        void Initialize();
        bool Open(Clock::time_point now);
        void Close();
        void SetSuspended(bool suspended, Clock::time_point now);
        bool Ready(Clock::time_point now);
        const char* Failure(Clock::time_point now);
        bool HasAnyFocus() const;
        void Publish(HudSnapshot snapshot, Clock::time_point now);

    private:
        PrismaViewV1* api_{};
        PrismaHandle view_{};
        HudAck acknowledgement_;
        bool listenerRegistered_{};
        bool open_{};
        bool suspended_{};
        std::optional<HudSnapshot> lastSnapshot_;
        Clock::time_point nextHeartbeat_{};
    };
}
