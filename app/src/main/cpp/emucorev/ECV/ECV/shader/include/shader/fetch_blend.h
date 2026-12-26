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

// The two-source variant of a program that blends by itself (see fetch_lift.h): o = s + dst * f.
//
// Everything that depends on the fetched colour is computed twice, once for a colour of 0 and once for a colour of 1. The first result is s,
// the difference of the two is f. s goes to the program's own output, f to a second source of the same attachment (location 0, index 1),
// and the blend unit does s * ONE + dst * SRC1. The rest of the program (textures, varyings, discards) is not repeated.

#include <cstdint>
#include <vector>

namespace shader {

// words: a translated and simplified fragment program (spirv_simplify.h) with its fetch read from the float subpass input. False: the
// program uses the colour in a way that cannot be doubled; the words are unchanged. Whether the result draws the same picture is what
// FetchLiftModule::evaluate proves for a draw.
// watched: the program also compares, for every fragment, what the blend unit makes of s and f with s + dst * f. Where they differ by more than
// half a step of an 8-bit channel it writes 1 to the word at RenderFragUniformBlock::watch_address (channels outside of watch_mask are not
// looked at). Only for programs that end where they have written their colour.
bool make_fetch_blend(std::vector<uint32_t> &words, bool watched = false);

} // namespace shader
