// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Settings.h"

#include <cmath>
#include <utility>
#include <variant>
#include <vector>

namespace ScalerPhone
{
    inline constexpr double scaleSettingStep = 0.01;

    inline double RoundScaleEdit(double value)
    {
        return std::round(value * 100.0) / 100.0;
    }

    enum class MenuResult { idle, saved, writeFailed };
    enum class SettingsAction { saveOnClose, saveManually, restoreDefaults };
    using SettingsCommand = std::variant<Settings, SettingsAction>;

    inline Settings DefaultsForDraft(Settings defaults, const Settings& draft, bool nativeLocked)
    {
        defaults.autoSave = draft.autoSave;
        if (nativeLocked) defaults.forceNative = draft.forceNative;
        return defaults;
    }

    // The menu owns the latest accepted settings. The game thread consumes the
    // same snapshots in order and reports which snapshot actually reached disk.
    class SettingsDraftStore
    {
    public:
        explicit SettingsDraftStore(Settings initial = {}, bool hasPersisted = true)
            : applied_(initial), savedBaseline_(std::move(initial)), hasPersisted_(hasPersisted) {}

        [[nodiscard]] const Settings& Draft() const { return applied_; }
        [[nodiscard]] const Settings* Persisted() const { return hasPersisted_ ? &savedBaseline_ : nullptr; }
        [[nodiscard]] bool Dirty() const { return applied_ != savedBaseline_; }
        [[nodiscard]] bool HasPending() const { return !pendingSettings_.empty(); }
        [[nodiscard]] bool RestoringDefaults() const { return restoringDefaults_; }

        SettingsIssue Accept(Settings candidate, bool nativeLocked, double Settings::* roundScale = nullptr)
        {
            if (restoringDefaults_) return {};
            return ValidateAndApply(std::move(candidate), nativeLocked, roundScale, true);
        }

        void RequestSave(SettingsAction action) { pendingSettings_.emplace_back(action); }

        bool RequestDefaults()
        {
            if (restoringDefaults_) return false;
            pendingSettings_.emplace_back(SettingsAction::restoreDefaults);
            restoringDefaults_ = true;
            return true;
        }

        SettingsIssue ApplyDefaults(Settings defaults, bool nativeLocked)
        {
            // Already on the game thread at the restore command's position in the queue.
            restoringDefaults_ = false;
            return ValidateAndApply(DefaultsForDraft(std::move(defaults), applied_, nativeLocked),
                                    nativeLocked, nullptr, false);
        }

        std::vector<SettingsCommand> TakePending() { return std::exchange(pendingSettings_, {}); }

        [[nodiscard]] bool ShouldSave(const Settings& applied, SettingsAction action) const
        {
            return action == SettingsAction::saveManually
                || (action == SettingsAction::saveOnClose && applied.autoSave && applied != savedBaseline_);
        }

        MenuResult CompleteSave(const Settings& saved, bool verified)
        {
            if (!verified) return MenuResult::writeFailed;
            savedBaseline_ = saved;
            hasPersisted_ = true;
            return MenuResult::saved;
        }

    private:
        SettingsIssue ValidateAndApply(Settings candidate, bool nativeLocked, double Settings::* roundScale, bool enqueue)
        {
            const auto* lockedBackend = nativeLocked ? &applied_ : nullptr;
            auto issue = CheckSettings(candidate, lockedBackend, &applied_);
            if (issue.error == SettingsError::none && roundScale) {
                // Check the typed value before rounding can hide a range violation.
                candidate.*roundScale = RoundScaleEdit(candidate.*roundScale);
                issue = CheckSettings(candidate, lockedBackend, &applied_);
            }
            if (issue.error == SettingsError::none && candidate != applied_) {
                if (enqueue) pendingSettings_.emplace_back(candidate);
                applied_ = std::move(candidate);
            }
            return issue;
        }

        Settings applied_;
        // Without a readable user INI, the startup fallback is the clean baseline.
        Settings savedBaseline_;
        bool hasPersisted_;
        bool restoringDefaults_{};
        std::vector<SettingsCommand> pendingSettings_;
    };

    // A numeric widget owns its temporary value across frames. Disappearing controls
    // discard unfinished input, and a step button can report an immediate edit.
    template<class T>
    class NumericSettingEdit
    {
    public:
        T Begin(T valid, std::uint64_t frame)
        {
            if (frame != frame_ + 1) editing_.reset();
            frame_ = frame;
            return editing_.value_or(valid);
        }

        std::optional<T> Finish(T value, bool changed, bool active, bool deactivatedAfterEdit)
        {
            if (deactivatedAfterEdit || (changed && !active)) {
                editing_.reset();
                return value;
            }
            if (!active) editing_.reset();
            else if (changed) editing_ = value;
            return std::nullopt;
        }

    private:
        std::uint64_t frame_{};
        std::optional<T> editing_;
    };
}
