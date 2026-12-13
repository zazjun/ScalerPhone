// SPDX-License-Identifier: Apache-2.0
#include "Localization.h"

#if defined(_WIN32)
#include <Windows.h>
#endif

#include <algorithm>
#include <charconv>
#include <climits>
#include <fstream>
#include <optional>
#include <utility>

namespace ScalerPhone
{
    namespace
    {
        constexpr std::string_view keys[]{
#define SCALER_TEXT(key, english) #key,
#include "LocalizationKeys.inc"
#undef SCALER_TEXT
        };
        constexpr std::string_view defaults[]{
#define SCALER_TEXT(key, english) english,
#include "LocalizationKeys.inc"
#undef SCALER_TEXT
        };
        static_assert(std::size(keys) == static_cast<std::size_t>(TextKey::count));

        char LowerAscii(char ch)
        {
            return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
        }

        bool SameId(std::string_view a, std::string_view b)
        {
#if defined(_WIN32)
            const auto nonAscii = [](unsigned char ch) { return ch >= 0x80; };
            if (std::ranges::any_of(a, nonAscii) || std::ranges::any_of(b, nonAscii)) {
                const auto wideA = Utf8ToWide(a);
                const auto wideB = Utf8ToWide(b);
                return CompareStringOrdinal(wideA.c_str(), -1, wideB.c_str(), -1, TRUE) == CSTR_EQUAL;
            }
#endif
            return std::ranges::equal(a, b, {}, LowerAscii, LowerAscii);
        }

        bool ValidUtf8(std::string_view input)
        {
            for (std::size_t i = 0; i < input.size();) {
                const auto first = static_cast<unsigned char>(input[i++]);
                if (first < 0x80) {
                    if (first < 0x20 && first != '\t' && first != '\r' && first != '\n') return false;
                    continue;
                }
                if (first < 0xc2 || first > 0xf4) return false;
                const int tails = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
                if (input.size() - i < static_cast<std::size_t>(tails)) return false;
                const auto second = static_cast<unsigned char>(input[i]);
                if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
                    (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) return false;
                for (int tail = 0; tail < tails; ++tail) {
                    if ((static_cast<unsigned char>(input[i++]) & 0xc0) != 0x80) return false;
                }
            }
            return true;
        }

        std::string_view Trim(std::string_view value)
        {
            const auto start = value.find_first_not_of(" \t");
            if (start == std::string_view::npos) return {};
            return value.substr(start, value.find_last_not_of(" \t") - start + 1);
        }

        Language::Strings EnglishDefaults()
        {
            Language::Strings values;
            std::ranges::copy(defaults, values.begin());
            return values;
        }

        struct ParsedLanguage
        {
            std::string id, name;
            std::array<std::optional<std::string>, std::size(keys)> strings;
        };

