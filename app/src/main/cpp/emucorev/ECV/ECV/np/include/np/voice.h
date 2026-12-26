// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

#pragma once

#include <array>
#include <cstdint>

// The voice chat of a console nobody talks to: ports are made, joined, started and asked about after libvoice.suprx, what goes in is
// taken and nothing ever comes out.
namespace np {

struct Voice {
    enum Error : uint32_t {
        NOT_STARTED = 0x804E0801,
        ALREADY_STARTED = 0x804E0802,
        INVALID_ID = 0x804E0804,
        INVALID_ARGUMENT = 0x804E0805,
        UNKNOWN_PORT = 0x804E0807,
        NO_MORE_PORTS = 0x804E0808,
    };
    enum Type : int32_t { FREE = -1, IN_DEVICE, IN_PCM, IN_VOICE, OUT_PCM, OUT_VOICE, OUT_DEVICE };
    enum State : int32_t { IDLE = 0, READY = 1, RUNNING = 3 };
    static constexpr uint32_t MOST_PORTS = 0x40;

    struct Port {
        int32_t type = FREE;
        uint32_t bit_rate = 0;
        float volume = 1.f;
        uint16_t muted = 0;
        bool paused = false;
        uint64_t joined = 0; // bits of the ports on the other side

        bool in() const { return type <= IN_VOICE; }
    };

    bool inited = false, running = false;
    std::array<Port, MOST_PORTS> ports;

    uint32_t init() {
        if (inited)
            return ALREADY_STARTED;
        *this = {};
        inited = true;
        return 0;
    }
    uint32_t end() {
        if (!inited)
            return NOT_STARTED;
        *this = {};
        return 0;
    }
    uint32_t run(const bool on) {
        if (!inited)
            return NOT_STARTED;
        running = on;
        return 0;
    }
    uint32_t create(uint32_t &id, const Port &wanted) {
        if (!inited)
            return NOT_STARTED;
        if (wanted.type < IN_DEVICE || wanted.type > OUT_DEVICE)
            return INVALID_ARGUMENT;
        for (id = 0; id < MOST_PORTS; ++id) {
            if (ports[id].type == FREE) {
                ports[id] = wanted;
                return 0;
            }
        }
        return NO_MORE_PORTS;
    }
    // The port to work with, or the error.
    uint32_t find(const uint32_t id, Port *&port) {
        if (!inited)
            return NOT_STARTED;
        if (id >= MOST_PORTS)
            return INVALID_ID;
        port = &ports[id];
        return port->type == FREE ? UNKNOWN_PORT : 0;
    }
    uint32_t remove(const uint32_t id) {
        Port *port;
        if (const uint32_t error = find(id, port))
            return error;
        *port = {};
        for (Port &other : ports)
            other.joined &= ~(uint64_t{ 1 } << id);
        return 0;
    }
    uint32_t join(const uint32_t in, const uint32_t out, const bool on) {
        Port *from, *to;
        if (const uint32_t error = find(in, from))
            return error;
        if (const uint32_t error = find(out, to))
            return error;
        if (!from->in() || to->in() || (!on && !(from->joined >> out & 1)))
            return UNKNOWN_PORT;
        const uint64_t other = uint64_t{ 1 } << out, self = uint64_t{ 1 } << in;
        from->joined = on ? from->joined | other : from->joined & ~other;
        to->joined = on ? to->joined | self : to->joined & ~self;
        return 0;
    }
    int32_t state(const Port &port) const {
        return port.paused || !running ? IDLE : port.joined ? RUNNING : READY;
    }
};

} // namespace np
