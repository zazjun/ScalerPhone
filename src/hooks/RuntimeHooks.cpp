// SPDX-License-Identifier: Apache-2.0
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>
#include <dinput.h>

#include "RuntimeHooks.h"
#include "RuntimeProfile.h"


#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

namespace ScalerPhone
{
    namespace
    {
        static_assert(sizeof(DIMOUSESTATE2) == 0x14 && offsetof(DIMOUSESTATE2, lZ) == 8);

        using DeviceReader = std::uintptr_t (*)(void*, void*, std::uint32_t, DIMOUSESTATE2*);
        using HudProcess = RE::UI_MESSAGE_RESULTS (*)(RE::HUDMenu*, RE::UIMessage&);
        DeviceReader deviceReader{};
        InputDispatcher originalDispatcher{};
        HudProcess hudProcess{};
        InputFrame inputFrame{};
        HudObserver hudObserver{};
        thread_local std::int32_t rawWheel{};

        template <std::size_t N>
        bool Matches(std::uintptr_t address, const std::array<std::uint8_t, N>& bytes)
        {
            return std::memcmp(reinterpret_cast<const void*>(address), bytes.data(), N) == 0;
        }

        std::uintptr_t ExistingDispatcher(std::uintptr_t call, std::uintptr_t vanilla, const RuntimeAddresses& layout)
        {
            if (Matches(call, layout.dispatchBytes)) {
                return vanilla;
            }
            if (*reinterpret_cast<const std::uint8_t*>(call) != 0xE8) {
                return 0;
            }
            std::int32_t relative{};
            std::memcpy(&relative, reinterpret_cast<const void*>(call + 1), sizeof(relative));
            const auto target = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(call + 5) + relative);
            MEMORY_BASIC_INFORMATION info{};
            if (!VirtualQuery(reinterpret_cast<const void*>(target), &info, sizeof(info))
                || info.State != MEM_COMMIT || (info.Protect & PAGE_GUARD)) {
                return 0;
            }
            const auto access = info.Protect & 0xFF;
            return access == PAGE_EXECUTE || access == PAGE_EXECUTE_READ || access == PAGE_EXECUTE_READWRITE
                || access == PAGE_EXECUTE_WRITECOPY ? target : 0;
        }

        std::uintptr_t ReadMouse(void* context, void* device, std::uint32_t size, DIMOUSESTATE2* state)
        {
            // This call site ignores the return register. The verified device-state
            // path returns HRESULT there and the memset path returns the buffer.
            const auto result = deviceReader(context, device, size, state);
            rawWheel = device && state && size == sizeof(*state) && result == 0 ? state->lZ : 0;
            return result;
        }

        void Dispatch(void* dispatcher, RE::InputEvent** events)
        {
            inputFrame(originalDispatcher, dispatcher, events, std::exchange(rawWheel, 0));
        }

        RE::UI_MESSAGE_RESULTS ProcessHud(RE::HUDMenu* menu, RE::UIMessage& message)
        {
            // Sample while the message still owns its payload.
            hudObserver(message);
            return hudProcess(menu, message);
        }
        using DrawCall = void (*)(void*, std::uint64_t, std::uint64_t, std::uint64_t);
        DrawCall previousDraw{};
        RenderFrameObserver renderFrameObserver{};

        bool ExecutableAddress(std::uintptr_t address, std::size_t size, bool readable = false)
        {
            MEMORY_BASIC_INFORMATION page{};
            if (!VirtualQuery(reinterpret_cast<const void*>(address), &page, sizeof(page)) ||
                page.State != MEM_COMMIT || (page.Protect & PAGE_GUARD) != 0) return false;
            const auto offset = address - reinterpret_cast<std::uintptr_t>(page.BaseAddress);
            if (page.RegionSize - offset < size) return false;
            const auto access = page.Protect & 0xFF;
            return (!readable && access == PAGE_EXECUTE) || access == PAGE_EXECUTE_READ ||
                access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY;
        }

