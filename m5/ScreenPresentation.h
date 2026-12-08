#pragma once

#include "../m1/PhoneHud.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <string_view>

namespace ScalerPhone::Screen
{
    inline constexpr long long feedbackDurationMs = 220;

    inline bool Positive(std::optional<double> value)
    {
        return value && std::isfinite(*value) && *value > 0.0;
    }

    inline bool FeedbackRecent(const HudSnapshot& sample)
    {
        return sample.feedback != 0 && sample.feedbackAgeMs >= 0 && sample.feedbackAgeMs < feedbackDurationMs;
    }

    struct FigureLayout
    {
        double target, comparison, targetWidth, comparisonWidth, targetShift, comparisonShift;
    };

    inline FigureLayout LayoutFigures(double ratio, double width, double height, double gap)
    {
        constexpr double aspect = 0.55;
        if (!Positive(ratio)) ratio = 1.0;
        gap = std::min(gap, width);
        const auto maximum = std::max(0.0, std::min(height, (width - gap) / (2 * aspect)));
        const auto target = maximum * std::min(1.0, ratio);
        const auto comparison = maximum * std::min(1.0, 1.0 / ratio);
        const auto travel = std::min(1.0, std::abs(std::log10(ratio))) * (width + gap) / 4;
        return {target, comparison, target * aspect, comparison * aspect,
            ratio > 1 ? travel : 0, ratio < 1 ? -travel : 0};
    }

    inline double CaptionCenter(double areaWidth, double labelWidth, double center, double shift)
    {
        const auto half = std::min(labelWidth, areaWidth) / 2;
        return std::clamp(center + shift, half, areaWidth - half);
    }

    namespace Detail
    {
        // JS rounds an exact midpoint away from zero. Test the binary value,
        // since multiplying by a decimal power can round a near-midpoint to a tie.
        inline bool IsMidpoint(double value, int digits)
        {
            if (digits >= 0) return std::fmod(std::ldexp(std::abs(value), digits + 1), 2.0) == 1.0;
            if (digits < -22) return false; // The required odd factor 5^23 exceeds 53 bits.
            double unit = 1;
            for (int i = 0; i < -digits; ++i) unit *= 10;
            return std::fmod(std::abs(value), unit) == unit / 2;
        }

        inline double RoundMidpoint(double value, int digits)
        {
            if (!IsMidpoint(value, digits)) return value == 0 ? 0 : value;
            return std::nextafter(value, std::copysign(INFINITY, value));
        }

        inline std::wstring Fixed(double value, int digits)
        {
            return std::format(L"{:.{}f}", RoundMidpoint(value, digits), digits);
        }

        inline std::wstring Exponential(double value)
        {
            auto result = std::format(L"{:.2e}", value == 0 ? 0 : value);
            auto exponentAt = result.find(L'e');
            if (exponentAt == std::wstring::npos) return result;
            const auto exponent = std::stoi(result.substr(exponentAt + 1));
            // A carry into a new exponent is already rounded in the JS direction.
            const auto firstDigit = result[0] == L'-' ? 1u : 0u;
            if (result.compare(firstDigit, 4, L"1.00") != 0 || std::abs(value) >= std::pow(10.0, exponent)) {
                const auto adjusted = RoundMidpoint(value, 2 - exponent);
                if (adjusted != value) result = std::format(L"{:.2e}", adjusted);
            }
            exponentAt = result.find(L'e') + 2;
            while (result.size() > exponentAt + 1 && result[exponentAt] == L'0') result.erase(exponentAt, 1);
            return result;
        }
    }

    inline std::wstring Compact(double value)
    {
        return value < 0.01 || value >= 1000 ? Detail::Exponential(value) : Detail::Fixed(value, 2);
    }

    inline std::wstring Ratio(double value, const Language& language = Language::BuiltInEnglish())
    {
        return Utf8ToWide(language.Format(TextKey::hud_ratio, {WideToUtf8(Compact(value))}));
    }

