// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ScaleControl.h"

#include <array>
#include <filesystem>
#include <string>

namespace ScalerPhone
{
    struct InputRouting
    {
        std::uint8_t grow, shrink, stepDown, stepUp;
        bool wheel, arrows;
        std::uint16_t reserved{};
        bool operator==(const InputRouting&) const = default;
    };
    static_assert(sizeof(InputRouting) == 8);

    enum class LengthUnit { metric = 0, imperial = 1 };

    enum class TimeFormat { twelveHour = 0, twentyFourHour = 1 };

    struct Settings
    {
        int toggle = 0, bind = 39, reset = 40;
        int grow = 200, shrink = 208, stepDown = 203, stepUp = 205;
        bool wheel = true, arrows = true;
        double delay = 0.35, interval = 0.10;
        std::string language = "en";
        LengthUnit lengthUnit = LengthUnit::metric;
        TimeFormat timeFormat = TimeFormat::twelveHour;
        ScaleMode mode = ScaleMode::delayed;
        bool overallOneReset = false, onlyFemaleGrowth = true;
        // False lets the backend policy choose automatically, including native fallback if GTS is unavailable.
        bool forceNative = false, allowUnequippedHUD = false;
        double minimum = defaultScaleMinimum, maximum = defaultScaleMaximum, rate = 1.0, defaultStep = 0.10;
        int hudScale = 100, hudCorner = 0, marginX = 3, marginY = 4;
        bool playerComparison = false;
        bool dynamicScreen = true;
        int dynamicScreenMaxHz = 15;
        bool verbose = true;
        bool autoSave = true;

        [[nodiscard]] ScaleOptions Scale() const;
        [[nodiscard]] InputRouting Routing() const;
        [[nodiscard]] int ToggleKey() const { return allowUnequippedHUD && toggle == 0 ? 64 : toggle; }
        [[nodiscard]] bool Deferred() const { return mode == ScaleMode::delayed; }
        bool operator==(const Settings&) const = default;
    };

    struct RuntimeSettingsChanges
    {
        bool scale{};
        bool backend{};
        bool repeat{};
        bool step{};
        bool routing{};
        bool shortcuts{};
        bool language{};
        bool dynamicScreen{};
        bool display{};
        bool operator==(const RuntimeSettingsChanges&) const = default;
    };

    RuntimeSettingsChanges CompareRuntimeSettings(const Settings& before, const Settings& after);

    enum class SettingsError { none, keys, repeat, scale, step, display, invertedBounds, mode, backend };
    enum class HotkeyAction { none, toggle, bind, reset, grow, shrink, unbind, cycleStep, implicitToggle };

    struct SettingsIssue
    {
        SettingsError error{};
        HotkeyAction occupiedBy{};
        int key{};
    };

    SettingsIssue CheckSettings(const Settings& config, const Settings* lockedBackend = nullptr,
                                const Settings* previous = nullptr);
    inline SettingsError ValidateSettings(const Settings& config) { return CheckSettings(config).error; }
    Settings RepairSettings(Settings config);

    struct SettingsPaths
    {
        std::filesystem::path user;
        std::array<std::filesystem::path, 3> legacy;
        std::array<std::filesystem::path, 2> defaults;
        std::array<std::filesystem::path, 3> languages;
    };

    SettingsPaths MakeSettingsPaths(const std::filesystem::path& gameRoot,
                                   const std::filesystem::path& moduleDirectory,
                                   const std::filesystem::path& documentsIni);
    SettingsPaths ResolveSettingsPaths(const void* address, const std::filesystem::path& documentsIni);
    Settings ReadSettingsFile(const std::filesystem::path& file);
    Settings ReadDefaultSettings(const SettingsPaths& paths);
    Settings ReadOrCreateSettings(const SettingsPaths& paths, bool* hasPersisted = nullptr);
    bool SaveSettingsFile(const std::filesystem::path& file, const Settings& config);
}
