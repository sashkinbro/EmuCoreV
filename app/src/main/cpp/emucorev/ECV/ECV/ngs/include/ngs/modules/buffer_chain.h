// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#pragma once

#include <cstdint>

namespace ngs {

/// A voice that has not played anything yet and stands at an empty buffer: the number of the buffer it begins with instead, or -1.
/// FMOD puts such a buffer in front of every stream that loops from its beginning (the part before the loop, 0 bytes). The console
/// tells the game "swapped" and plays the next buffer in the same update, whether the empty one has an address or not; it does not
/// when the empty one is to be repeated, or when the next one is empty too (twin57 player, twin58 ATRAC9).
template <typename Buffer>
int32_t begin_behind_empty_buffer(const Buffer *buffers, const int32_t count, const int32_t current) {
    if (current < 0 || current >= count || buffers[current].bytes_count != 0 || buffers[current].loop_count != 0)
        return -1;
    const int32_t next = buffers[current].next_buffer_index;
    if (next < 0 || next >= count || !buffers[next].buffer || buffers[next].bytes_count <= 0)
        return -1;
    return next;
}

} // namespace ngs