        std::optional<ParsedLanguage> ReadLanguage(const std::filesystem::path& file, std::string id,
            const LanguageCatalog::Warning& warn)
        {
            std::size_t lineNumber = 0;
            const auto invalid = [&](const char* reason) -> std::optional<ParsedLanguage> {
                if (warn) warn(file, lineNumber, reason);
                return std::nullopt;
            };
            // Read a bounded file in binary mode so Windows never interprets its encoding or newlines.
            constexpr std::size_t maxBytes = 1u << 20;
            std::ifstream stream(file, std::ios::binary | std::ios::ate);
            const std::streamoff size = stream.tellg();
            if (size < 0 || size > static_cast<std::streamoff>(maxBytes)) return invalid("unreadable or oversized language file");
            std::string bytes(static_cast<std::size_t>(size), '\0');
            if (!stream.seekg(0) || !stream.read(bytes.data(), size)) return invalid("could not read language file");
            std::string_view remaining(bytes);
            if (remaining.starts_with("\xef\xbb\xbf")) remaining.remove_prefix(3);
            if (!ValidUtf8(remaining)) return invalid("invalid UTF-8 or control character");

            ParsedLanguage language;
            language.id = std::move(id);
            enum class Section { none, metadata, strings, other };
            Section section = Section::none;
            bool hasName = false, hasStrings = false;
            while (!remaining.empty()) {
                ++lineNumber;
                const auto end = remaining.find('\n');
                auto line = remaining.substr(0, end);
                if (line.ends_with('\r')) line.remove_suffix(1);
                remaining.remove_prefix(end == std::string_view::npos ? remaining.size() : end + 1);
                if (line.find('\r') != std::string_view::npos) return invalid("unexpected carriage return");
                const auto content = Trim(line);
                if (content.empty() || content.starts_with(';') || content.starts_with('#')) continue;
                if (content.starts_with('[')) {
                    if (content.size() < 3 || !content.ends_with(']')) return invalid("malformed section header");
                    const auto name = Trim(content.substr(1, content.size() - 2));
                    if (name.empty() || name.find_first_of("[]") != std::string_view::npos) {
                        return invalid("malformed section header");
                    }
                    section = name == "Language" ? Section::metadata : name == "Strings" ? Section::strings : Section::other;
                    hasStrings |= section == Section::strings;
                    continue;
                }
                const auto equal = line.find('=');
                const auto key = Trim(line.substr(0, equal));
                if (section == Section::none || equal == std::string_view::npos ||
                    key.empty() || key.find_first_of(" \t[]") != std::string_view::npos) return invalid("malformed key/value line");
                const auto value = line.substr(equal + 1);
                if (value.size() > 16384) return invalid("language value exceeds 16 KiB");
                if (section == Section::metadata && key == "Name") {
                    if (!hasName) language.name = Trim(value);
                    else if (warn) warn(file, lineNumber, "duplicate Name (first value kept)");
                    hasName = true;
                } else if (section == Section::strings) {
                    const auto found = std::ranges::find(keys, key);
                    if (found == std::end(keys)) {
                        if (warn) warn(file, lineNumber, "unknown string key");
                        continue;
                    }
                    auto& slot = language.strings[found - std::begin(keys)];
                    if (!slot) slot = value;
                    else if (warn) warn(file, lineNumber, "duplicate string key (first value kept)");
                }
            }
            if (language.name.empty() || !hasStrings) return invalid("missing [Language] Name or [Strings]");
            return language;
        }

        void Overlay(Language::Strings& strings, const ParsedLanguage& language)
        {
            for (std::size_t i = 0; i < strings.size(); ++i) {
                if (language.strings[i]) strings[i] = *language.strings[i];
            }
        }

        std::string PathUtf8(const std::filesystem::path& value)
        {
            const auto utf8 = value.u8string();
            return {reinterpret_cast<const char*>(utf8.data()), utf8.size()};
        }
    }

    std::string_view TextKeyName(TextKey key) { return keys[static_cast<std::size_t>(key)]; }

    bool ValidLanguageId(std::string_view id)
    {
        return !id.empty() && id.size() <= 1020 && Trim(id) == id && id != "." && id != ".." &&
            id != "0" && id != "1" && id.find_first_of("\t\r\n<>:\"/\\|?*='") == std::string_view::npos && ValidUtf8(id);
    }

    std::string_view MigrateLanguageId(std::string_view id)
    {
        if (id == "0") return "zh-CN";
        if (id == "1") return "en";
        return id;
    }

#if defined(_WIN32)
    std::wstring Utf8ToWide(std::string_view value)
    {
        if (value.empty() || value.size() > INT_MAX) return {};
        const int bytes = static_cast<int>(value.size());
        const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), bytes, nullptr, 0);
        std::wstring result(size, L'\0');
        if (size) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), bytes, result.data(), size);
        return result;
    }

    std::string WideToUtf8(std::wstring_view value)
    {
        if (value.empty() || value.size() > INT_MAX) return {};
        const int units = static_cast<int>(value.size());
        const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), units, nullptr, 0, nullptr, nullptr);
        std::string result(size, '\0');
        if (size) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), units, result.data(), size, nullptr, nullptr);
        return result;
    }
