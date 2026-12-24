// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace renderer::vulkan {

// Counts how often a handle value was destroyed. The driver gives the value of a destroyed view or sampler to a new one: a descriptor set
// written with the old one names it no more. Several handles share a count, which only costs a set that is written once more.
class HandleGenerations {
public:
    void destroyed(const uint64_t handle) { slot(handle).fetch_add(1, std::memory_order_release); }
    uint32_t of(const uint64_t handle) const { return const_cast<HandleGenerations *>(this)->slot(handle).load(std::memory_order_acquire); }

private:
    std::atomic<uint32_t> &slot(const uint64_t handle) { return counts[(handle * 0x9E3779B97F4A7C15ull) >> 52]; }
    std::array<std::atomic<uint32_t>, 4096> counts{};
};
inline HandleGenerations descriptor_handles;

struct BoundTexture {
    uint64_t sampler = 0, view = 0;
    uint32_t layout = 0;
    uint32_t generation = 0; // of the two handles together: both counts only grow, so the sum never comes back

    BoundTexture() = default;
    BoundTexture(const uint64_t sampler, const uint64_t view, const uint32_t layout, const HandleGenerations &handles = descriptor_handles)
        : sampler(sampler)
        , view(view)
        , layout(layout)
        , generation(handles.of(sampler) + handles.of(view)) {}
    bool operator==(const BoundTexture &) const = default;
};

// The descriptor sets of one frame slot that hold `width` textures. A set keeps what was written into it, and a draw that binds the same
// textures again, in this frame or when the slot comes round, gets it back without a write. Sets are written only when no frame in flight
// uses them: begin_round() is called once the GPU is done with the slot, and a set handed out since then is never written again.
template <typename Set>
class TextureSets {
public:
    struct Result {
        Set set{};
        bool write = false; // the caller has to write the textures into it
    };

    void begin_round() {
        round++;
        hand = 0;
    }
    void add(const Set *begin, const size_t count, const uint32_t set_width) {
        width = set_width;
        for (size_t i = 0; i < count; i++)
            entries.push_back(Entry{ begin[i], 0, 0, none });
        contents.resize(entries.size() * width);
    }
    void clear() { *this = TextureSets(); }
    size_t size() const { return entries.size(); }

    // false: there is no set to hand out, add() some
    bool find(const BoundTexture *textures, Result &result) {
        if (entries.empty())
            return false;
        const uint64_t hash = hash_of(textures);
        for (uint32_t i = heads.empty() ? none : heads[hash & (heads.size() - 1)]; i != none; i = entries[i].next) {
            Entry &entry = entries[i];
            if (entry.hash == hash && std::memcmp(&contents[size_t(i) * width], textures, width * sizeof(BoundTexture)) == 0) {
                entry.last_round = round;
                result = { entry.set, false };
                return true;
            }
        }
        const uint32_t index = free_entry();
        if (index == none)
            return false;
        if (heads.size() < entries.size())
            rebuild(entries.size() * 2);
        unlink(index);
        Entry &entry = entries[index];
        entry.hash = hash;
        entry.last_round = round;
        std::memcpy(&contents[size_t(index) * width], textures, width * sizeof(BoundTexture));
        link(index);
        result = { entry.set, true };
        return true;
    }

private:
    static constexpr uint32_t none = ~0u;
    // a set not asked for in so many rounds is taken for something else while there are few of them; from `many` on any set that is not in use
    static constexpr uint64_t old_after = 8;
    static constexpr size_t many = 1024;

    struct Entry {
        Set set{};
        uint64_t hash = 0;
        uint64_t last_round = 0; // 0: never written
        uint32_t next = none;
    };

    uint64_t hash_of(const BoundTexture *textures) const {
        uint64_t h = width;
        const auto mix = [&](const uint64_t v) {
            h = (h ^ v) * 0x9E3779B97F4A7C15ull;
            h ^= h >> 32;
        };
        for (uint32_t i = 0; i < width; i++) {
            mix(textures[i].sampler);
            mix(textures[i].view);
            mix(uint64_t(textures[i].generation) << 32 | textures[i].layout);
        }
        return h;
    }
    // the hand goes round once per frame at most: what it has passed was in use or too young
    uint32_t free_entry() {
        const uint64_t age = entries.size() >= many ? 1 : old_after;
        for (; hand < entries.size(); hand++) {
            const Entry &entry = entries[hand];
            if (entry.last_round == 0 || round - entry.last_round >= age)
                return static_cast<uint32_t>(hand++);
        }
        return none;
    }
    void link(const uint32_t index) {
        uint32_t &head = heads[entries[index].hash & (heads.size() - 1)];
        entries[index].next = head;
        head = index;
    }
    void unlink(const uint32_t index) {
        if (entries[index].last_round == 0)
            return;
        for (uint32_t *at = &heads[entries[index].hash & (heads.size() - 1)]; *at != none; at = &entries[*at].next) {
            if (*at == index) {
                *at = entries[index].next;
                return;
            }
        }
    }
    void rebuild(const size_t wanted) {
        size_t buckets = 64;
        while (buckets < wanted)
            buckets *= 2;
        heads.assign(buckets, none);
        for (uint32_t i = 0; i < entries.size(); i++)
            if (entries[i].last_round != 0)
                link(i);
    }

    uint32_t width = 0;
    uint64_t round = 1;
    size_t hand = 0;
    std::vector<Entry> entries;
    std::vector<BoundTexture> contents; // width of them for every entry
    std::vector<uint32_t> heads; // a power of two
};

} // namespace renderer::vulkan
