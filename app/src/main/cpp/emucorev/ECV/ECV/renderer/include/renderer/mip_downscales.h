// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>
#include <vector>

namespace renderer {

// Mip levels a game makes with sceGxmTransferDownscale from a picture the GPU has drawn.
//
// The first level is a cached colour surface and is sampled from its image, so the smaller ones have to be in that image as well:
// guest memory gets them only when the GPU has finished, and a view with one level makes the game sample the sharp picture where the
// Vita samples a smooth one (glittering reflections). This remembers which downscale made which level (RGBA8, linear).
class MipDownscales {
public:
    struct Level {
        uint32_t src = 0, dst = 0; // address of the first pixel
        uint32_t src_stride = 0, dst_stride = 0; // bytes
        uint32_t width = 0, height = 0; // of the level written

        uint64_t end() const {
            return uint64_t(dst) + uint64_t(dst_stride) * (height - 1) + uint64_t(width) * 4;
        }
    };
    static constexpr size_t max_levels = 128;

    bool empty() const {
        return levels.empty();
    }

    void clear() {
        levels.clear();
    }

    // a downscale to exactly half the size; anything else is no mip level (call drop for the bytes it writes first)
    void note(const Level &level) {
        if (level.width == 0 || level.height == 0 || level.dst_stride == 0)
            return;
        if (levels.size() == max_levels)
            levels.erase(levels.begin());
        levels.push_back(level);
    }

    // the bytes [first, end) got another content
    void drop(uint64_t first, uint64_t end) {
        std::erase_if(levels, [&](const Level &l) { return l.dst < end && first < l.end(); });
    }

    // Levels of a linear RGBA8 texture that can be made from its first one: 1 + the unbroken run of downscales, each from the level
    // before. The levels lie behind each other at power-of-two extents, their rows are aligned to 8 pixels.
    uint32_t known(uint32_t address, uint32_t width, uint32_t height, uint32_t level_count) const {
        uint32_t count = 1;
        if (levels.empty() || width == 0 || height == 0)
            return count;
        uint32_t layout_width = std::bit_ceil(width), layout_height = std::bit_ceil(height);
        while (count < level_count && width > 1 && height > 1) {
            const uint32_t next = address + ((layout_width + 7) & ~7u) * layout_height * 4;
            const uint32_t stride = row_bytes(width);
            width /= 2;
            height /= 2;
            const bool made = std::any_of(levels.begin(), levels.end(), [&](const Level &l) {
                return l.dst == next && l.src == address && l.src_stride == stride && l.dst_stride == row_bytes(width) && l.width == width && l.height == height;
            });
            if (!made)
                break;
            address = next;
            layout_width /= 2;
            layout_height /= 2;
            count++;
        }
        return count;
    }

private:
    static uint32_t row_bytes(uint32_t width) {
        return ((width + 7) & ~7u) * 4;
    }

    std::vector<Level> levels;
};

} // namespace renderer
