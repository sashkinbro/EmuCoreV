/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>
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

} // namespace emucorev::savestate
