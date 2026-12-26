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

namespace Dynarmic::IR {
class Block;
}

namespace Dynarmic::Backend::Arm64 {

// Puts operations together that ARM64 has one instruction for, most of them on vectors. Leaves the parts to the dead code elimination.
// default_nan: the guest has set FPSCR.DN, so every NaN a scalar operation gives is the same one
void CombineVectorOperations(IR::Block& block, bool default_nan);

}  // namespace Dynarmic::Backend::Arm64
