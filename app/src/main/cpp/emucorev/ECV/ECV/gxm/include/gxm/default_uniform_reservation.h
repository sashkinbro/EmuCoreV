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

// The reservation state of one default uniform ring of a GXM context, as libgxm 3.74 keeps it (vertex: context+0x228, ring cursor
// +0x1c, reserved pointer +0x27c; fragment: +0x48, +0x30, +0x9c):
//
//   sceGxmReserve{Vertex,Fragment}DefaultUniformBuffer   hands out align4(cursor) and stores it as the cursor; state 1 (reserved), or
//                                                        state 0 and a null buffer when the program has no default uniforms.
//                                                        The cursor does NOT move here.
//   sceGxmDraw*, MidSceneFlush, EndScene (both rings), VertexFence (vertex ring)
//                                                        in state 1: cursor = reserved pointer + default uniform size of the
//                                                        context's program at that moment, state 2 (consumed). Other states: nothing.
//   sceGxmSet{Vertex,Fragment}Program                    state 0 unless state 3 (also for the program that is already set).
//   sceGxmSet{Vertex,Fragment}DefaultUniformBuffer       state 3 (the guest owns the buffer; nothing is consumed).
//
// So a reservation the guest abandons (a program change, a user buffer) leaves the cursor where it was and the next reservation
// returns the same bytes, and a reservation used by several draws advances the ring once.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace gxm {

enum class ReservationState : uint8_t {
    none = 0,
    reserved = 1,
    consumed = 2,
    user_buffer = 3,
};

struct DefaultUniformReservation {
    ReservationState state = ReservationState::none;
    uint32_t reserved_offset = 0; // ring offset handed out by the last reservation (libgxm +0x27c / +0x9c)

    // a reservation of `size` bytes at `offset`; size 0 hands out nothing
    void reserve(uint32_t offset, size_t size) {
        reserved_offset = offset;
        state = size ? ReservationState::reserved : ReservationState::none;
    }

    // sceGxmSet{Vertex,Fragment}Program
    void program_set() {
        if (state != ReservationState::user_buffer)
            state = ReservationState::none;
    }

    // sceGxmSet{Vertex,Fragment}DefaultUniformBuffer
    void user_buffer_set() {
        state = ReservationState::user_buffer;
    }

    // Is there anything to consume? Only then is the context's program looked at: a game may release a program it drew with
    // and end a later scene with that program still set (Mortal Kombat after its intro videos).
    bool pending() const { return state == ReservationState::reserved; }

    // a draw / flush / scene end: the ring cursor to move to (reserved offset + `program_bytes`), when a reservation is pending
    std::optional<size_t> consume(size_t program_bytes) {
        if (!pending())
            return std::nullopt;
        state = ReservationState::consumed;
        return static_cast<size_t>(reserved_offset) + program_bytes;
    }
};

} // namespace gxm
