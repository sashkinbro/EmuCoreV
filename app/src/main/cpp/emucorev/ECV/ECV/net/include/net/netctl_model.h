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

// SceNetCtl of a Vita whose infrastructure (Wi-Fi access point) connection follows the host's Internet
// connection (net/host_network.h) and that is signed out of PSN.
// Header-only and free of emulator state so the host tests (app/src/test/core-host) drive it.
//
//  - sceNetCtlInit once, a second init before sceNetCtlTerm is NOT_TERMINATED, every other call
//    before init is NOT_INITIALIZED;
//  - the infrastructure ("Inet") state is IPOBTAINED while the host is online and DISCONNECTED otherwise;
//    every change after init is delivered once to every Inet handler on the next sceNetCtlCheckCallback
//    (IPOBTAINED when the connection comes up, DISCONNECTED when it goes away);
//  - Inet information needs a connection: offline, sceNetCtlInetGetInfo answers NOT_CONNECTED for a valid
//    code;
//  - the ad hoc side (local play) keeps working; its state changes are delivered once to every ad hoc
//    handler on the next sceNetCtlCheckCallback.
// Which errors answer an offline query (NOT_CONNECTED, ID_NOT_FOUND for an unused slot) follows the
// error names of the firmware's SceNetCtl error table; the exact firmware choice per call is not
// recovered yet (provisional).

#include <array>
#include <cstdint>
#include <vector>

namespace netctl {

enum Error : uint32_t {
    ERROR_NOT_INITIALIZED = 0x80412101,
    ERROR_NOT_TERMINATED = 0x80412102,
    ERROR_CALLBACK_MAX = 0x80412103,
    ERROR_ID_NOT_FOUND = 0x80412104,
    ERROR_INVALID_ID = 0x80412105,
    ERROR_INVALID_CODE = 0x80412106,
    ERROR_INVALID_ADDR = 0x80412107,
    ERROR_NOT_CONNECTED = 0x80412108,
};

// SceNetCtlState / SceNetCtlEventType values
enum State : int { STATE_DISCONNECTED = 0, STATE_CONNECTING = 1, STATE_IPOBTAINING = 2, STATE_IPOBTAINED = 3 };
enum Event : int { EVENT_NONE = 0, EVENT_DISCONNECTED = 1, EVENT_DISCONNECT_REQ_FINISHED = 2, EVENT_IPOBTAINED = 3 };

// SCE_NETCTL_INFO_GET_CNF_NAME .. SCE_NETCTL_INFO_GET_HTTP_PROXY_PORT
constexpr int INFO_CODE_FIRST = 1;
constexpr int INFO_CODE_LAST = 22;

constexpr int CALLBACK_MAX = 8;

struct Handler {
    uint32_t pc = 0;
    uint32_t arg = 0;
};

// One handler table (Inet or ad hoc): ids are slot indices, the lowest free slot is reused.
class HandlerTable {
public:
    // returns 0 and the id, or an error
    uint32_t add(uint32_t pc, uint32_t arg, int &cid) {
        for (int i = 0; i < CALLBACK_MAX; i++) {
            if (slots_[i].pc == 0) {
                slots_[i] = { pc, arg };
                cid = i;
                return 0;
            }
        }
        return ERROR_CALLBACK_MAX;
    }

    uint32_t remove(int cid) {
        if (cid < 0 || cid >= CALLBACK_MAX)
            return ERROR_INVALID_ID;
        if (slots_[cid].pc == 0)
            return ERROR_ID_NOT_FOUND;
        slots_[cid] = {};
        return 0;
    }

    void clear() { slots_.fill({}); }
    void set(const std::array<Handler, CALLBACK_MAX> &slots) { slots_ = slots; }

