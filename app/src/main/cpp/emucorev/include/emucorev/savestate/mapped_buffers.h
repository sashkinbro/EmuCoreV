/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <renderer/vulkan/mapped_tail.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace emucorev::savestate {

// The ranges of guest memory the GPU uses, as they are after the load (live: address -> entry with a size), against the saved ones. Every live range
// needs its saved contents. A saved range nobody has any more is left out: the game had given it back, only our release of it was still to come
// (renderer::State::deferred_unmap_addr), and states of older versions have such ranges in them.
template <typename Live, typename Saved>
bool buffers_of_mappings(const Live &live, const std::vector<Saved> &saved, std::vector<const Saved *> &wanted, std::string &error) {
    wanted.clear();
    for (const Saved &entry : saved) {
        const auto found = live.find(entry.address);
        if (found == live.end())
            continue;
        if (found->second.size != entry.size) {
            error = "saved GPU mapping has another size";
            return false;
        }
        wanted.push_back(&entry);
    }
    if (wanted.size() != live.size()) {
        error = "GPU mapping without saved contents: " + std::to_string(live.size()) + " mapped, " + std::to_string(wanted.size()) + " of them saved";
        return false;
    }
    return true;
}

// What a save holds of a range: its pages and the one page behind it. That is the format of every save there is and does not change with the
// room the renderer leaves behind a range: the rest of that room is only ever read by accident and holds nothing of the game.
constexpr uint64_t saved_mapping_bytes(const uint32_t size) {
    return static_cast<uint64_t>(size) + 4096;
}

// Is this the buffer the renderer makes for a range of this size? Asked before anything is written into it.
template <typename Buffer>
bool mirrors_mapping(const Buffer *buffer, const uint32_t size) {
    return buffer && buffer->mapped_data && buffer->size == renderer::vulkan::mapped_buffer_bytes(size);
}

// The buffer of a range as it is before the saved pages come into it: a copy of the memory of the game, nothing behind it
inline void mirror_of_memory(uint8_t *gpu, const void *memory, const uint32_t size) {
    std::memcpy(gpu, memory, size);
    std::memset(gpu + size, 0, renderer::vulkan::mapped_tail_bytes);
}

} // namespace emucorev::savestate
