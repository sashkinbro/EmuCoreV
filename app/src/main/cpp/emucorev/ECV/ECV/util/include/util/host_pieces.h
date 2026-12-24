// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// Guest pages may be closed at any moment until somebody touches them (mem/functions.h add_protect, close_pages). The kernel does not run
// into that trap: a system call that is given such memory fails or stops half way. Opening the pages before does not help, as the render
// thread may close them again before the call gets there. So system calls only ever see memory of the host, and the guest's bytes are
// copied by the CPU.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace host_pieces {

constexpr size_t piece_size = 256 * 1024;

inline uint8_t *piece() {
    thread_local const std::unique_ptr<uint8_t[]> memory = std::make_unique_for_overwrite<uint8_t[]>(piece_size);
    return memory.get();
}

// `read(to, size)` gives the number of bytes it has put there; less than asked for ends it
template <typename Read>
size_t read(void *guest, const size_t size, Read &&read) {
    size_t done = 0;
    while (done < size) {
        const size_t wanted = std::min(size - done, piece_size);
        const size_t got = read(piece(), wanted);
        std::memcpy(static_cast<uint8_t *>(guest) + done, piece(), got);
        done += got;
        if (got < wanted)
            break;
    }
    return done;
}

// `write(from, size)` gives the number of bytes it has taken; less than offered ends it
template <typename Write>
size_t write(const void *guest, const size_t size, Write &&write) {
    size_t done = 0;
    while (done < size) {
        const size_t offered = std::min(size - done, piece_size);
        std::memcpy(piece(), static_cast<const uint8_t *>(guest) + done, offered);
        const size_t taken = write(static_cast<const uint8_t *>(piece()), offered);
        done += taken;
        if (taken < offered)
            break;
    }
    return done;
}

// For what has to go in one call (packets): memory of the host for all of it
class Whole {
public:
    explicit Whole(const size_t size) {
        if (size > piece_size)
            large = std::make_unique_for_overwrite<uint8_t[]>(size);
        bytes = large ? large.get() : piece();
    }
    uint8_t *data() const { return bytes; }

private:
    std::unique_ptr<uint8_t[]> large;
    uint8_t *bytes = nullptr;
};

} // namespace host_pieces
