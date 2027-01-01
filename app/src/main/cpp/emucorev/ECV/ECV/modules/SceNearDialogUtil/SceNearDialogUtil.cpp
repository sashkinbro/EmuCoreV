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

#include <np/near.h>

namespace near = np::near;

EXPORT(int, sceNearDialogAbort) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceNearDialogGetResult) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceNearDialogGetStatus) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceNearDialogInit) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceNearDialogTerm) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceNearUtilityCloseDiscoveredGiftImage) {
    return static_cast<int>(near::NOT_OPEN);
}

EXPORT(int, sceNearUtilityCloseReceivedGiftData) {
    return static_cast<int>(near::NOT_OPEN);
}

EXPORT(int, sceNearUtilityConvertDiscoveredGiftParam, const void *param, uint32_t *id) {
    return static_cast<int>(near::convert(param, id));
}

EXPORT(int, sceNearUtilityDeleteDiscoveredGift, uint32_t id) {
    return static_cast<int>(near::remove_discovered(id));
}

EXPORT(int, sceNearUtilityDeleteGift) {
    return static_cast<int>(near::NO_GIFT_TO_DELETE);
}

EXPORT(int, sceNearUtilityFinalize, const void *title) {
    return static_cast<int>(near::named(title));
}

EXPORT(int, sceNearUtilityGetDiscoveredGiftInfo, uint32_t id, void *info) {
    return static_cast<int>(near::gift(id, info));
}

EXPORT(int, sceNearUtilityGetDiscoveredGiftSender, uint32_t id, void *sender) {
    return static_cast<int>(near::gift(id, sender));
}

EXPORT(int, sceNearUtilityGetDiscoveredGiftStatus, uint32_t id, uint32_t *status) {
    return static_cast<int>(near::gift(id, status));
}

EXPORT(int, sceNearUtilityGetDiscoveredGifts, uint32_t *count, const uint32_t *list) {
    return static_cast<int>(near::list(count, list));
}

EXPORT(int, sceNearUtilityGetGift, uint32_t *id) {
    return static_cast<int>(near::own_gift(id));
}

EXPORT(int, sceNearUtilityGetGiftStatus, uint32_t id, uint32_t *status) {
    return static_cast<int>(near::own_gift_status(status));
}

EXPORT(int, sceNearUtilityGetLastNeighborFoundDateTime, void *time) {
    return static_cast<int>(near::last_found(time));
}

EXPORT(int, sceNearUtilityGetMyStatus, void *status) {
    return static_cast<int>(near::my_status(status));
}

EXPORT(int, sceNearUtilityGetNeighbors, uint32_t *count, const uint32_t *list) {
    return static_cast<int>(near::list(count, list));
}

EXPORT(int, sceNearUtilityGetNewNeighbors, const void *since, uint32_t *count, const uint32_t *list) {
    return static_cast<int>(near::list_since(since, count, list));
}

EXPORT(int, sceNearUtilityGetRecentNeighbors, const void *since, uint32_t *count, const uint32_t *list) {
    return static_cast<int>(near::list_since(since, count, list));
}

EXPORT(int, sceNearUtilityIgnoreDiscoveredGift, uint32_t id) {
    return static_cast<int>(near::remove_discovered(id));
}

EXPORT(int, sceNearUtilityInitialize, const void *title, const uint32_t *memory) {
    return static_cast<int>(near::start(title, memory));
}

EXPORT(int, sceNearUtilityLaunchNearAppForDownload) {
    return static_cast<int>(near::CANNOT_LAUNCH);
}

EXPORT(int, sceNearUtilityLaunchNearAppForUpdate) {
    return static_cast<int>(near::CANNOT_LAUNCH);
}

EXPORT(int, sceNearUtilityOpenDiscoveredGiftImage, uint32_t id) {
    return static_cast<int>(near::open(id));
}

EXPORT(int, sceNearUtilityOpenReceivedGiftData, uint32_t id) {
    return static_cast<int>(near::open(id));
}

EXPORT(int, sceNearUtilityReadDiscoveredGiftImage, int handle, void *buffer, uint32_t size) {
    return static_cast<int>(near::read(buffer, size));
}

EXPORT(int, sceNearUtilityReadReceivedGiftData, int handle, void *buffer, uint32_t size) {
    return static_cast<int>(near::read(buffer, size));
}

EXPORT(int, sceNearUtilityRefresh, const void *title) {
    return static_cast<int>(near::named(title));
}

EXPORT(int, sceNearUtilitySetGift) {
    return static_cast<int>(near::NO_SERVICE);
}

EXPORT(int, sceNearUtilitySetGift2) {
    return static_cast<int>(near::NO_SERVICE);
}
