// SPDX-License-Identifier: Apache-2.0
#include "Settings.h"
#include "Localization.h"

#include <Windows.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <climits>
#include <format>
#include <fstream>
#include <iterator>
#include <mutex>
#include <type_traits>

namespace ScalerPhone
{
    namespace
    {
        constexpr auto playerComparisonKey = L"PlayerComparisonSilhouette";

        constexpr auto autoSaveKey = L"AutoSave";
        constexpr auto onlyFemaleGrowthKey = L"OnlyFemaleGrowth";
        constexpr auto minimumKey = L"Minimum";

        bool UsesTextBoolean(std::wstring_view key)
        {
            return key == playerComparisonKey || key == autoSaveKey || key == onlyFemaleGrowthKey;
        }

        template<class Config, class Visitor>
        void VisitSettings(Config& config, Visitor visit)
        {
            visit(L"Input", L"ToggleKey", config.toggle);
            visit(L"Input", L"BindKey", config.bind);
            visit(L"Input", L"ResetKey", config.reset);
            visit(L"Input", L"GrowKey", config.grow);
            visit(L"Input", L"ShrinkKey", config.shrink);
            visit(L"Input", L"StepDownKey", config.stepDown);
            visit(L"Input", L"StepUpKey", config.stepUp);
            visit(L"Input", L"Wheel", config.wheel);
            visit(L"Input", L"Arrows", config.arrows);
            visit(L"Input", L"RepeatDelay", config.delay);
            visit(L"Input", L"RepeatInterval", config.interval);
            visit(L"Scale", onlyFemaleGrowthKey, config.onlyFemaleGrowth);
            visit(L"Scale", L"ForceNativeSetScale", config.forceNative);
            visit(L"Scale", L"Mode", config.mode);
            visit(L"Scale", L"OverallOneReset", config.overallOneReset);
            visit(L"Scale", minimumKey, config.minimum);
            visit(L"Scale", L"Maximum", config.maximum);
            visit(L"Scale", L"UnitsPerSecond", config.rate);
            visit(L"Scale", L"DefaultStep", config.defaultStep);
            visit(L"Display", L"LengthUnit", config.lengthUnit);
            visit(L"Display", L"TimeFormat", config.timeFormat);
            visit(L"Display", L"AllowUnequippedHUD", config.allowUnequippedHUD);
            visit(L"Display", L"HUDScale", config.hudScale);
            visit(L"Display", playerComparisonKey, config.playerComparison);
            visit(L"Display", L"HUDCorner", config.hudCorner);
            visit(L"Display", L"MarginX", config.marginX);
            visit(L"Display", L"MarginY", config.marginY);
            visit(L"Display", L"DynamicScreen", config.dynamicScreen);
            visit(L"Display", L"DynamicScreenMaxHz", config.dynamicScreenMaxHz);
            visit(L"Diagnostics", L"Verbose", config.verbose);
            visit(L"Diagnostics", autoSaveKey, config.autoSave);
        }

        template<class T>
        bool Read(const std::filesystem::path& file, const wchar_t* section, const wchar_t* key, T& value, bool* present = nullptr)
        {
            wchar_t raw[96]{};
            constexpr auto absent = L"\x01";
            const auto length = GetPrivateProfileStringW(section, key, absent, raw,
                static_cast<DWORD>(std::size(raw)), file.c_str());
            const bool found = length != 1 || raw[0] != absent[0];
            if (present) *present = found;
            if (!found) return true;
            if (length >= std::size(raw) - 1 || std::any_of(raw, raw + length, [](wchar_t c) { return c > 127; })) {
                return false;
            }
            if constexpr (std::is_same_v<T, bool>) {
                if (_wcsicmp(raw, L"true") == 0 || _wcsicmp(raw, L"false") == 0) {
                    value = _wcsicmp(raw, L"true") == 0;
                    return true;
                }
            }
            char ascii[std::size(raw)]{};
            std::transform(raw, raw + length, ascii, [](wchar_t c) { return static_cast<char>(c); });
            std::conditional_t<std::is_same_v<T, bool> || std::is_enum_v<T>, int, T> parsed{};
            const auto [end, error] = std::from_chars(ascii, ascii + length, parsed);
            if (end != ascii + length || error != std::errc{} || (std::is_same_v<T, bool> && parsed != 0 && parsed != 1)) {
                return false;
            }
            value = static_cast<T>(parsed);
            return true;
        }

