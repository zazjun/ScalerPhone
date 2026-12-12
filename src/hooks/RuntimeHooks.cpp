// SPDX-License-Identifier: Apache-2.0
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>
#include <dinput.h>

#include "RuntimeHooks.h"
#include "RuntimeProfile.h"
#include "RuntimeAddressGuard.h"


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

        std::uintptr_t ExistingDispatcher(std::uintptr_t call, std::uintptr_t vanilla, const RuntimeAddresses& layout)
        {
            if (!MappedGameRange(call, layout.dispatchBytes.size(), true)) return 0;
            if (MatchGameCode(call, layout.dispatchBytes)) {
                return MappedGameRange(vanilla, 1, true, false) ? vanilla : 0;
            }
            if (*reinterpret_cast<const std::uint8_t*>(call) != 0xE8) {
                return 0;
            }
            std::int32_t relative{};
            std::memcpy(&relative, reinterpret_cast<const void*>(call + 1), sizeof(relative));
            const auto target = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(call + 5) + relative);
            return target != call && MappedGameRange(target, 1, true, false) ? target : 0;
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

        std::uintptr_t ExistingDraw(std::uintptr_t call, std::uintptr_t vanilla, const RuntimeAddresses& layout)
        {
            if (!MappedGameRange(call, layout.drawBytes.size(), true)) return 0;
            if (MatchGameCode(call, layout.drawBytes)) return MappedGameRange(vanilla, 1, true, false) ? vanilla : 0;
            if (*reinterpret_cast<const std::uint8_t*>(call) != 0xE8) return 0;
            std::int32_t relative{};
            std::memcpy(&relative, reinterpret_cast<const void*>(call + 1), sizeof(relative));
            const auto target = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(call + 5) + relative);
            return target != call && MappedGameRange(target, 1, true, false) ? target : 0;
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
        const auto dispatcher = VerifiedRelocation(layout.pollID, layout.pollRva,
            layout.dispatchOffset + layout.dispatchBytes.size());
        const auto mouse = VerifiedRelocation(layout.mouseID, layout.mouseRva,
            layout.mouseOffset + layout.mouseBytes.size());
        const auto readState = VerifiedRelocation(layout.readID, layout.readRva,
            layout.readOffset + layout.readBytes.size());
        if (!dispatcher || !mouse || !readState) {
            spdlog::error("Input relocation missing, ambiguous, or inconsistent with the supported runtime");
            return false;
        }
        if (!MappedGameRange(readState, 1, true, false) ||
            !MatchGameCode(mouse + layout.mouseOffset, layout.mouseBytes) ||
            !MatchGameCode(readState + layout.readOffset, layout.readBytes)) {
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
        const auto tableAddress = VerifiedRelocation(layout.hudTableID, layout.hudTableRva,
            (layout.hudSlot + 1) * sizeof(std::uintptr_t));
        const auto method = base + layout.hudMessageRva;
        const auto slot = tableAddress + layout.hudSlot * sizeof(std::uintptr_t);
        if (!tableAddress || !MappedGameRange(slot, sizeof(std::uintptr_t), false)
            || *reinterpret_cast<const std::uintptr_t*>(slot) != method
            || !MatchGameCode(method, layout.hudBytes)) {
            return false;
        }
        REL::Relocation<std::uintptr_t> table{tableAddress};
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
        const auto caller = VerifiedRelocation(layout.drawCallerID, layout.drawCallerRva,
            layout.drawOffset + layout.drawBytes.size());
        if (!caller) {
            spdlog::warn("ScalerPhone render hook caller relocation mismatch; using static screen");
            return false;
        }
        const auto manager = VerifiedRelocation(layout.renderManagerID, layout.renderManagerRva, sizeof(void*));
        if (!MappedGameRange(manager, sizeof(void*), false)) {
            spdlog::warn("ScalerPhone render singleton relocation mismatch; using static screen");
            return false;
        }
        const auto call = caller + layout.drawOffset;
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
