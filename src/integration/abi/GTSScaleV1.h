#pragma once

#include <array>
#include <cstdint>

namespace RE
{
    class Actor;
}

namespace GTSPluginAPI
{
    // Public ABI declarations from GTS_Plugin, Apache-2.0.
    // https://github.com/Sermitse/GTS_Plugin/blob/main/src/API/External/GTSPluginAPI.hpp
    enum class InterfaceVersion : std::uint8_t { V1 = 1 };
    enum class APIResult : std::uint8_t { kOk, kFail };

    class GTSPluginAPIV1
    {
    public:
        virtual ~GTSPluginAPIV1() noexcept = default;
        virtual APIResult GetVisualScale(RE::Actor*, float&) noexcept = 0;
        virtual APIResult GetMaxScale(RE::Actor*, float&) noexcept = 0;
        virtual APIResult GetNaturalScale(RE::Actor*, float&) noexcept = 0;
        virtual APIResult GetTargetScale(RE::Actor*, float&) noexcept = 0;
        virtual APIResult SetTargetScale(RE::Actor*, float) noexcept = 0;
        virtual APIResult ModTargetScale(RE::Actor*, float) noexcept = 0;
        virtual APIResult GetAnimationSlowdown(RE::Actor*, float&) noexcept = 0;
        virtual APIResult GetAnimationSlowdownArgs(std::array<float, 5>&) noexcept = 0;
    };
}
