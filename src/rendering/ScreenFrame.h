// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "PhoneHud.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

namespace ScalerPhone::Screen
{
    struct SurfaceSize
    {
        unsigned width;
        unsigned height;

        bool operator==(const SurfaceSize&) const = default;
    };

    inline constexpr SurfaceSize baselineSize{256, 512};
    inline constexpr SurfaceSize redesignSize{512, 1024};
    using Pixels = std::vector<std::uint32_t>;

    // Construct, draw and destroy on the same thread.
    class ScreenRenderer
    {
    public:
        explicit ScreenRenderer(std::filesystem::path previewArt = L"Data/textures/ScalerPhone/ScreenPreview.png");
        ~ScreenRenderer();
        ScreenRenderer(const ScreenRenderer&) = delete;
        ScreenRenderer& operator=(const ScreenRenderer&) = delete;

        Pixels Draw(const HudSnapshot& snapshot, SurfaceSize size);

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

    // Pixels are opaque BGRA, row-major from the upper-left corner.
    Pixels DrawGrid(SurfaceSize size);
    Pixels DrawScreen(const HudSnapshot& snapshot, SurfaceSize size);
    void SwapBgraToRgba(Pixels& pixels) noexcept;
    std::vector<Pixels> BuildMipChain(const Pixels& pixels, SurfaceSize size);
    std::vector<Pixels> BuildMipChain(Pixels&& pixels, SurfaceSize size);
    void SaveBitmap(const std::filesystem::path& path, const Pixels& pixels, SurfaceSize size);
    void SavePng(const std::filesystem::path& path, const Pixels& pixels, SurfaceSize size);
}
