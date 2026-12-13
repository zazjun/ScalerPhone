// SPDX-License-Identifier: Apache-2.0
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>

#include "AddressGuard.h"
#include "RuntimeLifecycle.h"
#include "RuntimeProfile.h"

#include <filesystem>
#include <fstream>
#include <tuple>
#include <vector>

namespace
{
    bool AddressLibraryStructureValid(const ScalerPhone::RuntimeProfile& profile)
    {
        std::error_code error;
        const auto size = std::filesystem::file_size(profile.addressLibrary, error);
        if (error || size < 33 || size > 64u * 1024 * 1024) return false;
        std::ifstream file(profile.addressLibrary, std::ios::binary);
        if (!file) return false;
        std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
        if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) return false;
        const auto& game = profile.game;
        return ScalerPhone::AddressLibraryStructureOkay(bytes,
            game[1] == 5 ? 1u : 2u, {game[0], game[1], game[2], game[3]});
    }
}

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
        if (!AddressLibraryStructureValid(*profile)) {
            OutputDebugStringA("ScalerPhone: Address Library format is invalid or unreadable.");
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
