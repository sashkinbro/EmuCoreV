// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// The requests of the libraries that ask the PlayStation Network for rankings (SceNpScore) and stored data (SceNpTus). A game makes a title
// context, a request in it, starts one operation with the request and polls until it is over; the outcome of the operation is a number of
// its own that is written where the game asked for it. There is no network here, so every operation ends with the error the caller names.
// The order of the checks and the errors are those of np_tus.suprx and np_ranking.suprx.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace np {

enum CommunityError : uint32_t {
    COMMUNITY_ALREADY_INITIALIZED = 0x80550701,
    COMMUNITY_NOT_INITIALIZED = 0x80550702,
    COMMUNITY_INVALID_ARGUMENT = 0x80550704,
    COMMUNITY_NO_LOGIN = 0x80550705,
    COMMUNITY_TOO_MANY_OBJECTS = 0x80550706,
    COMMUNITY_ABORTED = 0x80550707,
    COMMUNITY_INVALID_ID = 0x8055070E,
    COMMUNITY_SERVICE_UNAVAILABLE = 0x80550809, // the server's own answer
};

class Requests {
public:
    static constexpr size_t max_objects = 32; // of each kind
    static constexpr uint32_t shortest_timeout_us = 10'000'000;

    enum Stage : uint32_t {
        NOT_STARTED,
        RUNNING,
        DONE,
    };

    struct Request {
        int32_t id = 0;
        uint32_t stage = NOT_STARTED;
        int32_t result = 0;
    };

    // Below zero: the error for the game
    int32_t init() {
        if (inited)
            return error(COMMUNITY_ALREADY_INITIALIZED);
        *this = {};
        inited = true;
        return 0;
    }

    int32_t term() {
        if (!inited)
            return error(COMMUNITY_NOT_INITIALIZED);
        *this = {};
        return 0;
    }

    int32_t create_context() {
        if (!inited)
            return error(COMMUNITY_NOT_INITIALIZED);
        if (contexts.size() >= max_objects)
            return error(COMMUNITY_TOO_MANY_OBJECTS);
        return contexts.emplace_back(next_id++);
    }

    int32_t delete_context(const int32_t id) {
        if (!inited)
            return error(COMMUNITY_NOT_INITIALIZED);
        return std::erase(contexts, id) ? 0 : error(COMMUNITY_INVALID_ID);
    }

    int32_t create_request(const int32_t context) {
        if (!inited)
            return error(COMMUNITY_NOT_INITIALIZED);
        if (!has_context(context))
            return error(COMMUNITY_INVALID_ID);
        if (requests.size() >= max_objects)
            return error(COMMUNITY_TOO_MANY_OBJECTS);
        return requests.emplace_back(Request{ next_id++ }).id;
    }

    int32_t delete_request(const int32_t id) {
        if (!inited)
            return error(COMMUNITY_NOT_INITIALIZED);
        return std::erase_if(requests, [&](const Request &request) { return request.id == id; }) ? 0 : error(COMMUNITY_INVALID_ID);
    }

    int32_t abort(const int32_t id) {
        if (!inited)
            return error(COMMUNITY_NOT_INITIALIZED);
        Request *const request = find(id);
        if (!request)
            return error(COMMUNITY_INVALID_ID);
        if (request->stage == RUNNING)
            request->result = error(COMMUNITY_ABORTED);
        return 0;
    }

    // A setting of a context or a request that has no meaning without a network
    int32_t set(const int32_t id) {
        if (!inited)
            return error(COMMUNITY_NOT_INITIALIZED);
        return has_context(id) || find(id) ? 0 : error(COMMUNITY_INVALID_ID);
    }

    int32_t set_timeout(const int32_t id, const uint32_t microseconds) {
        if (inited && microseconds < shortest_timeout_us)
            return error(COMMUNITY_INVALID_ARGUMENT);
        return set(id);
    }

    // An operation that ends with `result`: the synchronous call returns it, the other one says that it has begun.
    int32_t start(const int32_t id, const CommunityError result, const bool async) {
        if (!inited)
            return error(COMMUNITY_NOT_INITIALIZED);
        Request *const request = find(id);
        if (!request)
            return error(COMMUNITY_INVALID_ID);
        request->result = error(result);
        request->stage = async ? RUNNING : DONE;
        return async ? 0 : request->result;
    }

    // 1: not over yet. No network answers before the game can ask, so the first question after a start always finds it running.
    int32_t poll(const int32_t id, int32_t *result) {
        if (!inited)
            return error(COMMUNITY_NOT_INITIALIZED);
        Request *const request = find(id);
        if (!request)
            return error(COMMUNITY_INVALID_ID);
        if (request->stage != DONE) {
            if (request->stage == RUNNING)
                request->stage = DONE;
            return 1;
        }
        if (result)
            *result = request->result;
        return 0;
    }

    int32_t wait(const int32_t id, int32_t *result) {
        if (Request *const request = inited ? find(id) : nullptr)
            request->stage = DONE;
        return poll(id, result);
    }

    // The state a quick save keeps
    bool inited = false;
    int32_t next_id = 1; // of contexts and requests: one is never taken for the other
    std::vector<int32_t> contexts;
    std::vector<Request> requests;

private:
    static int32_t error(const CommunityError code) { return static_cast<int32_t>(code); }
    bool has_context(const int32_t id) const { return std::find(contexts.begin(), contexts.end(), id) != contexts.end(); }
    Request *find(const int32_t id) {
        const auto found = std::find_if(requests.begin(), requests.end(), [&](const Request &request) { return request.id == id; });
        return found == requests.end() ? nullptr : &*found;
    }
};

} // namespace np
