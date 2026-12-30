// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

#pragma once

#include <gxm/types.h>

#include <cstdint>

namespace renderer {

// How the picture of a depth buffer on the GPU goes with the samples the console keeps in memory.
//
// With antialiasing the console stores every sample: 4X twice as wide and twice as high as the scene, 2X only twice as high.
// A scene whose colours are averaged while they are stored is drawn here with one pixel for all samples of a pixel. One whose
// colours are stored sample by sample is drawn twice as wide and twice as high, so its depth is that large already: doubled once
// more, a game that reads the depth got a quarter of it, spread over the whole screen (dark shapes in Army Corps of Hell).
struct DepthSamples {
    // pixels of the picture for one sample, times two
    uint32_t across = 2;
    uint32_t down = 2;

    static constexpr DepthSamples of(const SceGxmMultisampleMode mode, const bool drawn_per_sample) {
        switch (mode) {
        case SCE_GXM_MULTISAMPLE_2X: return drawn_per_sample ? DepthSamples{ 4, 2 } : DepthSamples{ 2, 1 };
        case SCE_GXM_MULTISAMPLE_4X: return drawn_per_sample ? DepthSamples{ 2, 2 } : DepthSamples{ 1, 1 };
        default: return {};
        }
    }

    // of a kept picture: both kinds differ in the height for every mode. samples_down with the upscaling taken into account
    static constexpr DepthSamples of_picture(const SceGxmMultisampleMode mode, const uint32_t picture_height, const uint32_t samples_down) {
        return of(mode, uint64_t(picture_height) * 4 > uint64_t(samples_down) * 3);
    }

    constexpr uint32_t samples_across(const uint32_t pixels) const { return pixels * 2 / across; }
    constexpr uint32_t samples_down(const uint32_t pixels) const { return pixels * 2 / down; }
    constexpr uint32_t pixels_across(const uint32_t samples) const { return samples * across / 2; }
    constexpr uint32_t pixels_down(const uint32_t samples) const { return samples * down / 2; }
};

} // namespace renderer
