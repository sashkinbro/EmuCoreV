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

// The same variant for a half float surface: a picture laid over the scene by hand (smoke, fog, rays), o = s + dst * f.
//
// There a colour can be far above 1, and the difference of two large results says little about f. So f is not measured but derived from the
// program step by step (the slope of o over dst: a sum adds slopes, a product with something free scales them), and the same steps prove that
// the program is such a blend at all, whatever its values are: every channel of the result comes from the same channel of the old colour,
// and the old colour goes nowhere else. Saturating at the largest half is allowed on the way, as in fetch_add.h.
// False: it is no such program (the words are unchanged). write_mask: the channels the game writes, only they have to fit.
bool make_fetch_slope(std::vector<uint32_t> &words, uint32_t write_mask = 0xF);

} // namespace shader
