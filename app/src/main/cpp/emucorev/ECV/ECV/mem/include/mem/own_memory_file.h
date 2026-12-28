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

/**
 * Opens the file of the process's own memory. Android gives /proc/self/mem of an ordinary installed app to root: only a process that may
 * be "dumped" (a debuggable or profileable build) owns it. So a release build has to ask for that for the moment of the open, as the C
 * library does for its crash reports; the open file goes on working when the protection is back.
 *
 * `System`: int open() (-1: refused), int dumpable() (-1: unknown), bool set_dumpable(int).
 */
template <typename System>
int open_own_memory(System &&system) {
    if (const int file = system.open(); file >= 0)
        return file;
    const int before = system.dumpable();
    if (before < 0 || before == 1 || !system.set_dumpable(1))
        return -1;
    const int file = system.open();
    system.set_dumpable(0); // the kernel takes only 0 and 1 from us, and any state but 1 protects like 0
    return file;
}
