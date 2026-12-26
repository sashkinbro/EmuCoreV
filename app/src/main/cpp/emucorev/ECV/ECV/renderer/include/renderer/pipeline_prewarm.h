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

// Per-title pipeline prewarm: the list of pipelines a title used in its last sessions (persisted next to the shader cache), and
// the scheduling of their background re-creation. Pure logic (no Vulkan, no guest memory) so it is host-tested
// (app/src/test/core-host/pipeline_prewarm_tests.cpp). The renderer owns what an entry's opaque state means
// (renderer/src/vulkan/pipeline_cache.cpp, PrewarmRecipeState) and how a job is run.
//
// Entry life cycle (one per pipeline key):
//   Pending  -- both programs registered --> Queued -- worker --> Running --> Ready / Failed
//   Pending/Queued/Failed -- first draw claims it --> Taken (the draw compiles it itself: "compiled on demand")
//   Ready -- first draw claims it --> Taken ("ready before first use")
//   Running -- first draw that may not skip --> waits for the worker, lending it its priority (never a second compile of the same key)
//   Queued -- worker finds a program released --> Pending again (re-queued at the next registration)

#pragma once

#include <xxhash.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace renderer {

inline constexpr uint32_t prewarm_list_magic = 0x31575750; // "PWW1"
// memory bound: at most this many pipelines are remembered per title (most recently used first)
inline constexpr size_t prewarm_list_max_entries = 4096;
// an entry's opaque state is a fixed-size POD of the renderer; anything larger is not a list of this build
inline constexpr uint32_t prewarm_list_max_state_bytes = 4096;

// Everything that decides whether a remembered entry still describes the same pipeline. Neither the app build nor the
// translator does: an entry is guest state and program ids, its shaders are translated again when they are missing.
struct PrewarmListIdentity {
    uint64_t recipe_hash = 0; // the sources that lay out and interpret an entry's state
    uint64_t shader_key = 0; // shader-affecting configuration (features mask)
    uint64_t path_key = 0; // render path chosen at start-up (dynamic rendering, ROAA, extended dynamic state, ...)
    uint32_t state_size = 0; // size of one entry's opaque state
    uint32_t format_version = 1;

    bool operator==(const PrewarmListIdentity &) const = default;
};
static_assert(sizeof(PrewarmListIdentity) == 32, "identity must have no padding");

struct PrewarmEntry {
    uint64_t key = 0; // pipeline key (PipelineCache::retrieve_pipeline)
    uint64_t check = 0; // second hash of the same state (P14 collision check)
    uint64_t vertex_id = 0; // identity of the vertex program object it needs
    uint64_t fragment_id = 0; // identity of the fragment program object it needs
    std::vector<uint8_t> state; // renderer-defined, exactly identity.state_size bytes

    bool operator==(const PrewarmEntry &) const = default;
};

enum class PrewarmListReject : uint8_t {
    None,
    TooSmall,
    Format,
    Recipe, // entries are laid out or read differently
    Shader, // shader-affecting configuration changed
    Path, // other render path chosen at start-up
    StateSize, // other entry layout
    Truncated,
    Corrupt,
    TooMany,
};

inline const char *to_string(PrewarmListReject r) {
    switch (r) {
    case PrewarmListReject::None: return "accepted";
    case PrewarmListReject::TooSmall: return "file too small";
    case PrewarmListReject::Format: return "other file format";
    case PrewarmListReject::Recipe: return "recipe format changed";
    case PrewarmListReject::Shader: return "shader config changed";
    case PrewarmListReject::Path: return "render path changed";
    case PrewarmListReject::StateSize: return "other entry layout";
    case PrewarmListReject::Truncated: return "file truncated";
    case PrewarmListReject::Corrupt: return "payload hash mismatch";
    case PrewarmListReject::TooMany: return "too many entries";
    }
    return "?";
}

struct PrewarmListHeader {
    uint32_t magic = prewarm_list_magic;
    uint32_t header_size = sizeof(PrewarmListHeader);
    PrewarmListIdentity identity;
    uint64_t entry_count = 0;
    uint64_t payload_hash = 0; // XXH3_64 of the entries
};
static_assert(sizeof(PrewarmListHeader) == 56, "header must have no padding");

inline constexpr size_t prewarm_entry_fixed_bytes = 4 * sizeof(uint64_t);

