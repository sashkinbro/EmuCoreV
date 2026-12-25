// Texture memory policy of the Vulkan texture cache (B158). Pure logic, no Vulkan or emulator dependencies: unit tested on the
// host (app/src/test/core-host/texture_memory_tests.cpp).
//
//  * budget     how many bytes of sampled texture images the cache may keep resident. It comes from the probed device-local heap
//               (GpuCaps::device_local_heap_bytes) and, when VK_EXT_memory_budget is enabled, from the driver's live heap budget, so the
//               cache shrinks before the process runs the device out of memory instead of after.
//  * eviction   least recently used entries are evicted a few at a time, on cache misses only, until the resident bytes fit the
//               budget again: never a mass flush, never an entry the scene being recorded already bound.
//  * retirement an evicted or replaced image is not destroyed when the CPU drops it but when the GPU has finished every submit that
//               could still read it (timeline value of the first scene submit after the retirement). Completed objects are destroyed a
//               bounded number at a time, so neither a long frame without a flip (loading) nor a large eviction keeps the memory alive
//               or causes a destruction hitch.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <utility>

namespace renderer::vulkan::texmem {

inline constexpr uint64_t MiB = 1024ull * 1024ull;

// Share of the device-local heap the texture cache may keep resident. The Vita has 512 MiB of main memory and 128 MiB of video
// memory for EVERYTHING; a host copy of its textures is larger only by format expansion (BCn/PVRTC decoded to RGBA8 on GPUs without
// those formats). Policy values, not measurements: 1/8 of the heap (on an 8 GiB unified-memory phone ~0.9 GiB), never below 192 MiB
// (one Vita's worth of textures expanded 1.5x) and never above 1 GiB (twice the whole Vita main memory).
inline constexpr uint64_t budget_heap_divisor = 8;
inline constexpr uint64_t budget_min_bytes = 192 * MiB;
inline constexpr uint64_t budget_max_bytes = 1024 * MiB;
// Headroom kept free in the driver's heap budget (VK_EXT_memory_budget) before the cache gives memory back: 1/16 of the budget.
inline constexpr uint64_t heap_headroom_divisor = 16;
// Work bounds per call, so memory is released without a hitch.
inline constexpr size_t max_evictions_per_miss = 32;
inline constexpr size_t max_destroys_per_collect = 24;
// Retired-but-not-completed bytes above this share of the budget make the next miss wait for the oldest submitted retirement:
// the GPU is that far behind, and allocating more would only grow the peak.
inline constexpr uint64_t pending_budget_divisor = 2;
inline constexpr uint64_t unused_budget_divisor = 8;

// Static budget from the size of the device-local heap (0 = unknown: the minimum).
constexpr uint64_t static_budget(uint64_t device_local_heap_bytes) {
    if (device_local_heap_bytes == 0)
        return budget_min_bytes;
    return std::clamp(device_local_heap_bytes / budget_heap_divisor, budget_min_bytes, budget_max_bytes);
}

// Live heap state reported by VK_EXT_memory_budget (valid = the extension is enabled and VMA returned the heap).
struct HeapState {
    bool valid = false;
    uint64_t budget = 0; // bytes the process can use on the heap before the driver/OS reclaims or fails
    uint64_t usage = 0; // bytes the process uses on the heap right now (all allocations, not only textures)
};

// Bytes the texture cache may keep resident now: the static budget, lowered when the heap as a whole is close to the driver's budget
// (other allocations or the system took memory) and by a learned cap after an allocation failure (0 = none).
constexpr uint64_t effective_budget(uint64_t static_bytes, uint64_t texture_resident, const HeapState &heap, uint64_t learned_cap = 0) {
    uint64_t target = static_bytes;
    if (heap.valid && heap.budget != 0) {
        const uint64_t headroom = heap.budget / heap_headroom_divisor;
        const uint64_t limit = heap.budget > headroom ? heap.budget - headroom : 0;
        if (heap.usage > limit) {
            // the heap is over its safe limit: give back the excess from the texture share
            const uint64_t excess = heap.usage - limit;
            target = std::min(target, texture_resident > excess ? texture_resident - excess : 0);
        } else {
            // room left in the heap bounds how far the textures may still grow
            target = std::min(target, texture_resident + (limit - heap.usage));
        }
    }
    if (learned_cap != 0)
        target = std::min(target, learned_cap);
    return target;
}

// True when an allocation of `incoming` bytes needs evictions first.
// Bytes of images that are kept though no address holds their content at the moment
constexpr uint64_t unused_limit(uint64_t budget) {
    return budget / unused_budget_divisor;
}

constexpr bool over_budget(uint64_t resident, uint64_t incoming, uint64_t budget) {
    return resident + incoming > budget;
}

// Cap learned from a failed allocation: what was resident when the driver refused, minus a quarter, never below 32 MiB.
constexpr uint64_t learned_cap_after_failure(uint64_t resident_at_failure) {
    return std::max<uint64_t>(resident_at_failure - resident_at_failure / 4, 32 * MiB);
}

// ---- retirement ------------------------------------------------------------------------------------------------------------------
// Objects retired while a scene is being recorded may be referenced by command buffers that are not submitted yet, so a retirement
// is first "unstamped" and receives the timeline value of the next submit (stamp()). It may be destroyed once the completed timeline
// value reaches its stamp. Submissions on one queue complete in order, so one counter covers every earlier submit as well.
template <typename T>
class RetireQueue {
public:
    struct Entry {
        T object;
        uint64_t bytes = 0;
        uint64_t value = 0; // 0 = not stamped yet
    };

    void retire(T object, uint64_t bytes) {
        entries_.push_back(Entry{ std::move(object), bytes, 0 });
        pending_bytes_ += bytes;
        unstamped_++;
    }

