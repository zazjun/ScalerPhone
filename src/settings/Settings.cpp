// SPDX-License-Identifier: Apache-2.0
#include "Localization.h"
#include "Settings.h"

#include <array>
#include <cmath>

namespace ScalerPhone
{
    ScaleOptions Settings::Scale() const
    {
        return {minimum, maximum, rate, mode,
                overallOneReset ? ResetMode::overallOne : ResetMode::natural, onlyFemaleGrowth};
    }

    InputRouting Settings::Routing() const
    {
        return {static_cast<std::uint8_t>(grow), static_cast<std::uint8_t>(shrink), static_cast<std::uint8_t>(stepDown),
                static_cast<std::uint8_t>(stepUp), wheel, arrows};
    }

    RuntimeSettingsChanges CompareRuntimeSettings(const Settings& before, const Settings& after)
    {
        return {
            .scale = before.Scale() != after.Scale(),
            .backend = before.forceNative != after.forceNative,
            .repeat = before.delay != after.delay || before.interval != after.interval,
            .step = before.defaultStep != after.defaultStep,
            .routing = before.Routing() != after.Routing(),
            .shortcuts = before.ToggleKey() != after.ToggleKey() || before.bind != after.bind || before.reset != after.reset,
            .language = before.language != after.language,
            .dynamicScreen = before.dynamicScreen != after.dynamicScreen || before.dynamicScreenMaxHz != after.dynamicScreenMaxHz,
            .display = before.language != after.language || before.lengthUnit != after.lengthUnit
                || before.timeFormat != after.timeFormat
                || before.hudScale != after.hudScale || before.hudCorner != after.hudCorner
                || before.marginX != after.marginX || before.marginY != after.marginY
                || before.playerComparison != after.playerComparison
        };
    }

    namespace
    {
        struct Hotkey
        {
            HotkeyAction action;
            int Settings::* value;
            bool directional{};
        };

        constexpr Hotkey hotkeys[]{
            {HotkeyAction::toggle, &Settings::toggle},
            {HotkeyAction::bind, &Settings::bind},
            {HotkeyAction::reset, &Settings::reset},
            {HotkeyAction::grow, &Settings::grow, true},
            {HotkeyAction::shrink, &Settings::shrink, true},
            {HotkeyAction::unbind, &Settings::stepDown, true},
            {HotkeyAction::cycleStep, &Settings::stepUp, true},
        };

        int ActiveKey(const Settings& config, const Hotkey& hotkey)
        {
            if (hotkey.action == HotkeyAction::toggle) return config.ToggleKey();
            return hotkey.directional && !config.arrows ? 0 : config.*hotkey.value;
        }

        HotkeyAction ActionName(const Settings& config, const Hotkey& hotkey)
        {
            return hotkey.action == HotkeyAction::toggle && config.toggle == 0
                ? HotkeyAction::implicitToggle : hotkey.action;
        }

        struct Validation
        {
            SettingsIssue issue;
            void (*restore)(Settings&){};
            const Hotkey* invalidKey{};
        };

        template<auto Member>
        Validation Invalid(SettingsError error)
        {
            return {{error}, [](Settings& config) { config.*Member = Settings{}.*Member; }};
        }

        bool InRange(double value, double low, double high)
        {
            return std::isfinite(value) && value >= low && value <= high;
        }

