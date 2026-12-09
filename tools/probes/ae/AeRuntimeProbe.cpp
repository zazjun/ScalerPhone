#include <RE/Skyrim.h>
#include <RE/B/BSRenderManager.h>
#include <Windows.h>

#include "AeRuntimeProbe.h"
#include "RuntimeProfile.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <exception>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace ScalerPhone
{
    namespace
    {
        struct Anchor
        {
            const char* name;
            std::uint64_t id;
            std::uintptr_t rva;
            std::size_t size = 0;
        };

        constexpr Anchor setScale{"SetScale", 19665, 0x2E0A10, 0x4F};
        constexpr Anchor pollInput{"PollInputDevices", 68617, 0xCD8F40, 0xC9};
        constexpr Anchor dispatcher{"InputDispatcher", 68655, 0xCD9E00, 0x29E};
        constexpr Anchor dispatcherAlt{"InputDispatcher alternate", 68656, 0xCDA0A0};
        constexpr Anchor mousePoll{"MousePoll", 68802, 0xCDE920, 0x3A};
        constexpr Anchor directInput{"DirectInputRead", 68677, 0xCDA670, 0x71};
        constexpr Anchor hudTable{"HUDMenu vtable", 215362, 0x18F7EA8};
        constexpr Anchor hudMessage{"HUDMenu::ProcessMessage", 51612, 0x91CE90, 0x18C4};
        constexpr Anchor mainUpdate{"Main::Update", 36558, 0x644360, 0x147};
        constexpr Anchor mainDraw{"Main::Draw", 36559, 0x6444B0, 0xAA2};

        // Also cross-checked against the local 1.6.1170 Address Library.
        constexpr Anchor mouseTable{"BSWin32MouseDevice vtable", 236810, 0x19A4D30};
        constexpr Anchor mainSingleton{"Main::GetSingleton", 403449, 0x31872C0};
        constexpr Anchor renderSingleton{"BSRenderManager::GetSingleton", 411393, 0x32887C0};
        constexpr Anchor uiSingleton{"UI::GetSingleton", 400327, 0x20F6A00};
        constexpr Anchor controlSingleton{"ControlMap::GetSingleton", 400863, 0x30FDA10};

        using Bytes = std::span<const std::uint8_t>;
        using AddressEntries = REL::IDDatabase::Offset2ID;

        std::size_t ReadablePrefix(std::uintptr_t address, std::size_t size,
                                   bool executable = false, std::uintptr_t image = 0)
        {
            std::size_t count = 0;
            while (count < size) {
                MEMORY_BASIC_INFORMATION region{};
                const auto next = address + count;
                if (!VirtualQuery(reinterpret_cast<const void*>(next), &region, sizeof(region))
                    || region.State != MEM_COMMIT || (region.Protect & PAGE_GUARD)
                    || (image && reinterpret_cast<std::uintptr_t>(region.AllocationBase) != image)) {
                    break;
                }
                const auto access = region.Protect & 0xFF;
                const bool readableCode = access == PAGE_EXECUTE_READ || access == PAGE_EXECUTE_READWRITE
                    || access == PAGE_EXECUTE_WRITECOPY;
                const bool readableData = access == PAGE_READONLY || access == PAGE_READWRITE || access == PAGE_WRITECOPY;
                if (!readableCode && (executable || !readableData)) {
                    break;
                }
                const auto end = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize;
                count += std::min(size - count, end - next);
            }
            return count;
        }

        template <class T>
        std::optional<T> Read(std::uintptr_t address)
        {
            if (ReadablePrefix(address, sizeof(T)) != sizeof(T)) {
                return std::nullopt;
            }
            T result{};
            std::memcpy(&result, reinterpret_cast<const void*>(address), sizeof(T));
            return result;
        }

        std::string Hex(Bytes bytes)
        {
            constexpr std::string_view digits = "0123456789ABCDEF";
            std::string result;
            result.reserve(3 * bytes.size());
            for (const auto byte : bytes) {
                if (!result.empty()) result += ' ';
                result += digits[byte >> 4];
                result += digits[byte & 15];
            }
            return result;
        }

        std::uintptr_t Resolve(std::uintptr_t base, const AddressEntries& entries, Anchor anchor)
        {
            const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto& item) {
                return item.id == anchor.id;
            });
            if (entry == entries.end()) {
                spdlog::warn("{}: Address Library ID {} missing (expected RVA 0x{:X})", anchor.name, anchor.id, anchor.rva);
                return 0;
            }
            if (entry->offset != anchor.rva) {
                spdlog::warn("{}: ID {} RVA 0x{:X}, expected 0x{:X}", anchor.name, anchor.id, entry->offset, anchor.rva);
                return 0;
            }
            spdlog::info("{}: ID {} RVA 0x{:X} matches", anchor.name, anchor.id, anchor.rva);
            return base + anchor.rva;
        }

        std::string TargetId(const AddressEntries& entries, std::uintptr_t rva)
        {
            // Offset2ID is already sorted by RVA. Its operator() does not require an exact match.
            const auto entry = std::lower_bound(entries.begin(), entries.end(), rva, [](const auto& item, auto offset) {
                return item.offset < offset;
            });
            return entry != entries.end() && entry->offset == rva ? std::to_string(entry->id) : "unmapped";
        }

        std::optional<RUNTIME_FUNCTION> FunctionEntry(std::uintptr_t base, std::uintptr_t address)
        {
            DWORD64 image = 0;
            const auto* entry = RtlLookupFunctionEntry(address, &image, nullptr);
            return entry && image == base ? Read<RUNTIME_FUNCTION>(reinterpret_cast<std::uintptr_t>(entry)) : std::nullopt;
        }

        std::size_t FunctionSize(std::uintptr_t base, std::uintptr_t address, Anchor anchor)
        {
            if (!address) return 0;
            const auto entry = FunctionEntry(base, address);
            if (!entry || entry->BeginAddress != anchor.rva || entry->EndAddress <= entry->BeginAddress) {
                spdlog::warn("{}: no exact .pdata function start at RVA 0x{:X}", anchor.name, anchor.rva);
                return 0;
            }
            const auto size = entry->EndAddress - entry->BeginAddress;
            spdlog::info("{}: .pdata RVA [0x{:X}, 0x{:X}) size 0x{:X}", anchor.name, entry->BeginAddress, entry->EndAddress, size);
            if (anchor.size && size != anchor.size) {
                spdlog::warn("{}: expected .pdata size 0x{:X}, got 0x{:X}", anchor.name, anchor.size, size);
            }
            return size;
        }

        Bytes Code(std::uintptr_t base, std::uintptr_t address, std::size_t size, const char* name)
        {
            if (!address || !size) return {};
            const auto count = ReadablePrefix(address, size, true, base);
            if (count != size) {
                spdlog::warn("{}: readable executable range truncated from 0x{:X} to 0x{:X} bytes", name, size, count);
            }
            return {reinterpret_cast<const std::uint8_t*>(address), count};
        }

        template <class Getter>
        auto ProbeSingleton(std::uintptr_t base, const AddressEntries& entries, Anchor anchor, Getter getter)
        {
            using Pointer = decltype(getter());
            const auto address = Resolve(base, entries, anchor);
            const auto stored = address ? Read<Pointer>(address) : std::nullopt;
            if (!stored || !*stored || !ReadablePrefix(reinterpret_cast<std::uintptr_t>(*stored), sizeof(void*))) {
                spdlog::warn("{}: singleton slot or object is unavailable", anchor.name);
                return Pointer{};
            }
            const auto object = getter();
            spdlog::info("{}: object {}, matches guarded slot={}", anchor.name, static_cast<const void*>(object), object == *stored);
            return object == *stored ? object : Pointer{};
        }

        void ProbeSingletons(std::uintptr_t base, const AddressEntries& entries, DWORD thread)
        {
            if (const auto* main = ProbeSingleton(base, entries, mainSingleton, RE::Main::GetSingleton)) {
                const auto mainThread = Read<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&main->threadID));
                if (mainThread) {
                    spdlog::info("Main threadID={} matches DataLoaded thread={}", *mainThread, *mainThread == thread);
                } else {
                    spdlog::warn("Main threadID unreadable");
                }
            }
            const auto address = Resolve(base, entries, renderSingleton);
            if (address && ReadablePrefix(address, sizeof(void*), false, base)) {
                const auto* renderer = RE::BSRenderManager::GetSingleton();
                spdlog::info("BSRenderManager::GetSingleton: object {}, matches expected address={}",
                             static_cast<const void*>(renderer), reinterpret_cast<std::uintptr_t>(renderer) == address);
                if (reinterpret_cast<std::uintptr_t>(renderer) == address) {
                    const auto data = Read<RE::BSRenderManager::RUNTIME_DATA>(
                        reinterpret_cast<std::uintptr_t>(&renderer->GetRuntimeData()));
                    if (data) {
                        spdlog::info("BSRenderManager forwarder non-null={}, context non-null={}, swapChain non-null={}",
                                     data->forwarder != nullptr, data->context != nullptr, data->swapChain != nullptr);
                    } else {
                        spdlog::warn("BSRenderManager runtime data unreadable");
                    }
                }
            } else {
                spdlog::warn("BSRenderManager singleton storage unavailable");
            }
            ProbeSingleton(base, entries, uiSingleton, RE::UI::GetSingleton);
            ProbeSingleton(base, entries, controlSingleton, RE::ControlMap::GetSingleton);
        }

        bool ProbeVtable(std::uintptr_t base, const AddressEntries& entries, Anchor anchor, REL::VariantID relocation,
                         std::size_t slot, Anchor method)
        {
            const auto address = Resolve(base, entries, anchor);
            if (!address) return false;
            const auto actualTable = relocation.address();
            if (actualTable != address) {
                spdlog::warn("{}: CommonLib relocation address 0x{:X}, expected 0x{:X}", anchor.name, actualTable, address);
                return false;
            }
            const auto value = Read<std::uintptr_t>(address + slot * sizeof(std::uintptr_t));
            if (!value || *value != base + method.rva || !ReadablePrefix(*value, 1, true, base)) {
                spdlog::warn("{}[{}]: unreadable or mismatched target address 0x{:X}, expected RVA 0x{:X}",
                             anchor.name, slot, value.value_or(0), method.rva);
                return false;
            }
            spdlog::info("{}[{}]: {} target RVA 0x{:X} matches", anchor.name, slot, method.name, method.rva);
            return true;
        }

        void ProbeCalls(std::uintptr_t base, const AddressEntries& entries, std::uintptr_t address, Bytes code,
                        Anchor caller, Anchor target, std::string_view key, std::size_t primarySize)
        {
            std::size_t matches = 0;
            for (std::size_t i = 0; i + 5 <= code.size(); ++i) {
                if (code[i] != 0xE8) continue;
                std::int32_t displacement{};
                std::memcpy(&displacement, code.data() + i + 1, sizeof(displacement));
                const auto destination = static_cast<std::uintptr_t>(static_cast<std::int64_t>(address + i + 5) + displacement);
                MEMORY_BASIC_INFORMATION region{};
                if (!VirtualQuery(reinterpret_cast<const void*>(destination), &region, sizeof(region))
                    || region.State != MEM_COMMIT || (region.Protect & PAGE_GUARD)) continue;
                const auto access = region.Protect & 0xFF;
                if (access != PAGE_EXECUTE && access != PAGE_EXECUTE_READ && access != PAGE_EXECUTE_READWRITE
                    && access != PAGE_EXECUTE_WRITECOPY) continue;
                const auto bytes = Hex(code.subspan(i, 5));
                if (reinterpret_cast<std::uintptr_t>(region.AllocationBase) != base) {
                    spdlog::info("{} E8 +0x{:X} [{}] -> external executable address 0x{:X}, ID unmapped",
                                 caller.name, i, bytes, destination);
                    continue;
                }
                const auto rva = destination - base;
                const auto id = TargetId(entries, rva);
                spdlog::info("{} E8 +0x{:X} [{}] -> RVA 0x{:X}, ID {}", caller.name, i, bytes, rva, id);
                if (i + 5 > primarySize) {
                    if (const auto owner = FunctionEntry(base, address + i)) {
                        spdlog::info("{} +0x{:X} outside its first .pdata range; containing entry starts at RVA 0x{:X}",
                                     caller.name, i, owner->BeginAddress);
                    } else {
                        spdlog::info("{} +0x{:X} outside its first .pdata range; no containing entry", caller.name, i);
                    }
                }
                const bool alternate = caller.id == pollInput.id && rva == dispatcherAlt.rva;
                if (rva != target.rva && !alternate) continue;
                ++matches;
                if (alternate) {
                    spdlog::info("PollInputDevices target matches alternate InputDispatcher candidate");
                }
                spdlog::info("{}Offset=0x{:X} {}Rva=0x{:X} {}Bytes=[{}] target ID={}", key, i, key, rva, key, bytes, id);
                if (caller.id == mousePoll.id && code.size() >= 16) {
                    const auto start = std::min(i >= 5 ? i - 5 : 0, code.size() - 16);
                    spdlog::info("DirectInputRead call context at MousePoll+0x{:X} [{}]", start, Hex(code.subspan(start, 16)));
                }
            }
            if (!matches) spdlog::warn("{}: no E8 candidate for {} in 0x{:X} sampled bytes", caller.name, target.name, code.size());
        }

        void ProbeIndirectCalls(Bytes code)
        {
            if (code.empty()) return;
            spdlog::info("DirectInputRead hex (0x{:X} bytes): {}", code.size(), Hex(code));
            bool found = false;
            for (std::size_t i = 0; i + 3 <= code.size(); ++i) {
                if (code[i] != 0xFF) continue;
                const std::size_t length = code[i + 1] == 0x50 ? 3 : code[i + 1] == 0x90 ? 6 : 0;
                if (!length || i + length > code.size()) continue;
                found = true;
                spdlog::info("DirectInputRead indirect candidate opcodeOffset=0x{:X} [{}], SE opcode match={}",
                             i, Hex(code.subspan(i, length)), length == 3 && code[i + 2] == 0x48);
                if (i >= 3) {
                    spdlog::info("readOffset=0x{:X} readBytes=[{}]", i - 3, Hex(code.subspan(i - 3, 6)));
                } else {
                    spdlog::warn("DirectInputRead opcode has fewer than three preceding bytes in its .pdata range");
                }
            }
            if (!found) spdlog::warn("DirectInputRead: no FF 50 or FF 90 indirect call candidate");
        }
    }

    void RunAeRuntimeProbe()
    {
        try {
            const auto& module = REL::Module::get();
            const auto base = module.base();
            const auto thread = GetCurrentThreadId();
            spdlog::info("AE runtime probe: base=0x{:X}, runtime={}, DataLoaded thread ID={}",
                         base, module.version().string("."), thread);
            const AddressEntries entries;
            ProbeSingletons(base, entries, thread);
            const bool hudSlotVerified = ProbeVtable(base, entries, hudTable, RE::VTABLE_HUDMenu[0], 4, hudMessage);
            ProbeVtable(base, entries, mouseTable, RE::VTABLE_BSWin32MouseDevice[0], 2, mousePoll);

            spdlog::info("Call-site scan reports byte-pattern candidates. Inspect instruction boundaries before adopting offsets.");
            for (const auto anchor : std::array{setScale, hudMessage, dispatcher, dispatcherAlt, mainDraw,
                                                pollInput, mousePoll, directInput, mainUpdate}) {
                const auto address = Resolve(base, entries, anchor);
                const auto size = FunctionSize(base, address, anchor);
                if (!address || !size) continue;
                if (anchor.id == setScale.id) {
                    const auto bytes = Code(base, address, std::min<std::size_t>(size, 32), anchor.name);
                    spdlog::info("SetScale AE first {} bytes: {} | SE first {}: {} | prologue match={}",
                                 bytes.size(), Hex(bytes), se1597.setScaleBytes.size(), Hex(se1597.setScaleBytes),
                                 bytes.size() >= se1597.setScaleBytes.size()
                                 && std::equal(se1597.setScaleBytes.begin(), se1597.setScaleBytes.end(), bytes.begin()));
                } else if (anchor.id == hudMessage.id && hudSlotVerified) {
                    spdlog::info("HUDMenu::ProcessMessage first 20 bytes: {}", Hex(Code(base, address, std::min<std::size_t>(size, 20), anchor.name)));
                } else if (anchor.id == pollInput.id) {
                    ProbeCalls(base, entries, address, Code(base, address, size, anchor.name), anchor, dispatcher, "dispatch", size);
                } else if (anchor.id == mousePoll.id) {
                    const auto window = std::max<std::size_t>(size, 0x160);
                    spdlog::info("MousePoll scan window 0x{:X} bytes, first .pdata entry 0x{:X} bytes", window, size);
                    ProbeCalls(base, entries, address, Code(base, address, window, anchor.name), anchor, directInput, "mouse", size);
                } else if (anchor.id == directInput.id) {
                    if (size > 0x80) spdlog::warn("DirectInputRead dump capped at 0x80 bytes");
                    ProbeIndirectCalls(Code(base, address, std::min<std::size_t>(size, 0x80), anchor.name));
                } else if (anchor.id == mainUpdate.id) {
                    ProbeCalls(base, entries, address, Code(base, address, size, anchor.name), anchor, mainDraw, "draw", size);
                }
            }
            spdlog::info("AE runtime probe finished sampling");
        } catch (const std::exception& error) {
            spdlog::error("AE runtime probe stopped: {}", error.what());
        }
        spdlog::default_logger()->flush();
    }
}
