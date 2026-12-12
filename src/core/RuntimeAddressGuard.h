// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "AddressGuard.h"
#include <REL/Relocation.h>
#include <Windows.h>

namespace ScalerPhone
{
    inline std::uintptr_t VerifiedRelocation(std::uint64_t id, std::uintptr_t rva, std::size_t length)
    {
        const auto base = REL::Module::get().base();
        if (!base) return 0;
        // This is the loaded executable's own PE header, not data from Address Library.
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x1000) return 0;
        const auto* pe = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (pe->Signature != IMAGE_NT_SIGNATURE || pe->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return 0;
        static const REL::IDDatabase::Offset2ID entries;
        return CheckedAddress(entries, id, rva, base, pe->OptionalHeader.SizeOfImage, length);
    }

    inline bool MappedGameRange(std::uintptr_t address, std::size_t size, bool execute, bool read = true)
    {
        MEMORY_BASIC_INFORMATION page{};
        if (!address || !size || !VirtualQuery(reinterpret_cast<const void*>(address), &page, sizeof(page)) ||
            page.State != MEM_COMMIT || (page.Protect & PAGE_GUARD) != 0) return false;
        const auto start = reinterpret_cast<std::uintptr_t>(page.BaseAddress);
        if (address < start || address - start >= page.RegionSize || size > page.RegionSize - (address - start)) return false;
        const auto access = page.Protect & 0xFF;
        if (access == PAGE_EXECUTE) return execute && !read;
        if (access == PAGE_EXECUTE_READ || access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY) return true;
        return !execute && (access == PAGE_READONLY || access == PAGE_READWRITE || access == PAGE_WRITECOPY);
    }

    template<std::size_t N>
    bool MatchGameCode(std::uintptr_t address, const std::array<std::uint8_t, N>& expected)
    {
        return MappedGameRange(address, N, true) &&
            AddressSignatureMatches({reinterpret_cast<const unsigned char*>(address), N}, expected);
    }
}
