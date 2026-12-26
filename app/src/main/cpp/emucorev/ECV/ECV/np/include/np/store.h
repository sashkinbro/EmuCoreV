// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// The requests of the library that asks the PlayStation Store for goods and prices (SceNpCommerce2). A game makes its only context, a
// request in it, starts the request and fetches the answer, which waits until there is one. There is no store here, so every answer is the
// error the caller names. The order of the checks, the numbers and the errors are those of np_commerce2.suprx.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

namespace np {

enum StoreError : uint32_t {
    STORE_NOT_INITIALIZED = 0x80550F01,
    STORE_ALREADY_INITIALIZED = 0x80550F02,
    STORE_INVALID_ARGUMENT = 0x80550F03,
    STORE_UNSUPPORTED_VERSION = 0x80550F04,
    STORE_TOO_MANY_CONTEXTS = 0x80550F05,
    STORE_UNKNOWN_CONTEXT = 0x80550F0C,
    STORE_UNKNOWN_REQUEST = 0x80550F0E,
    STORE_ABORTED = 0x80550F10,
    STORE_SMALL_BUFFER = 0x80550F18,
    STORE_TOO_MANY_REQUESTS = 0x80550F19,
    STORE_BROKEN_ANSWER = 0x80550F87, // what came is not what the store sends
};

class Store {
public:
    static constexpr uint32_t newest_version = 2;
    static constexpr size_t max_requests = 8; // of a context
    static constexpr uint32_t smallest_buffer = 0x40000; // for an answer with goods

    struct Request {
        uint32_t id = 0; // the context in the upper half
        bool aborted = false;
    };

    // Below zero: the error for the game
    int32_t init() {
        if (inited)
            return error(STORE_ALREADY_INITIALIZED);
        *this = {};
        inited = true;
        return 0;
    }

    int32_t term() { // twice is no error here
        *this = {};
        return 0;
    }

    int32_t create_context(const uint32_t version, uint32_t *id) {
        if (!inited)
            return error(STORE_NOT_INITIALIZED);
        if (version > newest_version)
            return error(STORE_UNSUPPORTED_VERSION);
        if (!id)
            return error(STORE_INVALID_ARGUMENT);
        if (!contexts.empty())
            return error(STORE_TOO_MANY_CONTEXTS);
        *id = take(next_context);
        contexts.insert(*id);
        return 0;
    }

    int32_t destroy_context(const uint32_t id) {
        if (!inited)
            return error(STORE_NOT_INITIALIZED);
        if (!contexts.erase(id))
            return error(STORE_UNKNOWN_CONTEXT);
        std::erase_if(requests, [&](const Request &request) { return request.id >> 16 == id; });
        return 0;
    }

    int32_t create_request(const uint32_t context, uint32_t *id) {
        if (!inited)
            return error(STORE_NOT_INITIALIZED);
        if (!id)
            return error(STORE_INVALID_ARGUMENT);
        if (!contexts.contains(context))
            return error(STORE_UNKNOWN_CONTEXT);
        if (requests.size() >= max_requests)
            return error(STORE_TOO_MANY_REQUESTS);
        do
            *id = context << 16 | take(next_request);
        while (find(*id));
        requests.push_back({ *id });
        return 0;
    }

    int32_t destroy_request(const uint32_t id) {
        const int32_t known = check(id);
        if (known >= 0)
            std::erase_if(requests, [&](const Request &request) { return request.id == id; });
        return known;
    }

    int32_t abort(const uint32_t id) {
        const int32_t known = check(id);
        if (known >= 0)
            find(id)->aborted = true;
        return known;
    }

    int32_t start(const uint32_t id) const {
        const int32_t known = check(id);
        return known < 0 ? known : find(id)->aborted ? error(STORE_ABORTED) : 0;
    }

    // `offline`: why there is no answer
    int32_t result(const uint32_t id, const uint32_t offline) const {
        const int32_t begun = start(id);
        return begun < 0 ? begun : static_cast<int32_t>(offline);
    }

    static constexpr int32_t error(const StoreError value) { return static_cast<int32_t>(value); }

    bool inited = false;
    uint32_t next_context = 1;
    uint32_t next_request = 1;
    std::set<uint32_t> contexts;
    std::vector<Request> requests;

private:
    // Numbers of sixteen bits, never zero
    static uint32_t take(uint32_t &next) {
        const uint32_t id = next;
        next = next >= 0xFFFF ? 1 : next + 1;
        return id;
    }

    int32_t check(const uint32_t id) const {
        if (!inited)
            return error(STORE_NOT_INITIALIZED);
        if (!contexts.contains(id >> 16))
            return error(STORE_UNKNOWN_CONTEXT);
        return find(id) ? 0 : error(STORE_UNKNOWN_REQUEST);
    }

    const Request *find(const uint32_t id) const {
        const auto it = std::ranges::find(requests, id, &Request::id);
        return it == requests.end() ? nullptr : &*it;
    }
    Request *find(const uint32_t id) { return const_cast<Request *>(std::as_const(*this).find(id)); }
};

} // namespace np
