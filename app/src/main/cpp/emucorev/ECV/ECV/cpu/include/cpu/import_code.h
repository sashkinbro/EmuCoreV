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

#include <array>
#include <cstdint>

// How the JIT does a call of an imported function. On the console many of them are a few instructions of a library in user mode, so they
// become exactly that in the middle of the game's code.

struct ImportStep {
    enum class Op : uint8_t {
        load8, // value = memory[value + operand]
        load16,
        load32,
        shift_left,
        shift_right,
        bit_and,
        store_arg1, // memory[value + operand] = r1
        thread_id, // value = id of the calling thread
    };
    Op op;
    uint32_t operand = 0;
};

// The value starts as r0 and ends there (returns) or is dropped.
struct ImportBody {
    std::array<ImportStep, 3> steps;
    uint8_t step_count;
    bool returns = true;
};

struct ImportCode {
    const ImportBody *body = nullptr;
    int leaf = -1; // >= 0: a host function that runs without leaving the JIT (CPUState::svc_in_place gets the number)
};

using ImportCodeFn = ImportCode (*)(uint32_t nid);

// Null: every import leaves the JIT. To be set while no guest code runs.
void set_import_code(ImportCodeFn fn);

// CPUState::svc of a leaf import
constexpr uint32_t LEAF_SVC = 0x80000000;