// Entries whose state is not exactly id.state_size bytes are left out; at most prewarm_list_max_entries are written.
inline std::vector<uint8_t> encode_prewarm_list(const PrewarmListIdentity &id, const std::vector<PrewarmEntry> &entries) {
    const size_t stride = prewarm_entry_fixed_bytes + id.state_size;
    std::vector<uint8_t> out(sizeof(PrewarmListHeader));
    size_t count = 0;
    for (const PrewarmEntry &e : entries) {
        if (count == prewarm_list_max_entries)
            break;
        if (e.state.size() != id.state_size)
            continue;
        const size_t at = out.size();
        out.resize(at + stride);
        const uint64_t fixed[4] = { e.key, e.check, e.vertex_id, e.fragment_id };
        std::memcpy(out.data() + at, fixed, sizeof(fixed));
        if (id.state_size)
            std::memcpy(out.data() + at + sizeof(fixed), e.state.data(), id.state_size);
        count++;
    }
    PrewarmListHeader h;
    h.identity = id;
    h.entry_count = count;
    h.payload_hash = XXH3_64bits(out.data() + sizeof(h), out.size() - sizeof(h));
    std::memcpy(out.data(), &h, sizeof(h));
    return out;
}

inline PrewarmListReject decode_prewarm_list(const uint8_t *file, size_t file_size, const PrewarmListIdentity &expected, std::vector<PrewarmEntry> &entries) {
    entries.clear();
    if (file_size < sizeof(PrewarmListHeader))
        return PrewarmListReject::TooSmall;
    PrewarmListHeader h;
    std::memcpy(&h, file, sizeof(h));
    if (h.magic != prewarm_list_magic || h.header_size != sizeof(PrewarmListHeader) || h.identity.format_version != expected.format_version)
        return PrewarmListReject::Format;
    if (h.identity.recipe_hash != expected.recipe_hash)
        return PrewarmListReject::Recipe;
    if (h.identity.shader_key != expected.shader_key)
        return PrewarmListReject::Shader;
    if (h.identity.path_key != expected.path_key)
        return PrewarmListReject::Path;
    if (h.identity.state_size != expected.state_size || h.identity.state_size > prewarm_list_max_state_bytes)
        return PrewarmListReject::StateSize;
    if (h.entry_count > prewarm_list_max_entries)
        return PrewarmListReject::TooMany;
    const uint64_t room = file_size - sizeof(PrewarmListHeader);
    const uint64_t stride = prewarm_entry_fixed_bytes + h.identity.state_size;
    if (h.entry_count * stride != room)
        return PrewarmListReject::Truncated;
    const uint8_t *payload = file + sizeof(PrewarmListHeader);
    if (XXH3_64bits(payload, room) != h.payload_hash)
        return PrewarmListReject::Corrupt;
    entries.resize(h.entry_count);
    for (uint64_t i = 0; i < h.entry_count; i++) {
        const uint8_t *p = payload + i * stride;
        uint64_t fixed[4];
        std::memcpy(fixed, p, sizeof(fixed));
        PrewarmEntry &e = entries[i];
        e.key = fixed[0];
        e.check = fixed[1];
        e.vertex_id = fixed[2];
        e.fragment_id = fixed[3];
        e.state.assign(p + sizeof(fixed), p + stride);
    }
    return PrewarmListReject::None;
}

// The list written at the end of a session: what this session used (in order of first use), then what earlier sessions used
// and this one did not, bounded by `cap`. A key appears once (the first occurrence wins).
inline std::vector<PrewarmEntry> merge_prewarm_list(const std::vector<PrewarmEntry> &used, const std::vector<PrewarmEntry> &previous, size_t cap = prewarm_list_max_entries) {
    std::vector<PrewarmEntry> out;
    std::unordered_set<uint64_t> seen;
    for (const auto *list : { &used, &previous }) {
        for (const PrewarmEntry &e : *list) {
            if (out.size() >= cap)
                return out;
            if (seen.insert(e.key).second)
                out.push_back(e);
        }
    }
    return out;
}

// Which side of a pipeline a program provides.
enum class PrewarmSide : uint8_t {
    Vertex,
    Fragment,
};

