#pragma once

// Pure rear-panel contact bookkeeping (no emulator state), kept header-only so the host
// unit tests can compile it. Contacts arrive from the host UI as press/release events, but the
// guest only sees them through the per-vsync sampling in touch_vsync_update. A press+release that
// happens between two vsyncs must still be reported, and a game of 30 frames a second only looks at
// every other sampling: a press keeps the contact visible for MIN_SAMPLES of them even if it was released.

#include <touch/touch.h>

namespace touch_rear {

constexpr int SLOTS = 4;
constexpr unsigned char MIN_SAMPLES = 3; // as in front_contacts.h

struct Contacts {
    SceTouchReport report[SLOTS] = {};
    bool down[SLOTS] = {};
    unsigned char pending[SLOTS] = {}; // samplings it stays for at least

    bool any_active() const {
        for (int i = 0; i < SLOTS; ++i)
            if (down[i] || pending[i]) return true;
        return false;
    }

    bool id_in_use(int id) const {
        for (int i = 0; i < SLOTS; ++i)
            if ((down[i] || pending[i]) && report[i].id == id) return true;
        return false;
    }

    void clear() { *this = Contacts{}; }
};

// A press on a slot that is not currently down starts a new contact and takes a fresh ID from
// alloc_id; a press on a slot that is already down only moves it and keeps its ID.
template <typename AllocId>
void press(Contacts &c, int slot, SceInt16 x, SceInt16 y, AllocId &&alloc_id) {
    if (slot < 0 || slot >= SLOTS) return;
    if (!c.down[slot]) {
        c.report[slot].id = static_cast<SceUInt8>(alloc_id());
        c.down[slot] = true;
        c.pending[slot] = MIN_SAMPLES;
    } else if (c.pending[slot] == 0) {
        c.pending[slot] = 1; // the new place is seen
    }
    c.report[slot].x = x;
    c.report[slot].y = y;
}

inline void release(Contacts &c, int slot) {
    if (slot < 0 || slot >= SLOTS) return;
    c.down[slot] = false; // pending stays set so a quick tap is still reported
}

// Copies the contacts visible in this sampling into out (at most limit); returns the count.
inline unsigned sample(const Contacts &c, SceTouchReport *out, unsigned limit, SceUInt8 force) {
    unsigned n = 0;
    for (int i = 0; i < SLOTS && n < limit; ++i) {
        if (!c.down[i] && !c.pending[i]) continue;
        out[n] = c.report[i];
        out[n].force = force;
        ++n;
    }
    return n;
}

// Call once per vsync after sampling
inline void end_sampling(Contacts &c) {
    for (int i = 0; i < SLOTS; ++i)
        if (c.pending[i] > 0) --c.pending[i];
}

} // namespace touch_rear