        std::uintptr_t ExistingDraw(std::uintptr_t call, std::uintptr_t vanilla, const RuntimeAddresses& layout)
        {
            if (!ExecutableAddress(call, layout.drawBytes.size(), true)) return 0;
            if (Matches(call, layout.drawBytes)) return ExecutableAddress(vanilla, 1) ? vanilla : 0;
            if (*reinterpret_cast<const std::uint8_t*>(call) != 0xE8) return 0;
            std::int32_t relative{};
            std::memcpy(&relative, reinterpret_cast<const void*>(call + 1), sizeof(relative));
            const auto target = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(call + 5) + relative);
            return target != call && ExecutableAddress(target, 1) ? target : 0;
        }

        void Draw(void* a1, std::uint64_t a2, std::uint64_t a3, std::uint64_t a4)
        {
            // This runs synchronously at the guarded Main::Draw call site, before the
            // engine or an existing hook draws through the immediate context.
            renderFrameObserver();
            previousDraw(a1, a2, a3, a4);
        }
    }

    bool InstallInputHooks(InputFrame frame)
    {
        const auto* profile = FindRuntimeProfile(REL::Module::get().version());
        if (!profile || !profile->addresses) return false;
        const auto& layout = *profile->addresses;
        const auto base = REL::Module::get().base();
        const auto dispatcher = REL::ID(layout.pollID).address();
        const auto mouse = REL::ID(layout.mouseID).address();
        const auto readState = REL::ID(layout.readID).address();
        if (dispatcher != base + layout.pollRva || mouse != base + layout.mouseRva || readState != base + layout.readRva) {
            spdlog::error("Input relocation mismatch: poll={:X}, mouse={:X}, device={:X}", dispatcher - base, mouse - base, readState - base);
            return false;
        }
        if (!Matches(mouse + layout.mouseOffset, layout.mouseBytes) || !Matches(readState + layout.readOffset, layout.readBytes)) {
            spdlog::error("The Skyrim mouse-read call or DirectInput device signature changed");
            return false;
        }
        const auto previous = ExistingDispatcher(dispatcher + layout.dispatchOffset, base + layout.dispatchRva, layout);
        if (!previous) {
            spdlog::error("Unrecognized or non-executable Skyrim input dispatcher chain");
            return false;
        }
        deviceReader = reinterpret_cast<DeviceReader>(readState);
        originalDispatcher = reinterpret_cast<InputDispatcher>(previous);
        inputFrame = frame;
        SKSE::AllocTrampoline(64);
        SKSE::GetTrampoline().write_call<5>(mouse + layout.mouseOffset, ReadMouse);
        SKSE::GetTrampoline().write_call<5>(dispatcher + layout.dispatchOffset, Dispatch);
        return true;
    }

    bool InstallHudObserver(HudObserver observer)
    {
        const auto* profile = FindRuntimeProfile(REL::Module::get().version());
        if (!profile || !profile->addresses) return false;
        const auto& layout = *profile->addresses;
        const auto base = REL::Module::get().base();
        REL::Relocation<std::uintptr_t> table{ RE::VTABLE_HUDMenu[0] };
        const auto method = base + layout.hudMessageRva;
        if (table.address() != base + layout.hudTableRva
            || reinterpret_cast<const std::uintptr_t*>(table.address())[layout.hudSlot] != method
            || !Matches(method, layout.hudBytes)) {
            return false;
        }
        hudProcess = reinterpret_cast<HudProcess>(method);
        hudObserver = observer;
        table.write_vfunc(layout.hudSlot, ProcessHud);
        return true;
    }
    bool InstallRenderFrameHook(RenderFrameObserver observer)
    {
        const auto* profile = FindRuntimeProfile(REL::Module::get().version());
        if (!profile || !profile->addresses || !observer) {
            spdlog::warn("ScalerPhone render hook has no supported runtime or observer");
            return false;
        }
        if (renderFrameObserver) return renderFrameObserver == observer;
        const auto& layout = *profile->addresses;
        const auto base = REL::Module::get().base();
        // CommonLib treats a missing relocation as fatal. Verify the entry before using REL::ID.
        const REL::IDDatabase::Offset2ID entries;
        const auto matchesRelocation = [&](std::uintptr_t id, std::uintptr_t rva) {
            return std::any_of(entries.begin(), entries.end(), [=](const auto& entry) {
                return entry.id == id && entry.offset == rva;
            }) && REL::ID(id).address() == base + rva;
        };
        if (!matchesRelocation(layout.drawCallerID, layout.drawCallerRva)) {
            spdlog::warn("ScalerPhone render hook caller relocation mismatch; using static screen");
            return false;
        }
        if (!matchesRelocation(layout.renderManagerID, layout.renderManagerRva)) {
            spdlog::warn("ScalerPhone render singleton relocation mismatch; using static screen");
            return false;
        }
        const auto call = base + layout.drawCallerRva + layout.drawOffset;
        const auto vanilla = base + layout.drawTargetRva;
        const auto previous = ExistingDraw(call, vanilla, layout);
        if (!previous) {
            spdlog::warn("ScalerPhone render hook call signature or chain rejected; using static screen");
            return false;
        }
        auto& trampoline = SKSE::GetTrampoline();
        // CommonLib's rel32 call stub is 14 bytes. Reuse the allocation from the input hooks.
        if (trampoline.free_size() < 14) {
            spdlog::warn("ScalerPhone render hook has insufficient trampoline space; using static screen");
            return false;
        }
        previousDraw = reinterpret_cast<DrawCall>(previous);
        renderFrameObserver = observer;
        trampoline.write_call<5>(call, Draw);
        spdlog::info("ScalerPhone render hook installed at RVA {:#x}, target={:#x}, chained={}",
            call - base, previous, previous != vanilla);
        return true;
    }
}
