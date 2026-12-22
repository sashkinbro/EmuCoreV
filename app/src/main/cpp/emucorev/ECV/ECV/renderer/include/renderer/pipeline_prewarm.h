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
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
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
    };
    Kind kind = Kind::Pipeline;
    PrewarmSide side = PrewarmSide::Vertex; // Shader jobs: which side
    uint64_t key = 0; // entry key (Pipeline and recipe Shader jobs)
    uint64_t program_id = 0; // Shader jobs: identity of the program to translate
    bool from_list = true; // false: a shader job not backed by a list entry (first-run translation at registration)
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

// Bounded pool of low-priority workers with a FIFO job queue. Threads start at the first job.
//
// Every start of the threads is a new generation; stop() retires every generation started so far, so a worker of a retired
// pool exits even when an enqueue() racing the stop has already started the next pool (it must never pick up the new pool's
// work and keep its joiner waiting). Stops are serialised: when stop() returns, no job of a retired pool runs any more.
// shutdown() is terminal: enqueue() is a no-op until configure() or rearm() (the device the jobs use is being destroyed).
class PrewarmWorkers {
public:
    using Run = std::function<void(const PrewarmJob &)>;
    using ThreadInit = std::function<void()>;

    // hardware_concurrency / 2, at least 1, at most 4
    static unsigned default_thread_count(unsigned hardware_threads) {
        return std::clamp(hardware_threads / 2, 1u, 4u);
    }

    ~PrewarmWorkers() { shutdown(); }

    void configure(unsigned threads, Run run_fn, ThreadInit init_fn = {}) {
        shutdown();
        std::lock_guard<std::mutex> lock(mutex);
        thread_count = std::max(1u, threads);
        run = std::move(run_fn);
        init = std::move(init_fn);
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
            jobs.push_back(job);
            if (threads.empty()) {
                const uint64_t generation = ++started;
                for (unsigned i = 0; i < thread_count; i++)
                    threads.emplace_back([this, generation] { worker(generation); });
            }
        }
        cv.notify_all();
    }

    // drops the queued jobs and joins the threads (a running job finishes first); later jobs start a new pool
    void stop() { halt(false); }

    // stop() and refuse every job until configure() / rearm()
    void shutdown() { halt(true); }

    // test helper: blocks until the queue is empty and no job runs
    void wait_idle() {
        std::unique_lock<std::mutex> lock(mutex);
        idle_cv.wait(lock, [&] { return jobs.empty() && busy == 0; });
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
            joining.swap(threads);
        }
        cv.notify_all();
        for (auto &t : joining)
            if (t.joinable())
                t.join();
        idle_cv.notify_all();
    }

    void worker(uint64_t generation) {
        if (init)
            init();
        std::unique_lock<std::mutex> lock(mutex);
        while (true) {
            cv.wait(lock, [&] { return generation <= retired || !jobs.empty(); });
            if (generation <= retired)
                break;
            const PrewarmJob job = jobs.front();
            jobs.pop_front();
            busy++;
            lock.unlock();
            run(job);
            lock.lock();
            busy--;
            if (jobs.empty() && busy == 0)
                idle_cv.notify_all();
        }
    }

    std::mutex halt_mutex;
    std::mutex mutex;
    std::condition_variable cv;
    std::condition_variable idle_cv;
    std::deque<PrewarmJob> jobs;
    std::vector<std::thread> threads;
    unsigned thread_count = 1;
    unsigned busy = 0;
    uint64_t started = 0; // generation of the newest pool
    uint64_t retired = 0; // every pool up to this generation is stopping
    bool shut = false;
    Run run;
    ThreadInit init;
};

} // namespace renderer
