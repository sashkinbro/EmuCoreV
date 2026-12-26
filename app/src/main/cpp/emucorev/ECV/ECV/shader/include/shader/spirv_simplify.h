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

// The translator writes a program the way the USSE sees it: registers are arrays in memory, every instruction loads words from them, takes
// them apart into halves, and puts the result together again. The driver has to undo all of that, in the game, while the game waits, and it
// does not see through the packed halves at all.
//
// simplify_spirv() turns such a module into the plain program behind it. Values are followed per lane (a word, or one half of a word):
//  - the functions are put into the entry point, the registers become values, a lane nobody reads is never computed;
//  - what is known at translation time (literals, buffer addresses) is computed here;
//  - the same computation is done once;
//  - the range of every value is followed, so a half is saturated (the hardware never lets a finite result overflow) only where it can overflow
//    and where the difference between the largest half and infinity can be seen afterwards.

#include <cstdint>
#include <vector>

namespace shader {

struct SimplifyStats {
    uint32_t instructions_before = 0;
    uint32_t instructions_after = 0; // both without the declarations
    const char *refused = nullptr; // why the module was left alone
    uint32_t arrays_in_memory = 0; // register arrays the program reads at computed places that are still arrays
};

struct SimplifyOptions {
    uint32_t false_constants = 0; // bit n: the specialization constant with SpecId n is false in every pipeline made of this module
    // Textures of one descriptor set (bit n: binding n) that never return more than texture_limit in magnitude
    uint32_t bounded_set = ~0u;
    uint32_t bounded_bindings = 0;
    float texture_limit = 65504.0f;
    // and those of them whose texels all are within [0, 1]
    uint32_t unit_bindings = 0;
    // Inputs (bit n: location n) within [0, 1]: the vertex colours, which the hardware clamps
    uint32_t unit_inputs = 0;
    // SpecId of the specialization constant that is true where the colour goes, unblended, to an attachment of 8-bit unorm channels: the
    // attachment rounds as the program does right before the store. A select by this constant between the stored colour and itself gets the
    // colour before that rounding as its first choice.
    uint32_t rounding_target_constant = ~0u;
    // Take register arrays apart that are only read at computed places: a row is read from where it came from (a uniform buffer, constants).
    // That reads the buffer at a computed place, so make_draw_constants() has to be done before.
    bool split_arrays = false;
};

// false: the module has something the pass does not know; it is unchanged
bool simplify_spirv(std::vector<uint32_t> &code, const SimplifyOptions &options = {}, SimplifyStats *stats = nullptr);

} // namespace shader
