// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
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

#include <module/module.h>

// The shell's event delivery (PS button, power, USB) and its locks guard the system UI around an
// application; the emulated console has no such UI in the guest's process, so registering, locking and
// unlocking always succeed (the firmware answers 0 for a valid call).
EXPORT(int, sceShellUtilInitEvents, int unk) {
    return 0;
}

EXPORT(int, sceShellUtilLock, uint32_t type) {
    return 0;
}

EXPORT(int, sceShellUtilRegisterEventHandler) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceShellUtilRequestLaunchApp) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceShellUtilUnlock, uint32_t type) {
    return 0;
}
