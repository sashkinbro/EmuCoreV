// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// The fingers on the screen (no emulator state, tested on the host). They come as events, the guest only sees them through the
// sampling of every vsync: a finger that goes down and up between two of them stays until it has been sampled once.

#include <hostio/hostio.h>

#include <cstdint>

namespace touch_front {

constexpr int MAX_FINGERS = 8;

struct Contacts {
    // touchID is the number the guest sees
    hostio::TouchFingerEvent finger[MAX_FINGERS] = {};
    hostio::TouchID device[MAX_FINGERS] = {};
    bool sampled[MAX_FINGERS] = {};
    bool released[MAX_FINGERS] = {};
    uint8_t count = 0;

    void clear() { *this = Contacts{}; }

    bool id_in_use(int id) const {
        for (int i = 0; i < count; ++i)
            if (finger[i].touchID == id)
                return true;
        return false;
    }

    // The contact this event belongs to; one that is already released only waits for its sampling
    int find(const hostio::TouchFingerEvent &event) const {
        for (int i = 0; i < count; ++i)
            if (!released[i] && finger[i].fingerID == event.fingerID && device[i] == event.touchID)
                return i;
        return -1;
    }

    void remove(int index) {
        for (int i = index + 1; i < count; ++i) {
            finger[i - 1] = finger[i];
            device[i - 1] = device[i];
            sampled[i - 1] = sampled[i];
            released[i - 1] = released[i];
        }
        --count;
    }
};

inline void move(Contacts &c, const hostio::TouchFingerEvent &event) {
    if (const int i = c.find(event); i >= 0) {
        const hostio::TouchID id = c.finger[i].touchID;
        c.finger[i] = event;
        c.finger[i].touchID = id;
    }
}

template <typename AllocId>
void press(Contacts &c, const hostio::TouchFingerEvent &event, int limit, AllocId &&alloc_id) {
    if (c.find(event) >= 0) {
        move(c, event);
        return;
    }
    if (c.count >= limit || c.count >= MAX_FINGERS)
        return;
    const auto id = alloc_id();
    c.finger[c.count] = event;
    c.finger[c.count].touchID = id;
    c.device[c.count] = event.touchID;
    c.sampled[c.count] = false;
    c.released[c.count] = false;
    ++c.count;
}

inline void release(Contacts &c, const hostio::TouchFingerEvent &event) {
    const int i = c.find(event);
    if (i < 0)
        return;
    if (c.sampled[i])
        c.remove(i);
    else
        c.released[i] = true;
}

// Once per vsync, after the sampling
inline void end_sampling(Contacts &c) {
    for (int i = c.count - 1; i >= 0; --i) {
        if (c.released[i])
            c.remove(i);
        else
            c.sampled[i] = true;
    }
}

} // namespace touch_front