    const std::array<Handler, CALLBACK_MAX> &slots() const { return slots_; }

private:
    std::array<Handler, CALLBACK_MAX> slots_{};
};

struct Invocation {
    uint32_t pc;
    int event;
    uint32_t arg;
};

class Model {
public:
    uint32_t init() {
        if (inited_)
            return ERROR_NOT_TERMINATED;
        inet.clear();
        adhoc.clear();
        adhoc_event_ = EVENT_NONE;
        adhoc_notified_ = EVENT_NONE;
        inet_event_ = EVENT_NONE;
        inited_ = true;
        return 0;
    }

    void term() {
        inited_ = false;
        inet.clear();
        adhoc.clear();
        adhoc_event_ = EVENT_NONE;
        adhoc_notified_ = EVENT_NONE;
        inet_event_ = EVENT_NONE;
    }

    bool inited() const { return inited_; }

    // The host connection as of now; a change while inited queues the Inet event for the next check.
    void set_inet_connected(bool connected) {
        if (connected == inet_connected_)
            return;
        inet_connected_ = connected;
        if (inited_)
            inet_event_ = connected ? EVENT_IPOBTAINED : EVENT_DISCONNECTED;
    }

    bool inet_connected() const { return inet_connected_; }

    int inet_state() const { return inet_connected_ ? STATE_IPOBTAINED : STATE_DISCONNECTED; }

    // 0 when the caller may answer `code` from the connection's information, else the error.
    uint32_t inet_get_info(int code) const {
        if (code < INFO_CODE_FIRST || code > INFO_CODE_LAST)
            return ERROR_INVALID_CODE;
        return inet_connected_ ? 0 : ERROR_NOT_CONNECTED;
    }

    // An ad hoc state change (from the ad hoc service) to deliver on the next check.
    void post_adhoc_event(int event) { adhoc_event_ = event; }

    // sceNetCtlCheckCallback: the handler calls due now, Inet handlers first, each table in slot order.
    // Every event is delivered once.
    std::vector<Invocation> check_callback() {
        std::vector<Invocation> calls;
        if (inet_event_ != EVENT_NONE) {
            for (const Handler &h : inet.slots()) {
                if (h.pc != 0)
                    calls.push_back({ h.pc, inet_event_, h.arg });
            }
            inet_event_ = EVENT_NONE;
        }
        if (adhoc_event_ != EVENT_NONE && adhoc_event_ != adhoc_notified_) {
            for (const Handler &h : adhoc.slots()) {
                if (h.pc != 0)
                    calls.push_back({ h.pc, adhoc_event_, h.arg });
            }
            adhoc_notified_ = adhoc_event_;
        }
        return calls;
    }

    // A quick save carries this. The connection itself is the host's and stays as it is.
    struct Saved {
        bool inited = false;
        std::array<Handler, CALLBACK_MAX> inet{}, adhoc{};
        int inet_event = EVENT_NONE, adhoc_event = EVENT_NONE, adhoc_notified = EVENT_NONE;
    };
    Saved save() const { return { inited_, inet.slots(), adhoc.slots(), inet_event_, adhoc_event_, adhoc_notified_ }; }
    void restore(const Saved &saved) {
        inited_ = saved.inited;
        inet.set(saved.inet);
        adhoc.set(saved.adhoc);
        inet_event_ = saved.inet_event;
        adhoc_event_ = saved.adhoc_event;
        adhoc_notified_ = saved.adhoc_notified;
    }

    HandlerTable inet;
    HandlerTable adhoc;

private:
    bool inited_ = false;
    bool inet_connected_ = false;
    int inet_event_ = EVENT_NONE;
    int adhoc_event_ = EVENT_NONE;
    int adhoc_notified_ = EVENT_NONE;
};

// Without an access point (host offline) the only route of an Internet socket is the loopback interface
// (127.0.0.0/8; 0.0.0.0 as a destination is the local host). `s_addr` is in network byte order.
inline bool offline_route_exists(uint32_t s_addr) {
    const uint8_t *bytes = reinterpret_cast<const uint8_t *>(&s_addr);
    return bytes[0] == 127 || s_addr == 0;
}

} // namespace netctl
