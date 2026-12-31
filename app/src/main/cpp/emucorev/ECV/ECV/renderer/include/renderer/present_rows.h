// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>

/**
 * A game may declare a surface larger than the memory it gave it, when it draws into the upper part only. What is written back to such a
 * surface ends where the memory ends: the rest of it belongs to nobody, or to somebody else.
 */
namespace renderer {

/**
 * `fetch(row, count)` brings `count` rows from `row` on and says how many bytes of them are there, `order(row, bytes)` works on the first
 * `bytes` of a row. All rows at once when nothing is missing, otherwise each for itself, so that nothing is touched that was not brought.
 */
template <typename Fetch, typename Order>
void for_present_rows(const uint32_t count, const uint32_t row_bytes, Fetch &&fetch, Order &&order) {
    if (fetch(0u, count) == static_cast<uint64_t>(count) * row_bytes) {
        for (uint32_t row = 0; row < count; ++row)
            order(row, row_bytes);
        return;
    }
    for (uint32_t row = 0; row < count; ++row)
        if (const uint64_t there = fetch(row, 1u))
            order(row, static_cast<uint32_t>(there));
}

/** How many bytes from `first` on are there, at most `size`. `valid(from, to)`: is the whole range there? */
template <typename Valid>
uint64_t present_bytes(const uint64_t first, const uint64_t size, Valid &&valid) {
    constexpr uint64_t kPage = 0x1000;
    if (valid(first, first + size))
        return size;
    uint64_t at = first;
    while (at < first + size) {
        const uint64_t next = (at / kPage + 1) * kPage;
        if (!valid(at, next))
            break;
        at = next;
    }
    return at < first + size ? at - first : size;
}

} // namespace renderer
