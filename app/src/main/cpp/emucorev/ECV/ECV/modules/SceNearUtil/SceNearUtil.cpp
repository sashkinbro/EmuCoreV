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

EXPORT(int, sceNearCloseDiscoveredGiftImage) {
    return static_cast<int>(near::NOT_OPEN);
}

EXPORT(int, sceNearCloseReceivedGiftData) {
    return static_cast<int>(near::NOT_OPEN);
}

EXPORT(int, sceNearConvertDiscoveredGiftParam, const void *param, uint32_t *id) {
    return static_cast<int>(near::convert(param, id));
}

EXPORT(int, sceNearDeleteDiscoveredGift, uint32_t id) {
    return static_cast<int>(near::remove_discovered(id));
}

EXPORT(int, sceNearDeleteGift) {
    return static_cast<int>(near::NO_GIFT_TO_DELETE);
}

EXPORT(int, sceNearFinalize, const void *title) {
    return static_cast<int>(near::named(title));
}

EXPORT(int, sceNearFinalizeAndLaunchNearApp) {
    return static_cast<int>(near::CANNOT_LAUNCH);
}

EXPORT(int, sceNearGetDiscoveredGiftInfo, uint32_t id, void *info) {
    return static_cast<int>(near::gift(id, info));
}

EXPORT(int, sceNearGetDiscoveredGiftSender, uint32_t id, void *sender) {
    return static_cast<int>(near::gift(id, sender));
}

EXPORT(int, sceNearGetDiscoveredGiftStatus, uint32_t id, uint32_t *status) {
    return static_cast<int>(near::gift(id, status));
}

EXPORT(int, sceNearGetDiscoveredGifts, uint32_t *count, const uint32_t *list) {
    return static_cast<int>(near::list(count, list));
}

EXPORT(int, sceNearGetGift, uint32_t *id) {
    return static_cast<int>(near::own_gift(id));
}

EXPORT(int, sceNearGetGiftStatus, uint32_t id, uint32_t *status) {
    return static_cast<int>(near::own_gift_status(status));
}

EXPORT(int, sceNearGetLastNeighborFoundDateTime, void *time) {
    return static_cast<int>(near::last_found(time));
}

EXPORT(int, sceNearGetMyStatus, void *status) {
    return static_cast<int>(near::my_status(status));
}

EXPORT(int, sceNearGetNeighbors, uint32_t *count, const uint32_t *list) {
    return static_cast<int>(near::list(count, list));
}

EXPORT(int, sceNearGetNewNeighbors, const void *since, uint32_t *count, const uint32_t *list) {
    return static_cast<int>(near::list_since(since, count, list));
}

EXPORT(int, sceNearGetRecentNeighbors, const void *since, uint32_t *count, const uint32_t *list) {
    return static_cast<int>(near::list_since(since, count, list));
}

EXPORT(int, sceNearIgnoreDiscoveredGift, uint32_t id) {
    return static_cast<int>(near::remove_discovered(id));
}

EXPORT(int, sceNearInitialize, const void *title, const uint32_t *memory) {
    return static_cast<int>(near::start(title, memory));
}

EXPORT(int, sceNearLaunchNearAppForDownload) {
    return static_cast<int>(near::CANNOT_LAUNCH);
}

EXPORT(int, sceNearLaunchNearAppForUpdate) {
    return static_cast<int>(near::CANNOT_LAUNCH);
}

EXPORT(int, sceNearOpenDiscoveredGiftImage, uint32_t id) {
    return static_cast<int>(near::open(id));
}

EXPORT(int, sceNearOpenReceivedGiftData, uint32_t id) {
    return static_cast<int>(near::open(id));
}

EXPORT(int, sceNearReadDiscoveredGiftImage, int handle, void *buffer, uint32_t size) {
    return static_cast<int>(near::read(buffer, size));
}

EXPORT(int, sceNearReadReceivedGiftData, int handle, void *buffer, uint32_t size) {
    return static_cast<int>(near::read(buffer, size));
}

EXPORT(int, sceNearRefresh, const void *title) {
    return static_cast<int>(near::named(title));
}

EXPORT(int, sceNearSetGift) {
    return static_cast<int>(near::NO_SERVICE);
}

EXPORT(int, sceNearSetGift2) {
    return static_cast<int>(near::NO_SERVICE);
}
