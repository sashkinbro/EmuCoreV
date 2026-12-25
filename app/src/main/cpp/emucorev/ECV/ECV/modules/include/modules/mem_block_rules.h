// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>

// The sizes of SceKernelAllocMemBlockOpt the console takes: the structure grew with the SDKs and a program gives the size of its own
// (every size from 0 to 128 tried on a console, lab program twin30). Name, attributes and alignment are in all of them.
constexpr bool mem_block_options_size_is_known(const uint32_t size) {
    return size == 20 || size == 56 || size == 60 || size == 64;
}
