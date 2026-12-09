// SPDX-License-Identifier: Apache-2.0
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>
#include <bcrypt.h>

#include "GtsScale.h"
#include "GTSScaleV1.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace ScalerPhone
{
    namespace
    {
        using GTSPluginAPI::APIResult;

        bool MainThread()
        {
            const auto* main = RE::Main::GetSingleton();
            return main && main->threadID == GetCurrentThreadId();
        }

        std::string ModuleSha256(HMODULE module)
        {
            std::wstring path(32768, L'\0');
            const auto capacity = static_cast<DWORD>(path.size());
            const auto length = GetModuleFileNameW(module, path.data(), capacity);
            if (!length || length >= capacity) return {};
            path.resize(length);
            std::ifstream file(std::filesystem::path(path), std::ios::binary | std::ios::ate);
            const auto size = file.tellg();
            if (size <= 0 || size > 32 * 1024 * 1024) return {};
            std::vector<UCHAR> image(static_cast<std::size_t>(size));
            file.seekg(0);
            if (!file.read(reinterpret_cast<char*>(image.data()), static_cast<std::streamsize>(image.size()))) return {};

            std::array<UCHAR, 32> digest{};
            BCRYPT_ALG_HANDLE algorithm{};
            if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return {};
            BCRYPT_HASH_HANDLE hash{};
            const bool hashed = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) == 0
                && BCryptHashData(hash, image.data(), static_cast<ULONG>(image.size()), 0) == 0
                && BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) == 0;
            if (hash) BCryptDestroyHash(hash);
            BCryptCloseAlgorithmProvider(algorithm, 0);
            if (!hashed) return {};
            constexpr auto hex = "0123456789abcdef";
            std::string sha256;
            sha256.reserve(2 * digest.size());
            for (const auto byte : digest) {
                sha256.push_back(hex[byte >> 4]);
                sha256.push_back(hex[byte & 0xF]);
            }
            return sha256;
        }
    }

    GtsRuntimeStatus GtsScaleBackend::Connect()
    {
        api_ = nullptr;
        cap_ = GtsCapSemantics::legacyConservative;
        const auto module = GetModuleHandleW(L"GtsPlugin.dll");
        GtsRuntimeStatus status{GtsAvailability::absent, module != nullptr, false};
        auto* data = MainThread() ? RE::TESDataHandler::GetSingleton() : nullptr;
        status.espLoaded = data && (data->LookupLoadedModByName("GTS.esp")
            || data->LookupLoadedLightModByName("GTS.esp") || data->LookupLoadedLightModByName("GTS.esl"));
        if (!status.espLoaded && !status.dllLoaded) return status;

        status.availability = GtsAvailability::incompatible;
        if (!status.espLoaded || !status.dllLoaded) {
            spdlog::warn("ScalerPhone cannot use GTS writes: missing or unsupported GTS components");
            return status;
        }
        const auto* version = std::bit_cast<const SKSE::PluginVersionData*>(GetProcAddress(module, "SKSEPlugin_Version"));
        using Request = void* (*)(GTSPluginAPI::InterfaceVersion);
        const auto request = std::bit_cast<Request>(GetProcAddress(module, "RequestPluginAPI"));
        if (version && version->dataVersion == 1 && request) {
            const auto modVersion = REL::Version::unpack(version->pluginVersion);
            if (modVersion[0] == 3 && modVersion[1] == 5) {
                api_ = static_cast<GTSPluginAPI::GTSPluginAPIV1*>(request(GTSPluginAPI::InterfaceVersion::V1));
            }
            // V1 negotiation establishes ABI compatibility. Overall cap also requires the
            // exact SKSE version and an allowlisted SHA-256 of the loaded module's DLL file.
            if (api_ && modVersion == REL::Version{3, 5, 5, 0}) {
                cap_ = GtsCapForBinary(true, ModuleSha256(module));
            }
        }
        if (!api_) {
            spdlog::warn("ScalerPhone cannot use GTS writes: compatible GTS 3.5.x V1 unavailable");
        }
        if (api_) status.availability = GtsAvailability::compatible;
        return status;
    }

    std::optional<float> GtsScaleBackend::PersonalLimit(RE::Actor& actor) const
    {
        float value{};
        if (!api_ || !MainThread() || !actor.Is3DLoaded() || actor.IsDead(false) || actor.IsDeleted() || actor.IsDisabled()
            || api_->GetMaxScale(&actor, value) != APIResult::kOk || !std::isfinite(value) || value <= 0) {
            return {};
        }
        return value;
    }

    std::optional<float> GtsScaleBackend::VisualScale(RE::Actor& actor) const
    {
        float value{};
        if (!api_ || !MainThread() || !actor.Is3DLoaded() || actor.IsDead(false) || actor.IsDeleted() || actor.IsDisabled()
            || api_->GetVisualScale(&actor, value) != APIResult::kOk || !std::isfinite(value) || value <= 0) {
            return {};
        }
        return value;
    }

    std::optional<GtsScaleSample> GtsScaleBackend::Read(RE::Actor& actor, NaturalBaseline baseline) const
    {
        const auto visual = VisualScale(actor);
        if (!visual) {
            return {};
        }
        GtsScaleSample sample;
        sample.visual = *visual;
        if (api_->GetTargetScale(&actor, sample.target) != APIResult::kOk
            || api_->GetMaxScale(&actor, sample.personalLimit) != APIResult::kOk
            || api_->GetNaturalScale(&actor, sample.naturalWithoutReference) != APIResult::kOk) {
            return {};
        }
        sample.currentReference = actor.GetReferenceRuntimeData().refScale / 100.0F;
        sample.baseline = baseline;
        sample.cap = cap_;
        return GtsEffectiveLimit(sample, {}) ? std::optional(sample) : std::nullopt;
    }

    GtsWriteResult GtsScaleBackend::Apply(RE::Actor& actor, const GtsScaleSample& before,
                                         const GtsMotion& motion, float command, bool canGrow, bool holdVisual) const
    {
        const auto current = Read(actor, {});
        if (!current || current->target != before.target || current->CurrentNatural() != before.CurrentNatural()
            || (holdVisual && current->visual != command)
            || !motion.CanWrite(*current, command, canGrow, holdVisual)) {
            return {};
        }
        return WriteTarget(actor, command);
    }

    GtsWriteResult GtsScaleBackend::ApplyReset(RE::Actor& actor, const GtsScaleSample& before,
                                              GtsMotion& motion, double seconds) const
    {
        return ApplyGtsReset(before, motion, seconds, [&] { return Read(actor, before.baseline); },
                             [&](float command) { return WriteTarget(actor, command); });
    }

    GtsWriteResult GtsScaleBackend::WriteTarget(RE::Actor& actor, float command) const
    {
        return SubmitGtsTarget(command, [&](float value) { return api_->SetTargetScale(&actor, value) == APIResult::kOk; },
            [&]() -> std::optional<float> {
                float target{};
                return api_->GetTargetScale(&actor, target) == APIResult::kOk ? std::optional(target) : std::nullopt;
            });
    }
}
