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

struct EmuEnvState;

// Which GXM calls can be done right inside the translated code. They only add commands to the list of their context. What stands in
// the way is a deferred context whose command memory runs out (it asks the game for more: guest code), and a default uniform
// buffer that the GPU still reads (the reservation waits). Both are looked up here ahead of the call; nothing is changed.
namespace gxm {

// The context has room for that many commands without asking the game
bool commands_fit(EmuEnvState &emuenv, uint32_t context_address, uint32_t commands);
// sceGxmReserve{Vertex,Fragment}DefaultUniformBuffer would neither wait nor ask the game
bool reservation_fits(EmuEnvState &emuenv, uint32_t context_address, bool vertex);

} // namespace gxm