struct PrewarmJob {
    enum class Kind : uint8_t {
        Pipeline, // re-create the whole pipeline (both programs registered)
        Shader, // translate only one side's shader now (the other program is not registered yet)
        Pair, // no list entry: hand the two shaders of a pair the game named to the driver (PrewarmPairs)
    };
    Kind kind = Kind::Pipeline;
    PrewarmSide side = PrewarmSide::Vertex; // Shader jobs: which side
    uint64_t key = 0; // entry key (Pipeline and recipe Shader jobs)
    uint64_t program_id = 0; // Shader jobs: identity of the program to translate; Pair jobs: the fragment program
    bool from_list = true; // false: a shader job not backed by a list entry (first-run translation at registration)
    uint64_t vertex_id = 0; // Pair jobs: the vertex program
    bool guessed = false; // Pair jobs: nobody named the pair (pair_guess.h)
    bool further_surface = false; // Pair jobs: built already, now for another surface such programs are drawn to, if there is one; no draw waits for it
};

class PrewarmScheduler {
public:
    enum class Claim : uint8_t {
        NotListed, // no entry: the normal path (not counted)
        Mismatch, // listed, but the draw's state differs (other texture formats, ...): compiled by the draw; a non-zero handle is destroyed by the caller
        Ready, // created in the background: use `handle`
        Running, // a worker is creating it right now and the caller did not want to wait
        OnDemand, // listed but not started yet (or failed): the caller compiles it, the worker will not
    };
    struct ClaimResult {
        Claim kind = Claim::NotListed;
        uint64_t handle = 0;
    };
    struct Counters {
        size_t listed = 0; // entries loaded from the list
        size_t ready = 0; // first use found it created ("ready before first use")
        size_t on_demand = 0; // first use had to compile it (not started, failed or state differs; includes `waited`)
        size_t waited = 0; // first use waited for a running background job
        size_t mismatched = 0; // first use had another state than the list entry
        size_t failed = 0; // background creation failed
        size_t created = 0; // background creations that succeeded
    };

    // Starts a session with this list (the previous session's state and registrations are dropped).
    // Returns the handles of created-but-never-used pipelines of the previous session, to be destroyed.
    std::vector<uint64_t> load(const std::vector<PrewarmEntry> &entries) {
        std::lock_guard<std::mutex> lock(mutex);
        std::vector<uint64_t> orphans = take_unclaimed_locked();
        table.clear();
        by_vertex.clear();
        by_fragment.clear();
        registered_vertex.clear();
        registered_fragment.clear();
        counters = {};
        for (const PrewarmEntry &e : entries) {
            if (table.contains(e.key))
                continue;
            Slot slot;
            slot.entry = e;
            table.emplace(e.key, std::move(slot));
            by_vertex[e.vertex_id].push_back(e.key);
            by_fragment[e.fragment_id].push_back(e.key);
        }
        counters.listed = table.size();
        return orphans;
    }

    // A program object with this identity was created by the game. Returns the jobs that became possible: a Pipeline job per
    // entry whose two programs are now both registered, and a Shader job (this side) per entry still missing the other side.
    std::vector<PrewarmJob> on_registered(PrewarmSide side, uint64_t id) {
        std::lock_guard<std::mutex> lock(mutex);
        auto &registered = side == PrewarmSide::Vertex ? registered_vertex : registered_fragment;
        const bool first = registered[id]++ == 0;
        std::vector<PrewarmJob> jobs;
        if (!first)
            return jobs;
        const auto &index = side == PrewarmSide::Vertex ? by_vertex : by_fragment;
        const auto found = index.find(id);
        if (found == index.end())
            return jobs;
        for (const uint64_t key : found->second) {
            Slot &slot = table.at(key);
            if (slot.state != State::Pending)
                continue;
            const bool other = side == PrewarmSide::Vertex ? is_registered_locked(registered_fragment, slot.entry.fragment_id)
                                                           : is_registered_locked(registered_vertex, slot.entry.vertex_id);
            if (other) {
                slot.state = State::Queued;
                jobs.push_back({ PrewarmJob::Kind::Pipeline, side, key, 0, true });
            } else {
                jobs.push_back({ PrewarmJob::Kind::Shader, side, key, id, true });
            }
        }
        return jobs;
    }

    // an earlier session used this pair: its own entries prepare it
    bool lists_pair(uint64_t vertex_id, uint64_t fragment_id) {
        std::lock_guard<std::mutex> lock(mutex);
        const auto found = by_fragment.find(fragment_id);
        return found != by_fragment.end()
            && std::any_of(found->second.begin(), found->second.end(), [&](uint64_t key) { return table.at(key).entry.vertex_id == vertex_id; });
    }

