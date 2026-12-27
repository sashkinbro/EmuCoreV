// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace renderer::vulkan {

// The four descriptor sets of a draw: 0 the uniform blocks (the only one with dynamic offsets), 1 the attachments, 2 the textures of the
// vertex shader, 3 those of the fragment shader. The layouts of 2 and 3 depend on the number of textures, 0 and 1 are always the same.
template <typename Set>
struct BoundSets {
    std::array<Set, 4> sets{};
    std::array<uint32_t, 4> offsets{};
    uint32_t offset_count = 0;
    uint16_t vertex_textures = 0;
    uint16_t fragment_textures = 0;

    struct Range {
        uint32_t first = 0;
        uint32_t count = 0; // 0: nothing to bind
    };

    // What has to be bound for `next` where these are bound: the driver takes over every set it is given, most draws change one. A set
    // that is bound stays when another one is bound, as long as the layouts up to it are the same (Vulkan: pipeline layout compatibility).
    Range changed(const BoundSets &next) const {
        uint32_t first = 4, last = 0;
        const auto bind = [&](const uint32_t set) {
            first = std::min(first, set);
            last = std::max(last, set);
        };
        if (offset_count != next.offset_count || !std::equal(offsets.begin(), offsets.begin() + std::min<uint32_t>(offset_count, 4), next.offsets.begin()))
            bind(0);
        for (uint32_t set = 0; set < 4; set++) {
            if (sets[set] != next.sets[set])
                bind(set);
        }
        if (vertex_textures != next.vertex_textures) {
            bind(2);
            bind(3);
        }
        if (fragment_textures != next.fragment_textures)
            bind(3);
        return first == 4 ? Range{} : Range{ first, last - first + 1 };
    }
};

} // namespace renderer::vulkan
