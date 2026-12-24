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

#include <mem/util.h>
#include <util/fs.h>

#include <vector>

struct MemState;

// A thread that translates guest code before the threads of the game come to it. The file keeps between runs where they went.
// Only where the JIT shares the code between threads (arm64); elsewhere this does nothing.
void start_translating_ahead(MemState &mem, bool cpu_opt, const fs::path &file);
// Addresses in a module that was just loaded; those of functions (odd: Thumb) are translated, others do no harm
void expect_functions(std::vector<Address> addresses);
// Before the memory of the guest goes away
void stop_translating_ahead();
