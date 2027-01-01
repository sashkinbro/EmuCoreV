// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

#pragma once

#include <cstdint>
#include <cstring>

// near finds people and their gifts through a service of the console's shell. Here nobody was ever near, and that is an answer, not an
// error: libSceNearUtil.suprx has its lists as soon as it started, they are empty, and asked for their size it says 0. A game takes the
// answer itself for the size: with an error there Uncharted 1.03 went through two thousand million gifts and never showed a picture again.
namespace np::near {

enum Error : uint32_t {
    INVALID_ARGUMENT = 0x80104901,
    NOT_ENOUGH_MEMORY = 0x80104904,
    INVALID_ID = 0x80104912,
    NO_GIFT_TO_DELETE = 0x80104918,
    NOT_OPEN = 0x8010491B,
    UNKNOWN_GIFT = 0x8010491E,
    NO_SERVICE = 0x80104922,
    NEVER_FOUND_ANYBODY = 0x80104924,
    CANNOT_LAUNCH = 0x8010493C,
};

// How many there are (0), and as many as there is room for into the list: `room` is the room before and the number after, `list` the
// address of the list. Without room only the number is asked.
inline uint32_t list(uint32_t *room, const uint32_t *list) {
    if (!room || (*room && (!list || !*list)))
        return INVALID_ARGUMENT;
    *room = 0;
    return 0;
}

// The same since a point in time
inline uint32_t list_since(const void *since, uint32_t *room, const uint32_t *wanted) {
    return since ? list(room, wanted) : uint32_t(INVALID_ARGUMENT);
}

// A question about one discovered gift, answered into `out`
inline uint32_t gift(uint32_t id, const void *out) {
    return !out ? INVALID_ARGUMENT : !id ? INVALID_ID : UNKNOWN_GIFT;
}

inline uint32_t open(uint32_t id) {
    return id ? UNKNOWN_GIFT : INVALID_ID;
}

inline uint32_t read(const void *buffer, uint32_t size) {
    return size && !buffer ? INVALID_ARGUMENT : NOT_OPEN;
}

inline uint32_t remove_discovered(uint32_t id) {
    return id ? UNKNOWN_GIFT : NO_GIFT_TO_DELETE;
}

inline uint32_t convert(const void *param, const uint32_t *id) {
    return param && id ? UNKNOWN_GIFT : INVALID_ARGUMENT;
}

// The gift laid out by the player: there is none, and the console leaves the rest unwritten
inline uint32_t own_gift(const uint32_t *id) {
    return id ? 0 : uint32_t(INVALID_ARGUMENT);
}

inline uint32_t own_gift_status(uint32_t *status) {
    if (!status)
        return INVALID_ARGUMENT;
    *status = 0;
    return 0;
}

constexpr uint32_t my_status_size = 0x20;
inline uint32_t my_status(void *status) {
    if (!status)
        return INVALID_ARGUMENT;
    std::memset(status, 0, my_status_size);
    return 0;
}

inline uint32_t last_found(const void *time) {
    return time ? NEVER_FOUND_ANYBODY : INVALID_ARGUMENT;
}

// The end and a new look around name the title they are for
inline uint32_t named(const void *title) {
    return title ? 0 : uint32_t(INVALID_ARGUMENT);
}

// `memory` is what the title gives the library: an address and a size
inline uint32_t start(const void *title, const uint32_t *memory) {
    if (!title || !memory || !memory[0])
        return INVALID_ARGUMENT;
    return memory[1] < 0x40000 ? uint32_t(NOT_ENOUGH_MEMORY) : 0;
}

} // namespace np::near
