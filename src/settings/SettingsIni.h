// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <Windows.h>
#include <filesystem>
#include <algorithm>
#include <fstream>
#include <optional>
#include <string>
#include <vector>
#include <cstring>

namespace ScalerPhone {
    // ScalerPhone owns this small INI. Do not use profile APIs: their process
    // cache may acknowledge a staged write without changing the backing file.
    class SettingsIni {
        enum class Encoding { ansi, utf8, wide };
        Encoding encoding = Encoding::ansi;
        std::vector<std::wstring> lines;
        bool crlf = true;

        static std::wstring_view trim(std::wstring_view s) {
            const auto a = s.find_first_not_of(L" \t\r");
            if (a == s.npos) return {};
            return s.substr(a, s.find_last_not_of(L" \t\r") - a + 1);
        }
        static bool equal(std::wstring_view a, std::wstring_view b) {
            return a.size() == b.size() && (a.empty() || !_wcsnicmp(a.data(), b.data(), a.size()));
        }
        size_t locate(std::wstring_view section, std::wstring_view key, size_t& insert) const {
            bool in = false;
            insert = SIZE_MAX;
            for (size_t i = 0; i < lines.size(); ++i) {
                auto s = trim(lines[i]);
                if (s.size() >= 2 && s.front() == L'[' && s.back() == L']') {
                    if (in) break;
                    in = equal(trim(s.substr(1, s.size()-2)), section);
                    if (in) insert = i+1;
                } else if (in) {
                    insert = i+1;
                    const auto pos = s.find(L'=');
                    if (pos != s.npos && equal(trim(s.substr(0,pos)),key)) return i;
                }
            }
            return SIZE_MAX;
        }
    public:
        static std::optional<SettingsIni> load(const std::filesystem::path& path) {
            std::ifstream f(path, std::ios::binary | std::ios::ate);
            const std::streamoff n = f.tellg();
            if (n < 0 || n > 4*1024*1024) return {};
            std::string raw(static_cast<size_t>(n), '\0');
            if (!f.seekg(0) || !f.read(raw.data(), n)) return {};
            SettingsIni doc;
            std::wstring s;
            if (raw.starts_with("\xff\xfe")) {
                if ((raw.size()-2)%2) return {};
                doc.encoding = Encoding::wide;
                s.resize((raw.size()-2)/2);
                std::memcpy(s.data(), raw.data()+2, s.size()*2);
            } else {
                const bool utf8 = raw.starts_with("\xef\xbb\xbf");
                if (utf8) { doc.encoding=Encoding::utf8; raw.erase(0,3); }
                if (!raw.empty()) {
                    UINT cp = utf8 ? CP_UTF8 : CP_ACP;
                    int len = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
                    if (!len) return {};
                    s.resize(len);
                    if (!MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, raw.data(), static_cast<int>(raw.size()), s.data(), len)) return {};
                }
            }
            if (s.find(L'\0') != s.npos) return {};
            doc.crlf = s.empty() || s.find(L"\r\n") != s.npos;
            for (size_t i=0;i<s.size();) {
                auto j=s.find(L'\n',i);
                auto line=s.substr(i,j==s.npos?s.npos:j-i);
                if (!line.empty() && line.back()==L'\r') line.pop_back();
                doc.lines.push_back(std::move(line));
                if (j==s.npos) break;
                i=j+1;
            }
            return doc;
        }
        std::optional<std::wstring> get(const wchar_t* section,const wchar_t* key) const {
            size_t insert;
            auto i=locate(section,key,insert);
            if (i==SIZE_MAX) return {};
            auto s=trim(std::wstring_view(lines[i]).substr(lines[i].find(L'=')+1));
            if (s.size()>=2 && (s.front()==L'\'' || s.front()==L'"') && s.front()==s.back()) s=s.substr(1,s.size()-2);
            return std::wstring(s);
        }
        void put(const wchar_t* section,const wchar_t* key,std::wstring value) {
            size_t insert;
            auto i=locate(section,key,insert);
            if (encoding==Encoding::ansi && std::any_of(value.begin(), value.end(), [](wchar_t c) { return c > 127; })) encoding=Encoding::wide;
            auto entry=std::wstring(key)+L"="+value;
            if (i!=SIZE_MAX) lines[i]=std::move(entry);
            else if (insert!=SIZE_MAX) lines.insert(lines.begin()+insert,std::move(entry));
            else { lines.emplace_back(std::wstring(L"[")+section+L"]"); lines.push_back(std::move(entry)); }
        }
        bool save(const std::filesystem::path& path) const {
            std::wstring s;
            for (auto& l:lines) {s+=l; s+=crlf?L"\r\n":L"\n";}
            std::string raw;
            if (encoding==Encoding::wide) {
                raw.assign("\xff\xfe",2);
                raw.append(reinterpret_cast<const char*>(s.data()),s.size()*2);
            } else {
                UINT cp=encoding==Encoding::utf8?CP_UTF8:CP_ACP;
                if (encoding==Encoding::utf8) raw.assign("\xef\xbb\xbf",3);
                const auto prefix=raw.size();
                auto n=WideCharToMultiByte(cp,0,s.data(),static_cast<int>(s.size()),nullptr,0,nullptr,nullptr);
                if (!n && !s.empty()) return false;
                raw.resize(prefix+n);
                if (n && !WideCharToMultiByte(cp,0,s.data(),static_cast<int>(s.size()),raw.data()+prefix,n,nullptr,nullptr)) return false;
            }
            std::ofstream f(path,std::ios::binary|std::ios::trunc);
            f.write(raw.data(),raw.size()); f.close(); return !!f;
        }
    };
}
