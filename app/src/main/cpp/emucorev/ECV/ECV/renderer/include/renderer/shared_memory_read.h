// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Reading memory that the GPU has written. Mali gives coherent memory only without the cache of the processor: every load goes to the RAM by
// itself, and a copy that takes 8 bytes at a time (that is how the kernel reads the source of a write) is twenty times slower than one that
// takes a whole cache line.

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace renderer {

constexpr size_t shared_read_line = 64;

inline void copy_from_shared(uint8_t *to, const uint8_t *from, const size_t size) {
#if defined(__aarch64__) && !defined(_MSC_VER)
    const size_t head = std::min(size, (shared_read_line - reinterpret_cast<uintptr_t>(from) % shared_read_line) % shared_read_line);
    std::memcpy(to, from, head);
    size_t at = head;
    for (; at + shared_read_line <= size; at += shared_read_line) {
        __asm__ volatile(
            "ldp q0, q1, [%1]\n"
            "ldp q2, q3, [%1, #32]\n"
            "stp q0, q1, [%0]\n"
            "stp q2, q3, [%0, #32]"
            :
            : "r"(to + at), "r"(from + at)
            : "v0", "v1", "v2", "v3", "memory");
    }
    std::memcpy(to + at, from + at, size - at);
#else
    std::memcpy(to, from, size);
#endif
}

// f(offset, bytes, size): the memory in pieces that lie in the cache, for those who hand it to the kernel or look at it closely
template <typename F>
void for_shared_pieces(const uint8_t *from, const size_t size, F &&f) {
    // not on the stack: a guest thread comes here from the handler of a fault
    alignas(shared_read_line) static thread_local uint8_t piece[32 * 1024];
    // the pieces after the first begin at a line of the source
    size_t next = sizeof(piece) - reinterpret_cast<uintptr_t>(from) % shared_read_line;
    for (size_t at = 0; at < size;) {
        const size_t bytes = std::min(next, size - at);
        copy_from_shared(piece, from + at, bytes);
        f(at, static_cast<const uint8_t *>(piece), bytes);
        at += bytes;
        next = sizeof(piece);
    }
}

} // namespace renderer
