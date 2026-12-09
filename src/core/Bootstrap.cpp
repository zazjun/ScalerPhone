// SPDX-License-Identifier: Apache-2.0
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>

#include "RuntimeLifecycle.h"
#include "RuntimeProfile.h"

#include <filesystem>
#include <tuple>

extern "C" __declspec(dllexport) constinit const auto SKSEPlugin_Version = []() {
    SKSE::PluginVersionData data;
    data.PluginName("ScalerPhone");
    data.PluginVersion(ScalerPhone::version);
    data.UsesNoStructs(true);
    std::apply([&data](auto... versions) { data.CompatibleVersions({versions...}); }, ScalerPhone::advertisedVersions);
    return data;
}();

extern "C" __declspec(dllexport) bool SKSEPlugin_Query(const SKSE::QueryInterface* skse, SKSE::PluginInfo* info)
{
    if (!skse || !info) {
        return false;
    }
    info->infoVersion = SKSE::PluginInfo::kVersion;
    info->name = "ScalerPhone";
    info->version = ScalerPhone::version.pack();
    const auto* profile = ScalerPhone::FindRuntimeProfile(skse->RuntimeVersion());
    return !skse->IsEditor() && profile && skse->SKSEVersion() == profile->skse.pack();
}

extern "C" __declspec(dllexport) bool SKSEPlugin_Load(const SKSE::LoadInterface* skse)
{
    SKSE::PluginInfo info{};
    if (!SKSEPlugin_Query(skse, &info)) {
        return false;
    }
    try {
        const auto* profile = ScalerPhone::FindRuntimeProfile(skse->RuntimeVersion());
        if (!profile || !std::filesystem::is_regular_file(profile->addressLibrary)) {
            OutputDebugStringA("ScalerPhone: the runtime's Address Library file is missing.");
            return false;
        }
        ScalerPhone::PrepareRuntime(*profile);
        SKSE::Init(skse);
        return ScalerPhone::RegisterRuntime(*profile);
    } catch (const std::exception& error) {
        spdlog::error("ScalerPhone load rejected: {}", error.what());
        return false;
    }
}