    void on_unregistered(PrewarmSide side, uint64_t id) {
        std::lock_guard<std::mutex> lock(mutex);
        auto &registered = side == PrewarmSide::Vertex ? registered_vertex : registered_fragment;
        const auto it = registered.find(id);
        if (it != registered.end() && --it->second == 0)
            registered.erase(it);
    }

    // all program objects are gone (save-state restore rebuilds them and registers them again). The caller has stopped the
    // workers (their queue is dropped), so queued entries wait for the next registration again.
    void forget_registrations() {
        std::lock_guard<std::mutex> lock(mutex);
        registered_vertex.clear();
        registered_fragment.clear();
        for (auto &[key, slot] : table)
            if (slot.state == State::Queued)
                slot.state = State::Pending;
    }

    // Worker: start the Pipeline job of `key`. False if a draw took it meanwhile (or it is not queued).
    // runner: the worker's thread id, handed to the boost of a draw that waits for this job (claim)
    bool begin(uint64_t key, PrewarmEntry &entry, uint64_t runner = 0) {
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = table.find(key);
        if (it == table.end() || it->second.state != State::Queued)
            return false;
        it->second.state = State::Running;
        it->second.runner = runner;
        entry = it->second.entry;
        return true;
    }

    // Worker: a copy of an entry (for Shader jobs; entries never change after load)
    bool peek(uint64_t key, PrewarmEntry &entry) {
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = table.find(key);
        if (it == table.end())
            return false;
        entry = it->second.entry;
        return true;
    }

    // Worker: a program the job needs was released between queueing and running. The entry waits for the next registration.
    void defer(uint64_t key) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            const auto it = table.find(key);
            if (it == table.end() || it->second.state != State::Running)
                return;
            it->second.state = it->second.claimed ? State::Taken : State::Pending;
        }
        cv.notify_all();
    }

    // Worker: the job is done. handle 0 = failed. Returns true when the handle was kept (a later draw takes it),
    // false when the caller must destroy it (nobody can use it any more).
    bool finish(uint64_t key, uint64_t handle) {
        bool kept = false;
        {
            std::lock_guard<std::mutex> lock(mutex);
            const auto it = table.find(key);
            if (it != table.end() && it->second.state == State::Running) {
                if (it->second.claimed) {
                    it->second.state = State::Taken;
                } else if (handle) {
                    it->second.state = State::Ready;
                    it->second.handle = handle;
                    counters.created++;
                    kept = true;
                } else {
                    it->second.state = State::Failed;
                    counters.failed++;
                }
            }
        }
        cv.notify_all();
        return kept;
    }

    // Render thread, first use of `key` this session. `state` is the draw's own entry state (same encoding as the list):
    // an entry is used only when it is byte-identical, so a background pipeline is exactly the one the draw would create.
    // may_wait: the draw cannot be skipped, so it waits for a running job instead of compiling the same key a second time.
    // boost: called with the job's runner (begin) before such a wait, while the job is certainly still running (the worker
    // leaves Running only under this lock). The background worker runs at a low priority; the waiting thread lends it its own
    // (priority inheritance), the worker drops back at its next job.
    ClaimResult claim(uint64_t key, uint64_t check, const std::vector<uint8_t> &state, bool may_wait, const std::function<void(uint64_t runner)> &boost = {}) {
        std::unique_lock<std::mutex> lock(mutex);
        const auto it = table.find(key);
        if (it == table.end())
            return {};
        Slot &slot = it->second;
        if (slot.state == State::Taken || slot.claimed)
            return {};
        if (slot.entry.check != check || slot.entry.state != state) {
            counters.mismatched++;
            counters.on_demand++;
            // a created pipeline of the other state goes back to the caller for destruction; a running job still finishes and
            // finish() hands its pipeline back
            const uint64_t orphan = slot.state == State::Ready ? slot.handle : 0;
            take_locked(slot);
            return { Claim::Mismatch, orphan };
        }
        if (slot.state == State::Running) {
            if (!may_wait)
                return { Claim::Running, 0 };
            if (boost)
                boost(slot.runner);
            cv.wait(lock, [&] { return slot.state != State::Running; });
            counters.waited++;
            if (slot.state == State::Ready) {
                counters.on_demand++;
                const uint64_t handle = slot.handle;
                take_locked(slot);
                return { Claim::Ready, handle };
            }
        } else if (slot.state == State::Ready) {
            counters.ready++;
            const uint64_t handle = slot.handle;
            take_locked(slot);
            return { Claim::Ready, handle };
        }
        // Pending, Queued, Failed (or Pending again after a wait on a deferred job)
        counters.on_demand++;
        take_locked(slot);
        return { Claim::OnDemand, 0 };
    }

    // Pipelines created in the background and never used (end of session): the caller destroys them.
    std::vector<uint64_t> take_unclaimed() {
        std::lock_guard<std::mutex> lock(mutex);
        return take_unclaimed_locked();
    }

    // pipelines whose programs are there and that are not made yet
    size_t outstanding() {
        std::lock_guard<std::mutex> lock(mutex);
        return static_cast<size_t>(std::count_if(table.begin(), table.end(), [](const auto &entry) { return entry.second.state == State::Queued || entry.second.state == State::Running; }));
    }

    Counters get_counters() {
        std::lock_guard<std::mutex> lock(mutex);
        return counters;
    }