    // A submit signalling `value` was made: every unstamped retirement is covered by it.
    void stamp(uint64_t value) {
        if (unstamped_ == 0)
            return;
        for (auto it = entries_.rbegin(); it != entries_.rend() && it->value == 0; ++it)
            it->value = value;
        unstamped_ = 0;
    }

    // Destroys (calls destroy(object)) at most max_objects retirements whose stamp is <= completed, oldest first.
    // Returns the number destroyed.
    template <typename F>
    size_t collect(uint64_t completed, size_t max_objects, F &&destroy) {
        size_t done = 0;
        while (done < max_objects && !entries_.empty()) {
            Entry &e = entries_.front();
            if (e.value == 0 || e.value > completed)
                break;
            pending_bytes_ -= e.bytes;
            destroy(e.object);
            entries_.pop_front();
            done++;
        }
        return done;
    }

    // Destroys everything (the device is idle).
    template <typename F>
    void flush(F &&destroy) {
        for (Entry &e : entries_)
            destroy(e.object);
        entries_.clear();
        pending_bytes_ = 0;
        unstamped_ = 0;
    }

    // Highest stamp a wait must reach so that the oldest stamped retirement can be destroyed (0 = none stamped).
    uint64_t oldest_stamp() const {
        return (!entries_.empty() && entries_.front().value != 0) ? entries_.front().value : 0;
    }
    // Stamp of the newest stamped retirement (0 = none).
    uint64_t newest_stamp() const {
        for (auto it = entries_.rbegin(); it != entries_.rend(); ++it)
            if (it->value != 0)
                return it->value;
        return 0;
    }

    uint64_t pending_bytes() const { return pending_bytes_; }
    size_t size() const { return entries_.size(); }
    bool empty() const { return entries_.empty(); }

private:
    std::deque<Entry> entries_;
    uint64_t pending_bytes_ = 0;
    size_t unstamped_ = 0;
};

// ---- eviction --------------------------------------------------------------------------------------------------------------------
// One cache slot as the eviction walk sees it, least recently used first.
struct SlotView {
    bool resident = false; // owns a GPU image
    bool used_by_current_scene = false; // bound by the scene being recorded (evicting it would force a re-upload right away)
    bool protected_slot = false; // the slot being configured right now
    uint64_t bytes = 0;
};

// Walks slots from least to most recently used (next() returns nullptr at the end) and evicts until resident + incoming fits budget,
// at most max_evictions slots. Stops at the first slot the current scene uses: every more recently used slot is used by it as well.
// evict(slot) is called for each chosen slot. Returns the bytes evicted.
template <typename Next, typename Evict>
uint64_t evict_lru(uint64_t resident, uint64_t incoming, uint64_t budget, size_t max_evictions, Next &&next, Evict &&evict) {
    uint64_t freed = 0;
    size_t count = 0;
    while (count < max_evictions && over_budget(resident > freed ? resident - freed : 0, incoming, budget)) {
        const SlotView *slot = next();
        if (!slot)
            break;
        if (slot->used_by_current_scene)
            break;
        if (!slot->resident || slot->protected_slot)
            continue;
        evict(*slot);
        freed += slot->bytes;
        count++;
    }
    return freed;
}

// ---- staging -------------------------------------------------------------------------------------------------------------------
// Upload staging buffers: a buffer is at least staging_chunk_bytes so the many small textures of a loading scene pack into a few
// buffers instead of each taking one (and forcing a submit + wait once all are taken). Buffers are filled across scenes and used again
// as they are: allocating one costs up to a tenth of a second on a phone. Only when all of them together are over staging_keep_bytes a
// larger one shrinks back with the next upload that fits a chunk, so the persistent staging stays bounded.
// GPU texture decodes (tex_decode.cpp) one submit may carry is bounded by measured GPU time (decode_cost.h); more are submitted ahead of
// the scene in separate submits.
inline constexpr uint32_t staging_chunk_bytes = 4u * 1024u * 1024u;
inline constexpr uint64_t staging_keep_bytes = 64 * MiB;

constexpr uint32_t staging_size_for(uint32_t needed) {
    return std::max(needed, staging_chunk_bytes);
}

// The buffer has to be (re)created for an upload of `needed` bytes.
constexpr bool staging_needs_realloc(bool exists, uint32_t current_size, uint32_t needed, uint64_t all_bytes) {
    if (!exists || current_size < needed)
        return true;
    return current_size > staging_chunk_bytes && needed <= staging_chunk_bytes && all_bytes > staging_keep_bytes;
}

struct StagingView {
    uint32_t size = 0; // 0 = not allocated
    uint64_t busy_until = 0; // the submit after which the GPU reads it no more; 0 = it does not already, ~0 = not submitted yet
};

// The buffer the upload after a full one goes to: an idle one that is large enough, otherwise an unallocated one, otherwise an idle one
// (which has to be reallocated), otherwise the one that has to be waited for the least.
template <typename View>
size_t pick_staging(size_t current, size_t count, uint32_t needed, View &&view) {
    size_t empty = count, idle = count, first_done = (current + 1) % count;
    uint64_t earliest = ~uint64_t{ 0 };
    for (size_t step = 1; step <= count; step++) {
        const size_t index = (current + step) % count;
        const StagingView buffer = view(index);
        if (buffer.busy_until != 0) {
            if (buffer.busy_until < earliest) {
                earliest = buffer.busy_until;
                first_done = index;
            }
            continue;
        }
        if (buffer.size >= needed && buffer.size != 0)
            return index;
        size_t &found = buffer.size == 0 ? empty : idle;
        if (found == count)
            found = index;
    }
    return empty != count ? empty : idle != count ? idle : first_done;
}

} // namespace renderer::vulkan::texmem