        bool ReadLanguageId(const std::filesystem::path& file, std::string& value, bool& present, bool& numeric)
        {
            wchar_t raw[1024]{};
            const auto length = GetPrivateProfileStringW(L"Display", L"Language", L"\x01", raw,
                static_cast<DWORD>(std::size(raw)), file.c_str());
            present = length != 1 || raw[0] != L'\x01';
            if (!present) return true;
            if (length >= std::size(raw) - 1) return false;
            const auto utf8 = WideToUtf8({raw, length});
            const auto id = MigrateLanguageId(utf8);
            if (!ValidLanguageId(id)) return false;
            numeric = id != utf8;
            value = id;
            return true;
        }

        // The profile API can write Unicode only to a file with a UTF-16LE BOM.
        // Upgrade the staged copy when needed, preserving the existing ANSI text and comments.
        bool EnableUnicodeConfig(const std::filesystem::path& file)
        {
            std::ifstream input(file, std::ios::binary | std::ios::ate);
            const std::streamoff size = input.tellg();
            if (size < 0 || size > INT_MAX) return false;
            std::string bytes(static_cast<std::size_t>(size), '\0');
            if (!input.seekg(0) || !input.read(bytes.data(), size)) return false;
            input.close();
            if (bytes.starts_with("\xff\xfe")) return true;
            std::wstring contents(1, L'\ufeff');
            if (!bytes.empty()) {
                const auto count = MultiByteToWideChar(CP_ACP, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
                if (!count) return false;
                contents.resize(1 + static_cast<std::size_t>(count));
                if (!MultiByteToWideChar(CP_ACP, 0, bytes.data(), static_cast<int>(bytes.size()), contents.data() + 1, count)) return false;
            }
            std::ofstream output(file, std::ios::binary | std::ios::trunc);
            output.write(reinterpret_cast<const char*>(contents.data()), static_cast<std::streamsize>(contents.size() * sizeof(wchar_t)));
            output.close();
            return !!output;
        }

        constexpr int fileVersion = 2;
        using Path = std::filesystem::path;
        constexpr auto userName = L"ScalerPhone.ini";
        constexpr auto templateName = L"ScalerPhone.defaults.ini";

        Path ModulePath(HMODULE module)
        {
            wchar_t path[32768]{};
            const auto size = static_cast<DWORD>(std::size(path));
            const auto length = GetModuleFileNameW(module, path, size);
            return length && length < size ? Path(std::wstring_view(path, length)) : Path{};
        }

        Path OpenedPath(const Path& file)
        {
            const auto handle = CreateFileW(file.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE) return {};
            wchar_t path[32768]{};
            const auto size = static_cast<DWORD>(std::size(path));
            const auto length = GetFinalPathNameByHandleW(handle, path, size, FILE_NAME_OPENED | VOLUME_NAME_DOS);
            CloseHandle(handle);
            if (!length || length >= size) return {};
            std::wstring resolved(path, length);
            if (resolved.starts_with(L"\\\\?\\UNC\\")) resolved.replace(0, 8, L"\\\\");
            else if (resolved.starts_with(L"\\\\?\\")) resolved.erase(0, 4);
            return Path(resolved);
        }

        bool IsFile(const Path& path)
        {
            std::error_code error;
            return !path.empty() && std::filesystem::is_regular_file(path, error);
        }

        // Strict reads reject malformed templates and confirm that every setting made it to the staging file.
        enum class SettingsRead { user, legacy, defaults, staging };

        std::optional<Settings> ParseSettings(const Path& file, SettingsRead kind, bool* hasPersisted = nullptr)
        {
            const bool complete = kind == SettingsRead::staging;
            const bool strict = kind == SettingsRead::defaults || complete;
            Settings config;
            int schema{};
            bool hasSchema{};
            const bool validSchema = Read(file, L"Config", L"Version", schema, &hasSchema);
            if (validSchema && schema > fileVersion) {
                spdlog::warn("ScalerPhone configuration has an unsupported schema");
                return std::nullopt;
            }
            bool malformed = !validSchema || schema < 0 || (complete && schema != fileVersion);
            bool anyKnown = hasSchema && validSchema && schema > 0;
            const auto readLegacy = [&](const wchar_t* section, const wchar_t* key, bool& value) {
                bool present{};
                const bool valid = Read(file, section, key, value, &present);
                anyKnown |= present && valid;
                return present && valid;
            };
            bool legacyEnglish{};
            const bool hasLegacyEnglish = readLegacy(L"Display", L"English", legacyEnglish);
            if (hasLegacyEnglish) {
                config.language = legacyEnglish ? "en" : "zh-CN";
            }
            bool hasLanguage{}, numericLanguage{};
            const bool validLanguage = ReadLanguageId(file, config.language, hasLanguage, numericLanguage);
            anyKnown |= hasLanguage && validLanguage;
            malformed |= !validLanguage || (complete && !hasLanguage);
            if (!validLanguage && !strict) spdlog::warn("Invalid ScalerPhone.ini Language ID; using the available default");

            bool legacyInstant{}, legacyDeferred{};
            const bool hasLegacyInstant = readLegacy(L"Scale", L"Immediate", legacyInstant);
            const bool hasLegacyDeferred = readLegacy(L"Scale", L"DeferredScale", legacyDeferred);
            // Old and current INIs can both have schema 2. The source path and
            // old keys identify which defaults apply to omitted scale settings.
            const bool legacyScaleDefaults = kind == SettingsRead::legacy || (kind == SettingsRead::user
                && ((validSchema && schema == 1) || numericLanguage || (!hasLanguage && hasLegacyEnglish)
                    || hasLegacyInstant || hasLegacyDeferred));
            if (legacyDeferred) config.mode = ScaleMode::delayed;
            else if (legacyInstant) config.mode = ScaleMode::immediate;
            else if (legacyScaleDefaults || hasLegacyInstant || hasLegacyDeferred) config.mode = ScaleMode::smooth;

            bool onlyFemaleGrowthPresent{};
            VisitSettings(config, [&](const wchar_t* section, const wchar_t* key, auto& value) {
                bool found{};
                const bool valid = Read(file, section, key, value, &found);
                if (!found && legacyScaleDefaults && key == minimumKey) config.minimum = 0.01;
                anyKnown |= found && valid;
                malformed |= !valid || (complete && !found);
                if (std::wstring_view(key) == onlyFemaleGrowthKey) onlyFemaleGrowthPresent = found;
                if (!valid && !strict) {
                    const std::wstring_view name(key);
                    std::string ascii;
                    std::transform(name.begin(), name.end(), std::back_inserter(ascii), [](wchar_t c) { return static_cast<char>(c); });
                    spdlog::warn("Invalid ScalerPhone.ini value for {}; using its default", ascii);
                }
            });
            if (!onlyFemaleGrowthPresent) {
                bool legacyAllowAllGrowth{};
                if (readLegacy(L"Scale", L"AllowAllGrowth", legacyAllowAllGrowth)) {
                    config.onlyFemaleGrowth = !legacyAllowAllGrowth;
                }
            }
            if (kind != SettingsRead::user && !anyKnown) return std::nullopt;
            const auto issue = ValidateSettings(config);
            if (hasPersisted) *hasPersisted = anyKnown && !malformed && issue == SettingsError::none;
            if (strict) {
                if (malformed || issue != SettingsError::none) return std::nullopt;
            } else if (issue != SettingsError::none) {
                spdlog::warn("Invalid ScalerPhone.ini settings; using safe values for invalid or conflicting fields");
                return RepairSettings(config);
            }
            return config;
        }

        Path StageFile(const Path& file)
        {
            static std::atomic<unsigned> sequence{};
            const auto name = std::format(L".scalerphone-{}-{}-{}.tmp", GetCurrentProcessId(), GetTickCount64(), ++sequence);
            auto temporary = file.parent_path() / name;
            const auto handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE) return {};
            CloseHandle(handle);
            return temporary;
        }

