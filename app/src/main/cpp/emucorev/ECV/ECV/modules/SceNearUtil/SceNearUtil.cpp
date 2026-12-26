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

// near finds people and their gifts through a service of the console's shell and the network. Here nobody was ever near: the library
// starts, and every question gets the answer of libSceNearUtil.suprx on a console whose near never ran.
enum NearError : uint32_t {
    NEAR_NO_GIFT_TO_DELETE = 0x80104918,
    NEAR_NOT_OPEN = 0x8010491B,
    NEAR_UNKNOWN_GIFT = 0x8010491E,
    NEAR_NO_SERVICE = 0x80104922,
    NEAR_NEVER_FOUND_ANYBODY = 0x80104924,
    NEAR_NO_DATA = 0x80104939,
    NEAR_CANNOT_LAUNCH = 0x8010493C,
};

EXPORT(int, sceNearCloseDiscoveredGiftImage) {
    return RET_ERROR(NEAR_NOT_OPEN);
}

EXPORT(int, sceNearCloseReceivedGiftData) {
    return RET_ERROR(NEAR_NOT_OPEN);
}

EXPORT(int, sceNearConvertDiscoveredGiftParam) {
    return RET_ERROR(NEAR_UNKNOWN_GIFT);
}

EXPORT(int, sceNearDeleteDiscoveredGift) {
    return RET_ERROR(NEAR_UNKNOWN_GIFT);
}

EXPORT(int, sceNearDeleteGift) {
    return RET_ERROR(NEAR_NO_GIFT_TO_DELETE);
}

EXPORT(int, sceNearFinalize) {
    return 0;
}

EXPORT(int, sceNearFinalizeAndLaunchNearApp) {
    return RET_ERROR(NEAR_CANNOT_LAUNCH);
}

EXPORT(int, sceNearGetDiscoveredGiftInfo) {
    return RET_ERROR(NEAR_UNKNOWN_GIFT);
}

EXPORT(int, sceNearGetDiscoveredGiftSender) {
    return RET_ERROR(NEAR_UNKNOWN_GIFT);
}

EXPORT(int, sceNearGetDiscoveredGiftStatus) {
    return RET_ERROR(NEAR_UNKNOWN_GIFT);
}

EXPORT(int, sceNearGetDiscoveredGifts) {
    return RET_ERROR(NEAR_NO_DATA);
}

EXPORT(int, sceNearGetGift) {
    return RET_ERROR(NEAR_NO_DATA);
}

EXPORT(int, sceNearGetGiftStatus) {
    return RET_ERROR(NEAR_NO_DATA);
}

EXPORT(int, sceNearGetLastNeighborFoundDateTime) {
    return RET_ERROR(NEAR_NEVER_FOUND_ANYBODY);
}

EXPORT(int, sceNearGetMyStatus) {
    return RET_ERROR(NEAR_NO_DATA);
}

EXPORT(int, sceNearGetNeighbors) {
    return RET_ERROR(NEAR_NO_DATA);
}

EXPORT(int, sceNearGetNewNeighbors) {
    return RET_ERROR(NEAR_NO_DATA);
}

EXPORT(int, sceNearGetRecentNeighbors) {
    return RET_ERROR(NEAR_NO_DATA);
}

EXPORT(int, sceNearIgnoreDiscoveredGift) {
    return RET_ERROR(NEAR_UNKNOWN_GIFT);
}

EXPORT(int, sceNearInitialize) {
    return 0; // nothing to start
}

EXPORT(int, sceNearLaunchNearAppForDownload) {
    return RET_ERROR(NEAR_CANNOT_LAUNCH);
}

EXPORT(int, sceNearLaunchNearAppForUpdate) {
    return RET_ERROR(NEAR_CANNOT_LAUNCH);
}

EXPORT(int, sceNearOpenDiscoveredGiftImage) {
    return RET_ERROR(NEAR_UNKNOWN_GIFT);
}

EXPORT(int, sceNearOpenReceivedGiftData) {
    return RET_ERROR(NEAR_UNKNOWN_GIFT);
}

EXPORT(int, sceNearReadDiscoveredGiftImage) {
    return RET_ERROR(NEAR_NOT_OPEN);
}

EXPORT(int, sceNearReadReceivedGiftData) {
    return RET_ERROR(NEAR_NOT_OPEN);
}

EXPORT(int, sceNearRefresh) {
    return RET_ERROR(NEAR_NO_SERVICE);
}

EXPORT(int, sceNearSetGift) {
    return RET_ERROR(NEAR_NO_SERVICE);
}

EXPORT(int, sceNearSetGift2) {
    return RET_ERROR(NEAR_NO_SERVICE);
}
