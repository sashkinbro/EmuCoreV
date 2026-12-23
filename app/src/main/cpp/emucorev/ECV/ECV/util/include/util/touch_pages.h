// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// Guest pages may be closed until somebody looks at them (mem/functions.h add_protect). The kernel does not run into that trap: a system call
// that is given such memory just fails. So look at every page before.

#include <cstddef>
#include <cstdint>

inline void touch_pages_for_reading(const void *data, size_t size) {
    constexpr size_t smallest_page = 4096;
    const volatile uint8_t *const bytes = static_cast<const volatile uint8_t *>(data);
    if (!bytes || size == 0)
        return;
    for (size_t i = 0; i < size; i += smallest_page)
        static_cast<void>(bytes[i]);
    static_cast<void>(bytes[size - 1]);
}