private:
    enum class State : uint8_t {
        Pending,
        Queued,
        Running,
        Ready,
        Failed,
        Taken,
    };
    struct Slot {
        PrewarmEntry entry;
        State state = State::Pending;
        uint64_t handle = 0;
        uint64_t runner = 0; // Running: the worker's thread id (begin)
        bool claimed = false; // a draw took the key while its job was running
    };

    static bool is_registered_locked(const std::unordered_map<uint64_t, uint32_t> &registered, uint64_t id) {
        const auto it = registered.find(id);
        return it != registered.end() && it->second > 0;
    }
    void take_locked(Slot &slot) {
        // a Running slot stays Running for its worker; finish()/defer() then retire it
        if (slot.state == State::Running) {
            slot.claimed = true;
            return;
        }
        slot.state = State::Taken;
        slot.handle = 0;
    }
    std::vector<uint64_t> take_unclaimed_locked() {
        std::vector<uint64_t> out;
        for (auto &[key, slot] : table) {
            if (slot.state == State::Ready && slot.handle) {
                out.push_back(slot.handle);
                slot.handle = 0;
                slot.state = State::Taken;
            }
        }
        return out;
    }

    std::mutex mutex;
    std::condition_variable cv;
    std::unordered_map<uint64_t, Slot> table;
    std::unordered_map<uint64_t, std::vector<uint64_t>> by_vertex;
    std::unordered_map<uint64_t, std::vector<uint64_t>> by_fragment;
    std::unordered_map<uint64_t, uint32_t> registered_vertex;
    std::unordered_map<uint64_t, uint32_t> registered_fragment;
    Counters counters;
};

// Shader pairs no earlier session has used. The game names the vertex program when it creates a fragment program
// (sceGxmShaderPatcherCreateFragmentProgram), so the pair is known long before the first draw needs it. Building it once in the
// background leaves the driver's work in the VkPipelineCache; the pipeline of the draw is then made in a fraction of a millisecond
// even when its fixed state differs.
class PrewarmPairs {
public:
    struct Pair {
        uint64_t fragment_id = 0;
        uint64_t vertex_id = 0;
        bool operator==(const Pair &) const = default;
    };
    struct Counters {
        size_t queued = 0;
        size_t built = 0;
        size_t ready = 0; // a draw found its pair built
        size_t missed = 0; // a draw needed a pair that was not built (unknown, not started or failed)
        size_t waited = 0; // a draw waited for a running build (also counted in ready or missed)
        size_t guessed = 0; // pairs nobody named, built on a guess
        size_t guessed_right = 0; // of those: a draw came for them
    };
    static constexpr size_t max_layouts = 4; // vertex programs (attribute layouts) built per fragment program
    static constexpr size_t max_pairs = 2048;

    // vertex_hash: hash of the vertex GXP the game named, 0 when it named none
    std::vector<Pair> on_fragment(uint64_t fragment_id, uint64_t vertex_hash) {
        std::lock_guard<std::mutex> lock(mutex);
        if (vertex_hash == 0 || !fragments_seen.insert(fragment_id).second)
            return {};
        fragments[vertex_hash].push_back(fragment_id);
        std::vector<Pair> out;
        if (const auto found = vertices.find(vertex_hash); found != vertices.end())
            for (const uint64_t vertex_id : found->second)
                queue_locked({ fragment_id, vertex_id }, out);
        return out;
    }

    std::vector<Pair> on_vertex(uint64_t vertex_id, uint64_t vertex_hash) {
        std::lock_guard<std::mutex> lock(mutex);
        if (vertex_hash == 0 || !vertices_seen.insert(vertex_id).second)
            return {};
        vertices[vertex_hash].push_back(vertex_id);
        std::vector<Pair> out;
        if (const auto found = fragments.find(vertex_hash); found != fragments.end())
            for (const uint64_t fragment_id : found->second)
                queue_locked({ fragment_id, vertex_id }, out);
        return out;
    }

