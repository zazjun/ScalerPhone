// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Localization.h"
#include "SettingsDraft.h"
#include "TargetMenu.h"

namespace ScalerPhone
{
    using WakeSettings = void (*)();
    using SubmitTargetRequest = bool (*)(TargetRequest);
    using FrameworkMenuEvent = void (__stdcall*)(int);

    void QueueSettingsSaveOnClose();
    std::vector<SettingsCommand> TakePendingSettings();
    std::optional<Settings> ApplySettingsDefaults(Settings defaults);
    bool ShouldSaveSettings(const Settings& applied, SettingsAction action);
    void CompleteSettingsSave(const Settings& saved, bool verified);
    void PublishGtsStatus(GtsRuntimeStatus status);
    void PublishTargetDiagnostics(TargetDiagnostics snapshot);
    void SetTargetMenuResult(std::uint64_t epoch, TargetActionResult result);
    bool RegisterSettingsMenu(const Settings& initial, bool hasPersisted, const LanguageCatalog& languages,
                              WakeSettings wake, FrameworkMenuEvent event,
                              SubmitTargetRequest submitTarget);
}
