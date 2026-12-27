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

// Which attributes sceKernelCreateThread refuses to a game.
namespace thread_attr {

/// Bits that the console refuses to our measuring programs (every bit tried, twin6 and twin46, with and without options, the same under every SDK).
constexpr uint32_t REFUSED_TO_A_PROGRAM_OF_OURS = 0x05785FFF;

/// Bits of these that a game may have all the same. mono-vita.suprx, which every Unity game brings along, makes all its threads with 0x04000000
/// and an option { 0x1C, 0x10 }, and stops the game when it gets no thread; the console refuses that very call to a program without the rights of
/// a game. The others of the upper half are of the same kind, so they are not refused either: a refusal that is wrong ends the game, an
/// attribute that is let through only has no effect.
constexpr uint32_t RIGHTS_OF_A_GAME = 0xFFFF0000;

constexpr bool refused(const uint32_t attr) {
    return (attr & REFUSED_TO_A_PROGRAM_OF_OURS & ~RIGHTS_OF_A_GAME) != 0;
}

} // namespace thread_attr