        Validation Check(const Settings& config, const Settings* lockedBackend, const Settings* previous)
        {
            std::array<const Hotkey*, 256> used{};
            for (const auto& hotkey : hotkeys) {
                const int raw = config.*hotkey.value;
                if (raw < 0 || raw >= static_cast<int>(used.size())) {
                    return {{SettingsError::keys}, nullptr, &hotkey};
                }
                const int key = ActiveKey(config, hotkey);
                if (!key) continue;
                if (const auto* other = used[key]) {
                    const auto& occupied = previous && ActiveKey(*previous, hotkey) == key ? hotkey : *other;
                    // During load, prefer an explicit F6 binding over the implicit shortcut.
                    const auto& repair = ActionName(config, *other) == HotkeyAction::implicitToggle ? *other : hotkey;
                    return {{SettingsError::keys, ActionName(config, occupied), key}, nullptr, &repair};
                }
                used[key] = &hotkey;
            }
            if (!HoldRepeat{}.Configure(config.delay, Settings{}.interval)) return Invalid<&Settings::delay>(SettingsError::repeat);
            if (!HoldRepeat{}.Configure(Settings{}.delay, config.interval)) return Invalid<&Settings::interval>(SettingsError::repeat);
            if (config.mode < ScaleMode::smooth || config.mode > ScaleMode::immediate) return Invalid<&Settings::mode>(SettingsError::mode);
            if (!ValidPhoneBound(config.minimum)) return Invalid<&Settings::minimum>(SettingsError::scale);
            if (!ValidPhoneBound(config.maximum)) return Invalid<&Settings::maximum>(SettingsError::scale);
            if (InvertedPhoneBounds(config.minimum, config.maximum)) {
                return {{SettingsError::invertedBounds}, [](Settings& value) {
                    value.minimum = defaultScaleMinimum <= value.maximum ? defaultScaleMinimum : 0.0;
                }};
            }
            if (!InRange(config.rate, 0.01, 10.0)) return Invalid<&Settings::rate>(SettingsError::scale);
            if (!ScaleControl{}.SetStep(config.defaultStep)) return Invalid<&Settings::defaultStep>(SettingsError::step);
            if (!ValidLanguageId(config.language)) return Invalid<&Settings::language>(SettingsError::display);
            if (config.lengthUnit < LengthUnit::metric || config.lengthUnit > LengthUnit::imperial) {
                return Invalid<&Settings::lengthUnit>(SettingsError::display);
            }
            if (config.timeFormat != TimeFormat::twelveHour && config.timeFormat != TimeFormat::twentyFourHour) {
                return Invalid<&Settings::timeFormat>(SettingsError::display);
            }
            if (config.hudScale < 50 || config.hudScale > 200) return Invalid<&Settings::hudScale>(SettingsError::display);
            if (config.hudCorner < 0 || config.hudCorner > 3) return Invalid<&Settings::hudCorner>(SettingsError::display);
            if (config.marginX < 0 || config.marginX > 20) return Invalid<&Settings::marginX>(SettingsError::display);
            if (config.marginY < 0 || config.marginY > 20) return Invalid<&Settings::marginY>(SettingsError::display);
            if (config.dynamicScreenMaxHz < 1 || config.dynamicScreenMaxHz > 60) return Invalid<&Settings::dynamicScreenMaxHz>(SettingsError::display);
            if (lockedBackend && config.forceNative != lockedBackend->forceNative) return {{SettingsError::backend}};
            return {};
        }
    }

    SettingsIssue CheckSettings(const Settings& config, const Settings* lockedBackend, const Settings* previous)
    {
        return Check(config, lockedBackend, previous).issue;
    }

    Settings RepairSettings(Settings config)
    {
        for (;;) {
            const auto validation = Check(config, nullptr, nullptr);
            if (validation.issue.error == SettingsError::none) return config;
            if (validation.restore) {
                validation.restore(config);
            } else if (const auto* hotkey = validation.invalidKey) {
                if (config.allowUnequippedHUD && ActionName(config, *hotkey) == HotkeyAction::implicitToggle) {
                    config.allowUnequippedHUD = false;
                }
                config.*hotkey->value = Settings{}.*hotkey->value;
                const int fallback = ActiveKey(config, *hotkey);
                for (const auto& other : hotkeys) {
                    if (&other != hotkey && fallback && ActiveKey(config, other) == fallback) {
                        config.*hotkey->value = 0;
                        break;
                    }
                }
            }
        }
    }
}