        bool Flush(const Path& file)
        {
            const auto handle = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE) return false;
            const bool flushed = FlushFileBuffers(handle);
            CloseHandle(handle);
            return flushed;
        }

        bool Publish(const Path& temporary, const Path& file, bool exists)
        {
            // A same-volume rename publishes the flushed, verified staging file in one operation.
            // Without COPY_ALLOWED, Windows cannot fall back to copying over the existing INI.
            const DWORD flags = MOVEFILE_WRITE_THROUGH | (exists ? MOVEFILE_REPLACE_EXISTING : 0);
            if (MoveFileExW(temporary.c_str(), file.c_str(), flags)) return true;
            const auto error = GetLastError();
            if (error != ERROR_ACCESS_DENIED && error != ERROR_NOT_SAME_DEVICE && error != ERROR_FILE_NOT_FOUND
                && error != ERROR_PATH_NOT_FOUND && error != ERROR_NOT_SUPPORTED && error != ERROR_INVALID_FUNCTION) {
                return false;
            }
            // USVFS can reject a rename between virtual names even when both open handles
            // resolve to the same real output directory. Retry against those exact files.
            // If that cannot be proven, leave the existing INI intact and report failure.
            if (!exists) return false;
            const auto staged = OpenedPath(temporary);
            const auto current = OpenedPath(file);
            return !staged.empty() && !current.empty() && current != file && staged != temporary
                && staged.parent_path() == current.parent_path() && current.filename() == file.filename()
                && MoveFileExW(staged.c_str(), current.c_str(), flags);
        }
    }

    SettingsPaths MakeSettingsPaths(const std::filesystem::path& gameRoot,
                                   const std::filesystem::path& moduleDirectory,
                                   const std::filesystem::path& documentsIni)
    {
        SettingsPaths paths;
        paths.languages[0] = L"Data/ScalerPhone/Languages";
        if (!gameRoot.empty()) {
            const auto data = gameRoot / L"Data";
            const auto plugins = data / L"SKSE/Plugins";
            paths.user = plugins / L"ScalerPhone" / userName;
            paths.legacy[0] = plugins / userName;
            paths.defaults[0] = data / templateName;
            paths.languages[1] = data / L"ScalerPhone/Languages";
        }
        if (!moduleDirectory.empty()) {
            paths.legacy[1] = moduleDirectory / userName;
            paths.defaults[1] = (moduleDirectory / L"../.." / templateName).lexically_normal();
            paths.languages[2] = (moduleDirectory / L"../../ScalerPhone/Languages").lexically_normal();
        }
        paths.legacy[2] = documentsIni;
        return paths;
    }

    SettingsPaths ResolveSettingsPaths(const void* address, const std::filesystem::path& documentsIni)
    {
        auto gameRoot = ModulePath(nullptr).parent_path();
        if (gameRoot.empty()) {
            std::error_code error;
            gameRoot = std::filesystem::current_path(error);
        }
        HMODULE module{};
        Path moduleDirectory;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              static_cast<const wchar_t*>(address), &module)) {
            const auto reported = ModulePath(module);
            const auto physical = OpenedPath(reported);
            moduleDirectory = (physical.empty() ? reported : physical).parent_path();
        }
        return MakeSettingsPaths(gameRoot, moduleDirectory, documentsIni);
    }

    Settings ReadSettingsFile(const std::filesystem::path& file)
    {
        return ParseSettings(file, SettingsRead::user).value_or(Settings{});
    }

    Settings ReadDefaultSettings(const SettingsPaths& paths)
    {
        for (const auto& path : paths.defaults) {
            if (IsFile(path)) {
                if (const auto config = ParseSettings(path, SettingsRead::defaults)) return *config;
                spdlog::warn("Invalid ScalerPhone.defaults.ini; falling back to safe defaults");
            }
        }
        return {};
    }

    Settings ReadOrCreateSettings(const SettingsPaths& paths, bool* hasPersisted)
    {
        if (hasPersisted) *hasPersisted = false;
        if (paths.user.empty()) return ReadDefaultSettings(paths);
        std::error_code error;
        if (std::filesystem::exists(paths.user, error) || error) {
            return ParseSettings(paths.user, SettingsRead::user, hasPersisted).value_or(Settings{});
        }
        std::optional<Settings> migrated;
        for (const auto& legacy : paths.legacy) {
            if (IsFile(legacy)) {
                migrated = ParseSettings(legacy, SettingsRead::legacy);
                if (migrated) break;
            }
        }
        const auto initial = migrated ? *migrated : ReadDefaultSettings(paths);
        const bool verified = SaveSettingsFile(paths.user, initial);
        if (hasPersisted) *hasPersisted = verified;
        if (!verified) {
            spdlog::warn("Could not initialize ScalerPhone.ini; using the available settings this session");
        }
        return initial;
    }

    bool SaveSettingsFile(const std::filesystem::path& file, const Settings& config)
    {
        static std::mutex writeMutex;
        const std::scoped_lock lock(writeMutex);
        if (file.empty() || _wcsicmp(file.filename().c_str(), templateName) == 0
            || ValidateSettings(config) != SettingsError::none) {
            return false;
        }
        const auto attributes = GetFileAttributesW(file.c_str());
        const bool exists = attributes != INVALID_FILE_ATTRIBUTES;
        if (exists) {
            int oldSchema{};
            if ((attributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY))
                || (Read(file, L"Config", L"Version", oldSchema) && oldSchema > fileVersion)) {
                return false;
            }
        } else {
            const auto error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return false;
        }
        std::error_code error;
        if (!file.parent_path().empty()) std::filesystem::create_directories(file.parent_path(), error);
        if (error) return false;

        const auto temporary = StageFile(file);
        if (temporary.empty()) return false;
        bool ok = !exists || CopyFileW(file.c_str(), temporary.c_str(), FALSE);
        if (ok && std::ranges::any_of(config.language, [](unsigned char ch) { return ch >= 0x80; })) {
            ok = EnableUnicodeConfig(temporary);
        }
        const auto language = Utf8ToWide(config.language);
        ok = ok && WritePrivateProfileStringW(L"Display", L"Language", language.c_str(), temporary.c_str());
        const auto version = std::to_wstring(fileVersion);
        ok = ok && WritePrivateProfileStringW(L"Config", L"Version", version.c_str(), temporary.c_str());
        VisitSettings(config, [&](const wchar_t* section, const wchar_t* key, const auto& value) {
            if (ok) {
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, bool>) {
                    if (UsesTextBoolean(key)) {
                        ok = WritePrivateProfileStringW(section, key, value ? L"true" : L"false", temporary.c_str());
                        return;
                    }
                }
                const auto number = [&] {
                    if constexpr (std::is_enum_v<std::decay_t<decltype(value)>>) return static_cast<int>(value);
                    else return +value;
                }();
                const auto text = std::format(L"{}", number);
                ok = WritePrivateProfileStringW(section, key, text.c_str(), temporary.c_str());
            }
        });
        // The profile API returns zero when the null-argument cache flush completes.
        WritePrivateProfileStringW(nullptr, nullptr, nullptr, temporary.c_str());
        ok = ok && Flush(temporary) && ParseSettings(temporary, SettingsRead::staging) == config;
        ok = ok && Publish(temporary, file, exists);
        if (!ok) {
            DeleteFileW(temporary.c_str());
        } else {
            WritePrivateProfileStringW(nullptr, nullptr, nullptr, file.c_str());
        }
        return ok;
    }
}
