// SPDX-License-Identifier: Apache-2.0
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>
#include <ShlObj.h>
#include <cstdio>

#include "AddressGuard.h"
#include "RuntimeLifecycle.h"
#include "RuntimeProfile.h"
#include "StartupLog.h"

#include <filesystem>
#include <fstream>
#include <tuple>
#include <vector>

namespace
{
    // Before SKSE::Init there is no trusted game ABI, logger or relocation table.
    // Never create a directory, touch the main log or change a rejection on I/O failure.
    bool Reject(const SKSE::QueryInterface* input, const char* stage, const char* reason) noexcept
    {
        const auto game = input ? input->RuntimeVersion() : REL::Version{};
        const auto skse = REL::Version::unpack(input ? input->SKSEVersion() : 0);
        const auto plugin = ScalerPhone::version;
        SYSTEMTIME now{};
        GetSystemTime(&now);
        char line[512]{};
        const int n = std::snprintf(line, sizeof(line),
            "%04d-%02d-%02dT%02d:%02d:%02dZ ScalerPhone %d.%d.%d game=%d.%d.%d.%d SKSE=%d.%d.%d.%d stage=%s reason=%s\n",
            now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond,
            plugin[0], plugin[1], plugin[2], game[0], game[1], game[2], game[3],
            skse[0], skse[1], skse[2], skse[3], stage, reason);
        if (n <= 0 || n >= static_cast<int>(sizeof(line))) return false;
        OutputDebugStringA(line);
        try {
            wchar_t path[4096]{};
            auto count = GetEnvironmentVariableW(L"SCALERPHONE_LOG_DIR", path, 4096);
            if (!count) count = GetEnvironmentVariableW(L"SCALERPHONE_M2_LOG_DIR", path, 4096);
            std::filesystem::path directory;
            if (count && count < 4096) directory = ScalerPhone::SelectStartupLogDirectory(path, {});
            if (directory.empty()) {
                // Offline export tests must not append to a live user's game logs.
                count = GetModuleFileNameW(nullptr, path, 4096);
                if (!count || count >= 4096 || _wcsicmp(std::filesystem::path(path).filename().c_str(), L"SkyrimSE.exe"))
                    return false;
                if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL | CSIDL_FLAG_DONT_VERIFY,
                                             nullptr, SHGFP_TYPE_CURRENT, path))) return false;
                directory = std::filesystem::path(path) / L"My Games/Skyrim Special Edition/SKSE";
            }
            if (!directory.is_absolute()) return false;
            std::ofstream(directory / L"ScalerPhone-startup.log", std::ios::app) << line;
        } catch (const std::exception&) {
            // The debugger still receives the original rejection above.
        }
        return false;
    }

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
        return Reject(skse, "Query", "missing SKSE interface or plugin info");
    }
    info->infoVersion = SKSE::PluginInfo::kVersion;
    info->name = "ScalerPhone";
    info->version = ScalerPhone::version.pack();
    const auto game = skse->RuntimeVersion();
    const auto loader = REL::Version::unpack(skse->SKSEVersion());
    if (skse->IsEditor()) return Reject(skse, "Query", "editor not supported");
    if (!ScalerPhone::FindRuntimeProfile(game))
        return Reject(skse, "Query", "requires Steam Skyrim SE 1.5.97 or AE 1.6.1170");
    if (ScalerPhone::AcceptsSKSE(game, loader)) return true;
    if (game == REL::Version{1, 6, 1170, 0} && loader == REL::Version{2, 2, 7, 0})
        return Reject(skse, "Query", "2.2.7 CommonLib loader conflict; update SKSE to 2.2.8 for the same game");
    return Reject(skse, "Query", game[1] == 5 ? "requires SKSE 2.0.18/2.0.19/2.0.20 for SE 1.5.97"
                                             : "requires SKSE 2.2.6 or 2.2.8 for AE 1.6.1170");
}

extern "C" __declspec(dllexport) bool SKSEPlugin_Load(const SKSE::LoadInterface* skse)
{
    SKSE::PluginInfo info{};
    if (!SKSEPlugin_Query(skse, &info)) {
        return false;
    }
    const char* stage = "Load/AddressLibrary";
    try {
        const auto* profile = ScalerPhone::FindRuntimeProfile(skse->RuntimeVersion());
        if (!profile || !std::filesystem::is_regular_file(profile->addressLibrary)) {
            return Reject(skse, stage, "required Address Library file missing");
        }
        if (!AddressLibraryStructureValid(*profile)) {
            return Reject(skse, stage, "Address Library format invalid or unreadable");
        }
        stage = "Load/PrepareRuntime";
        ScalerPhone::PrepareRuntime(*profile, skse->SKSEVersion());
        stage = "Load/SKSE::Init";
        SKSE::Init(skse);
        stage = "Load/RegisterRuntime";
        return ScalerPhone::RegisterRuntime(*profile) || Reject(skse, stage, "SKSE message registration failed");
    } catch (const std::exception& error) {
        Reject(skse, stage, "initialization exception");
        spdlog::error("ScalerPhone load rejected at {}: {}", stage, error.what());
        return false;
    }
}
