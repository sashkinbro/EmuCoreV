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

// The box of messages of the PlayStation Network: always empty here.
constexpr uint32_t SCE_NP_MESSAGE_ERROR_INVALID_ARGUMENT = 0x80551E03;

EXPORT(int, sceNpMessageAbort) {
    return 0;
}

EXPORT(int, sceNpMessageGetAttachedData) {
    return RET_ERROR(SCE_NP_MESSAGE_ERROR_INVALID_ARGUMENT); // PROVISIONAL: no message has this number
}

EXPORT(int, sceNpMessageGetMessage) {
    return RET_ERROR(SCE_NP_MESSAGE_ERROR_INVALID_ARGUMENT); // PROVISIONAL: no message has this number
}

EXPORT(int, sceNpMessageGetMessageEntries, int start, int most, void *entries, uint32_t *count) {
    if (start < 0 || most <= 0 || most > 50 || !entries || !count)
        return RET_ERROR(SCE_NP_MESSAGE_ERROR_INVALID_ARGUMENT);
    *count = 0;
    return 0;
}

EXPORT(int, sceNpMessageGetMessageEntry) {
    return RET_ERROR(SCE_NP_MESSAGE_ERROR_INVALID_ARGUMENT); // PROVISIONAL: no message has this number
}

EXPORT(int, sceNpMessageGetMessageEntryCount, uint32_t type, uint32_t *count) {
    if (!type || !count)
        return RET_ERROR(SCE_NP_MESSAGE_ERROR_INVALID_ARGUMENT);
    *count = 0;
    return 0;
}

EXPORT(int, sceNpMessageInit) {
    return 0;
}

EXPORT(int, sceNpMessageInitWithParam) {
    return 0;
}

EXPORT(int, sceNpMessageSetAttachedDataUsedFlag) {
    return RET_ERROR(SCE_NP_MESSAGE_ERROR_INVALID_ARGUMENT); // PROVISIONAL: no message has this number
}

EXPORT(int, sceNpMessageSyncMessage) {
    return 0;
}

EXPORT(int, sceNpMessageTerm) {
    return 0;
}
