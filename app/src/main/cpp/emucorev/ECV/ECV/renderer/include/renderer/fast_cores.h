// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

#pragma once

// Which cores work that somebody waits for should run on (no emulator dependencies, unit tested on the host).
// A thread that slept until now looks idle to the scheduler, which wakes it on a small core at a low clock: a shader that takes a
// fast core 25 ms then takes 100 and more, and the game stands still for that long.

#include <algorithm>
#include <cstdint>
#include <span>

namespace renderer {

// capacities: one value per core (any unit), 0 = unknown. Bit i of the result = core i is fast.
// 0 = do not choose: the cores are alike, unknown, or so few of them are fast that the small ones are needed as well.
inline uint64_t fast_core_mask(std::span<const uint32_t> capacities) {
    if (capacities.empty() || capacities.size() > 64 || std::ranges::find(capacities, 0u) != capacities.end())
        return 0;
    const uint32_t best = *std::ranges::max_element(capacities);
    uint64_t mask = 0;
    size_t count = 0;
    for (size_t i = 0; i < capacities.size(); i++) {
        if (capacities[i] >= best / 2 + best % 2) {
            mask |= uint64_t{ 1 } << i;
            count++;
        }
    }
    return count == capacities.size() || count < 4 ? 0 : mask;
}

} // namespace renderer