#endif

    std::string FormatLocalized(std::string_view pattern, std::initializer_list<std::string_view> args)
    {
        constexpr std::size_t limit = 16384;
        std::string result;
        result.reserve(std::min(pattern.size(), limit));
        const auto append = [&](std::string_view value) {
            auto count = std::min(value.size(), limit - result.size());
            if (count < value.size()) {
                while (count > 0 && (static_cast<unsigned char>(value[count]) & 0xc0) == 0x80) --count;
                result += value.substr(0, count);
                return false;
            }
            result += value;
            return true;
        };
        while (!pattern.empty() && result.size() < limit) {
            const auto start = pattern.find('{');
            if (!append(pattern.substr(0, start))) break;
            if (start == std::string_view::npos) break;
            pattern.remove_prefix(start);
            const auto end = pattern.find_first_of("{}\n", 1);
            if (end != std::string_view::npos && pattern[end] == '}' && end > 1) {
                unsigned index{};
                const auto [last, error] = std::from_chars(pattern.data() + 1, pattern.data() + end, index);
                if (error == std::errc{} && last == pattern.data() + end && index < args.size()) {
                    if (!append(args.begin()[index])) break;
                    pattern.remove_prefix(end + 1);
                    continue;
                }
            }
            result += '{';
            pattern.remove_prefix(1);
        }
        return result;
    }

    std::string JsonString(std::string_view value)
    {
        constexpr char hex[] = "0123456789abcdef";
        std::string result = "\"";
        for (const unsigned char ch : value) {
            if (ch == '\\' || ch == '"') {
                result += '\\';
                result += static_cast<char>(ch);
            } else if (ch < 0x20 || ch == '<' || ch == '>' || ch == '&' || ch == '\'' || ch == '\x60') {
                result += "\\u00";
                result += hex[ch >> 4];
                result += hex[ch & 15];
            } else {
                result += static_cast<char>(ch);
            }
        }
        return result + '"';
    }

    Language::Language(std::string id, std::string name, Strings strings)
        : id_(std::move(id)), name_(std::move(name)), strings_(std::move(strings))
    {
        hudJson_ = "{";
        for (std::size_t i = 0; i < strings_.size(); ++i) {
            if (!keys[i].starts_with("hud_")) continue;
            if (hudJson_.size() > 1) hudJson_ += ',';
            hudJson_ += JsonString(keys[i]) + ':' + JsonString(strings_[i]);
        }
        hudJson_ += '}';
    }

    const Language& Language::BuiltInEnglish()
    {
        static const Language fallback("en", "English", EnglishDefaults());
        return fallback;
    }

    LanguageCatalog::LanguageCatalog(const std::filesystem::path& directory, const Warning& warn)
    {
        std::vector<std::filesystem::path> files;
        std::error_code error;
        if (!directory.empty()) {
            for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error)) {
                std::error_code fileError;
                if (it->is_regular_file(fileError)) files.push_back(it->path());
                else if (fileError && warn) warn(it->path(), 0, "could not inspect language file");
            }
            if (error && warn) warn(directory, 0, "could not enumerate language directory");
        }
        std::ranges::sort(files);

        std::vector<ParsedLanguage> parsed;
        for (const auto& file : files) {
            try {
                if (!SameId(PathUtf8(file.extension()), ".ini")) continue;
                auto id = PathUtf8(file.stem());
                if (!ValidLanguageId(id)) {
                    if (warn) warn(file, 0, "invalid language filename");
                    continue;
                }
                if (std::ranges::any_of(parsed, [&](const auto& item) { return SameId(item.id, id); })) {
                    if (warn) warn(file, 0, "duplicate language ID (first valid file kept)");
                    continue;
                }
                if (auto language = ReadLanguage(file, std::move(id), warn)) parsed.push_back(std::move(*language));
            } catch (const std::filesystem::filesystem_error&) {
                if (warn) warn(file, 0, "unreadable language filename or file");
            }
        }
        auto english = EnglishDefaults();
        const auto en = std::ranges::find_if(parsed, [](const auto& item) { return SameId(item.id, "en"); });
        if (en != parsed.end()) Overlay(english, *en);
        languages_.emplace_back(en == parsed.end() ? "en" : en->id, en == parsed.end() ? "English" : en->name, english);
        for (const auto& item : parsed) {
            if (&item == (en == parsed.end() ? nullptr : &*en)) continue;
            auto translated = english;
            Overlay(translated, item);
            languages_.emplace_back(item.id, item.name, std::move(translated));
        }
    }

    const Language& LanguageCatalog::Find(std::string_view id) const
    {
        const auto match = std::ranges::find_if(languages_, [&](const auto& language) { return SameId(id, language.Id()); });
        return match == languages_.end() ? languages_.front() : *match;
    }

    std::filesystem::path ResolveLanguageDirectory(std::span<const std::filesystem::path> candidates)
    {
        for (const auto& path : candidates) {
            std::error_code error;
            if (!path.empty() && std::filesystem::is_directory(path, error)) return path;
        }
        return {};
    }
}