    // A pair nobody named (pair_guess.h). False when it is known already.
    bool adopt(const Pair &pair) {
        std::lock_guard<std::mutex> lock(mutex);
        if (!table.try_emplace(pair, Slot{ State::Queued, 0, true }).second)
            return false;
        counters.guessed++;
        return true;
    }

    // Worker. False when a draw took the pair meanwhile.
    bool begin(const Pair &pair, uint64_t runner) {
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = table.find(pair);
        if (it == table.end() || it->second.state != State::Queued)
            return false;
        it->second.state = State::Running;
        it->second.runner = runner;
        return true;
    }

    void finish(const Pair &pair, bool built) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            const auto it = table.find(pair);
            if (it != table.end() && it->second.state == State::Running) {
                it->second.state = built ? State::Built : State::Taken;
                counters.built += built ? 1 : 0;
            }
        }
        cv.notify_all();
    }

    // The thread that is about to make a pipeline of this pair. True when the driver has seen the pair (use the main VkPipelineCache).
    // A build that runs right now is waited for instead of doing the same work twice (boost as in PrewarmScheduler::claim); one that
    // has not started is left to the caller.
    bool settle(const Pair &pair, const std::function<void(uint64_t runner)> &boost = {}) {
        std::unique_lock<std::mutex> lock(mutex);
        auto it = table.try_emplace(pair, Slot{ State::Taken, 0 }).first;
        if (it->second.state == State::Queued)
            it->second.state = State::Taken;
        if (it->second.state == State::Running) {
            counters.waited++;
            if (boost)
                boost(it->second.runner);
            cv.wait(lock, [&] {
                it = table.find(pair);
                return it == table.end() || it->second.state != State::Running;
            });
        }
        const bool built = it != table.end() && it->second.state == State::Built;
        (built ? counters.ready : counters.missed)++;
        if (built && it->second.guessed) {
            it->second.guessed = false; // counted once, and a pair like any other from now on
            counters.guessed_right++;
        }
        return built;
    }

    // The pairs the driver has seen that are drawn, or that the game named: no mere guesses
    std::vector<Pair> built() {
        std::lock_guard<std::mutex> lock(mutex);
        std::vector<Pair> out;
        for (const auto &[pair, slot] : table)
            if (slot.state == State::Built && !slot.guessed)
                out.push_back(pair);
        return out;
    }

    // a pair of this fragment or vertex program was queued: its translation is made there
    bool covers(uint64_t program_id) {
        std::lock_guard<std::mutex> lock(mutex);
        return covered.contains(program_id);
    }

    void clear() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            covered.clear();
            table.clear();
            fragments.clear();
            vertices.clear();
            fragments_seen.clear();
            vertices_seen.clear();
            layouts_of.clear();
            counters = {};
        }
        cv.notify_all();
    }

    Counters get_counters() {
        std::lock_guard<std::mutex> lock(mutex);
        return counters;
    }

private:
    enum class State : uint8_t {
        Queued,
        Running,
        Built,
        Taken,
    };
    struct Slot {
        State state = State::Queued;
        uint64_t runner = 0;
        bool guessed = false;
    };
    struct PairHash {
        size_t operator()(const Pair &pair) const { return static_cast<size_t>(XXH3_64bits(&pair, sizeof(pair))); }
    };

    void queue_locked(const Pair &pair, std::vector<Pair> &out) {
        size_t &layouts = layouts_of[pair.fragment_id];
        if (counters.queued >= max_pairs || layouts >= max_layouts || !table.try_emplace(pair).second)
            return;
        layouts++;
        covered.insert(pair.fragment_id);
        covered.insert(pair.vertex_id);
        counters.queued++;
        out.push_back(pair);
    }

    std::mutex mutex;
    std::condition_variable cv;
    std::unordered_map<Pair, Slot, PairHash> table;
    std::unordered_map<uint64_t, std::vector<uint64_t>> fragments; // by the hash of the vertex GXP they were created for
    std::unordered_map<uint64_t, std::vector<uint64_t>> vertices;
    std::unordered_set<uint64_t> fragments_seen;
    std::unordered_set<uint64_t> vertices_seen;
    std::unordered_map<uint64_t, size_t> layouts_of;
    std::unordered_set<uint64_t> covered; // programs with at least one queued pair
    Counters counters;
};

