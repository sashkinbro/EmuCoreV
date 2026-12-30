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

namespace renderer::vulkan {

// Readable memory behind every guest range the shaders see (the ranges are buffers of their own, behind the last byte there is nothing).
//
// A Mali shades vertices in groups of four neighbours, also the neighbours no index of the draw names. What stands there is not a vertex
// of this mesh, and a skinned mesh takes the number of a bone from it: any byte, times the size of a matrix, added to the address of the
// palette. The result of that vertex is thrown away, the read is not: where the palette lies at the end of a range it left the buffer and
// the GPU was lost (Dead or Alive 5, main menu: four bones 240 bytes before the end). The numbers of bones are bytes, and of the programs of
// the games looked at none takes a step above 64 bytes from one bone to the next: 256 bytes leave room.
constexpr uint32_t mapped_tail_bone_numbers = 256;
constexpr uint32_t mapped_tail_bone_bytes = 256;
constexpr uint32_t mapped_tail_bytes = mapped_tail_bone_numbers * mapped_tail_bone_bytes;

// The size of the buffer behind a guest range of `size` bytes that begins `offset` bytes into the buffer
constexpr uint64_t mapped_buffer_bytes(const uint32_t size, const uint32_t offset = 0) {
    return static_cast<uint64_t>(offset) + size + mapped_tail_bytes;
}

} // namespace renderer::vulkan