    // Keep thresholds and precision aligned with PhonePresentation.js.
    inline std::wstring FormatLength(std::optional<double> meters, LengthUnit unit,
        const Language& language = Language::BuiltInEnglish())
    {
        if (!Positive(meters)) return {};
        const auto label = [&](TextKey key, std::wstring_view number) {
            return Utf8ToWide(language.Format(key, {WideToUtf8(number)}));
        };
        if (unit != LengthUnit::imperial) {
            if (*meters < 0.01) return label(TextKey::hud_millimeters, Detail::Fixed(*meters * 1000, 1));
            if (*meters < 10) return label(TextKey::hud_meters, Detail::Fixed(*meters, 2));
            if (*meters < 100) return label(TextKey::hud_meters, Detail::Fixed(*meters, 1));
            if (*meters < 1000) return label(TextKey::hud_meters, Detail::Fixed(*meters, 0));
            if (*meters < 1e6) return label(TextKey::hud_kilometers, Detail::Fixed(*meters / 1000, *meters < 1e4 ? 2 : 1));
            return label(TextKey::hud_kilometers, Detail::Exponential(*meters / 1000));
        }

        constexpr double metersPerInch = 0.0254;
        constexpr double metersPerFoot = 0.3048;
        constexpr double metersPerMile = 1609.344; // 5280 ft
        constexpr unsigned inchesPerFoot = 12;
        constexpr unsigned compactFeet = 100;
        const auto feetInches = [&](unsigned feet, unsigned inches) {
            return Utf8ToWide(language.Format(TextKey::hud_feet_inches, {std::to_string(feet), std::to_string(inches)}));
        };

        // Choose miles before converting to feet or inches to keep finite inputs finite.
        if (*meters >= metersPerMile) {
            const auto miles = *meters / metersPerMile;
            return label(TextKey::hud_miles, miles >= 1000 ? Detail::Exponential(miles) : Detail::Fixed(miles, 2));
        }
        const auto feet = *meters / metersPerFoot;
        if (feet >= compactFeet) return label(TextKey::hud_feet, Detail::Fixed(feet, 0));

        const auto inches = *meters / metersPerInch;
        if (*meters < metersPerFoot) {
            auto text = Detail::Fixed(inches, inches < 1 ? 2 : 1);
            if (text == L"12.0") return feetInches(1, 0);
            if (text == L"0.00") text = Detail::Exponential(inches);
            return label(TextKey::hud_inches, text);
        }
        const auto rounded = static_cast<unsigned>(std::round(inches));
        if (rounded >= compactFeet * inchesPerFoot) return label(TextKey::hud_feet, std::to_wstring(compactFeet));
        return feetInches(rounded / inchesPerFoot, rounded % inchesPerFoot);
    }

    inline std::wstring GameClock(std::optional<int> minutes, const Language& language = Language::BuiltInEnglish())
    {
        if (!minutes || *minutes < 0 || *minutes >= 1440) return Utf8ToWide(language.Text(TextKey::hud_unavailable_time));
        return std::format(L"{:02}:{:02}", *minutes / 60, *minutes % 60);
    }

    enum class Theme { neutral, pink, blue };

    struct ScreenPresentation
    {
        Theme theme{};
        bool active{}, growDisabled{}, shrinkDisabled{}, growActive{}, shrinkActive{}, modeEmphasis{}, stepEmphasis{};
        bool playerComparison{};
        double ratio{1}, comparisonRatio{1};
        std::wstring readout, height, clock, version, sexBadge;
        std::wstring primaryLimit, secondaryLimit, atLimit, writeStatus;
        std::wstring mode, step, goal;
        std::wstring comparisonCaption, nameFallback, targetCaption, emptyHint;
        std::wstring growLabel, shrinkLabel, network;
    };

    ScreenPresentation PresentScreen(const HudSnapshot& sample);
}