// Bounded pool of low-priority workers. Threads start at the first job. Order: what the list of earlier sessions names, then pairs, then
// the translations of single programs; first come first served within each.
//
// Every start of the threads is a new generation; stop() retires every generation started so far, so a worker of a retired
// pool exits even when an enqueue() racing the stop has already started the next pool (it must never pick up the new pool's
// work and keep its joiner waiting). Stops are serialised: when stop() returns, no job of a retired pool runs any more.
// shutdown() is terminal: enqueue() is a no-op until configure() or rearm() (the device the jobs use is being destroyed).
class PrewarmWorkers {
public:
    using Run = std::function<void(const PrewarmJob &)>;
    using ThreadInit = std::function<void()>;
    // Work for workers that have nothing else to do, asked for one job at a time; later: there is some, but not at this moment
    struct Spare {
        std::optional<PrewarmJob> job;
        bool later = false;
    };
    using MoreFn = std::function<Spare()>;
    static constexpr std::chrono::milliseconds spare_retry{ 200 };

    // hardware_concurrency / 2, at least 1, at most 4
    static unsigned default_thread_count(unsigned hardware_threads) {
        return std::clamp(hardware_threads / 2, 1u, 4u);
    }

    ~PrewarmWorkers() { shutdown(); }

    void configure(unsigned threads, Run run_fn, ThreadInit init_fn = {}, MoreFn more_fn = {}) {
        shutdown();
        std::lock_guard<std::mutex> lock(mutex);
        thread_count = std::max(1u, threads);
        run = std::move(run_fn);
        init = std::move(init_fn);
        more = std::move(more_fn);
        shut = false;
    }

    // after shutdown(): jobs are accepted again (a new session on the same device)
    void rearm() {
        std::lock_guard<std::mutex> lock(mutex);
        shut = false;
    }

    void enqueue(const PrewarmJob &job) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (!run || shut)
                return;
            (job.kind == PrewarmJob::Kind::Pair ? pair_jobs : job.from_list || job.kind == PrewarmJob::Kind::Pipeline ? jobs
                                                                                                              : single_jobs)
                .push_back(job);
            start_locked();
        }
        cv.notify_all();
    }

    // There may be new spare work. It is done only while nothing is queued and no Hold exists.
    void offer_spare() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (!run || !more || shut)
                return;
            offers++;
            if (spare_open)
                return;
            spare_open = true;
            start_locked();
        }
        cv.notify_all();
    }

    // While a Hold exists no Pair job starts: the game stands still until the pipelines of its next draws are made, and every other
    // compile takes a core and driver time away from them. A running job goes on.
    class Hold {
    public:
        explicit Hold(PrewarmWorkers &pool)
            : pool(pool) {
            std::lock_guard<std::mutex> lock(pool.mutex);
            pool.holds++;
        }
        ~Hold() {
            {
                std::lock_guard<std::mutex> lock(pool.mutex);
                pool.holds--;
            }
            pool.cv.notify_all();
        }
        Hold(const Hold &) = delete;
        Hold &operator=(const Hold &) = delete;

    private:
        PrewarmWorkers &pool;
    };

    // drops the queued jobs and joins the threads (a running job finishes first); later jobs start a new pool
    void stop() { halt(false); }

    // stop() and refuse every job until configure() / rearm()
    void shutdown() { halt(true); }

    // test helper: blocks until the queue is empty and no job runs
    void wait_idle() {
        std::unique_lock<std::mutex> lock(mutex);
        idle_cv.wait(lock, [&] { return none_queued() && busy == 0 && !spare_open; });
    }

    // test helper
    size_t running_threads() {
        std::lock_guard<std::mutex> lock(mutex);
        return threads.size();
    }

