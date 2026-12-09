// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ScalerPhone
{
    enum class TextKey {
#define SCALER_TEXT(key, english) key,
#include "LocalizationKeys.inc"
#undef SCALER_TEXT
        count
    };

    std::string_view TextKeyName(TextKey key);
    std::string FormatLocalized(std::string_view pattern, std::initializer_list<std::string_view> args);
    std::string JsonString(std::string_view value);
    bool ValidLanguageId(std::string_view id);
    std::string_view MigrateLanguageId(std::string_view id);
#if defined(_WIN32)
    std::wstring Utf8ToWide(std::string_view value);
    std::string WideToUtf8(std::wstring_view value);
#endif

    class Language
    {
    public:
        using Strings = std::array<std::string, static_cast<std::size_t>(TextKey::count)>;

        Language(std::string id, std::string name, Strings strings);
        static const Language& BuiltInEnglish();

        const std::string& Id() const { return id_; }
        const std::string& Name() const { return name_; }
        const std::string& HudStringsJson() const { return hudJson_; }
        const std::string& Text(TextKey key) const { return strings_[static_cast<std::size_t>(key)]; }
        std::string Format(TextKey key, std::initializer_list<std::string_view> args) const
        {
            return FormatLocalized(Text(key), args);
        }

    private:
        std::string id_, name_;
        Strings strings_;
        std::string hudJson_;
    };

    // A catalog is a snapshot. Keep it alive while menus or queued frames refer to its languages.
    class LanguageCatalog
    {
    public:
        using Warning = std::function<void(const std::filesystem::path&, std::size_t, const char*)>;
        explicit LanguageCatalog(const std::filesystem::path& directory, const Warning& warn = {});
        const Language& Find(std::string_view id) const;
        std::span<const Language> Choices() const { return languages_; }

    private:
        std::vector<Language> languages_;
    };

    std::filesystem::path ResolveLanguageDirectory(std::span<const std::filesystem::path> candidates);
}