private:
    void halt(bool terminal) {
        // a second stop must not return while the first one still joins threads that run jobs
        std::lock_guard<std::mutex> halting(halt_mutex);
        std::vector<std::thread> joining;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (terminal)
                shut = true;
            retired = started;
            jobs.clear();
            pair_jobs.clear();
            single_jobs.clear();
            spare_open = spare_later = false;
            joining.swap(threads);
        }
        cv.notify_all();
        for (auto &t : joining)
            if (t.joinable())
                t.join();
        idle_cv.notify_all();
    }

    void start_locked() {
        if (!threads.empty())
            return;
        const uint64_t generation = ++started;
        for (unsigned i = 0; i < thread_count; i++)
            threads.emplace_back([this, generation, i] { worker(generation, i == 0); });
    }

    void worker(uint64_t generation, bool first) {
        if (init)
            init();
        std::unique_lock<std::mutex> lock(mutex);
        const auto queued = [&] { return !jobs.empty() || (!pair_jobs.empty() && holds == 0) || !single_jobs.empty(); };
        const auto something = [&] { return generation <= retired || queued() || (spare_open && holds == 0); };
        while (true) {
            if (first && spare_later) {
                if (!cv.wait_for(lock, spare_retry, something)) {
                    spare_later = false;
                    spare_open = true;
                    cv.notify_all();
                    continue;
                }
            } else {
                cv.wait(lock, something);
            }
            if (generation <= retired)
                break;
            if (!queued()) {
                const uint64_t asked = offers;
                busy++;
                lock.unlock();
                const Spare spare = more();
                if (spare.job)
                    run(*spare.job);
                lock.lock();
                busy--;
                if (!spare.job && generation > retired) {
                    if (offers == asked) // otherwise something new came while this thread looked
                        spare_open = false;
                    if (spare.later) {
                        spare_later = true;
                        cv.notify_all(); // the first thread asks again after a while
                    }
                }
                if (none_queued() && busy == 0)
                    idle_cv.notify_all();
                continue;
            }
            std::deque<PrewarmJob> &queue = !jobs.empty() ? jobs : !pair_jobs.empty() && holds == 0 ? pair_jobs : single_jobs;
            const PrewarmJob job = queue.front();
            queue.pop_front();
            busy++;
            lock.unlock();
            run(job);
            lock.lock();
            busy--;
            if (none_queued() && busy == 0)
                idle_cv.notify_all();
        }
    }

    bool none_queued() const { return jobs.empty() && pair_jobs.empty() && single_jobs.empty(); }

    std::mutex halt_mutex;
    std::mutex mutex;
    std::condition_variable cv;
    std::condition_variable idle_cv;
    std::deque<PrewarmJob> jobs;
    std::deque<PrewarmJob> pair_jobs;
    std::deque<PrewarmJob> single_jobs;
    std::vector<std::thread> threads;
    unsigned thread_count = 1;
    unsigned busy = 0;
    unsigned holds = 0;
    uint64_t started = 0; // generation of the newest pool
    uint64_t retired = 0; // every pool up to this generation is stopping
    uint64_t offers = 0;
    bool spare_open = false; // the spare work was not asked for since the last offer, or it still gave a job
    bool spare_later = false;
    bool shut = false;
    Run run;
    ThreadInit init;
    MoreFn more;
};

// Does the game load something, or does it play? Times in ms of any one clock. Any thread.
class LoadingSignal {
public:
    static constexpr int64_t quiet_ms = 250; // nothing drawn for so long
    static constexpr int64_t after_program_ms = 1500; // it made a program this short ago

    void drew(int64_t now) { scene.store(now, std::memory_order_relaxed); }
    void made_program(int64_t now) { program.store(now, std::memory_order_relaxed); }

    // The cores are free: a repeated picture and the progress screen count as nothing drawn
    bool draws_nothing(int64_t now) const { return now - scene.load(std::memory_order_relaxed) > quiet_ms; }
    // Time to get ahead of the next draws; an animated loading screen draws as well
    bool loads(int64_t now) const { return draws_nothing(now) || now - program.load(std::memory_order_relaxed) < after_program_ms; }

private:
    static constexpr int64_t never = -(int64_t{ 1 } << 40);
    std::atomic<int64_t> scene{ never };
    std::atomic<int64_t> program{ never };
};

// What the progress screen before the game shows. The game runs already and may bring programs of further pipelines: the number never
// goes back, and nobody waits for those.
class PreparationProgress {
public:
    PreparationProgress(int shaders, int pipelines)
        : shaders(shaders)
        , pipelines(pipelines) {}

    int total() const { return shaders + pipelines; }
    // shaders_loaded so far, and how many pipelines are not made yet
    int update(int shaders_loaded, size_t outstanding) {
        made = std::max(made, pipelines - static_cast<int>(std::min(outstanding, static_cast<size_t>(pipelines))));
        shown = std::max(shown, std::min(shaders_loaded, shaders) + made);
        return shown;
    }

private:
    int shaders;
    int pipelines;
    int made = 0;
    int shown = 0;
};

} // namespace renderer
