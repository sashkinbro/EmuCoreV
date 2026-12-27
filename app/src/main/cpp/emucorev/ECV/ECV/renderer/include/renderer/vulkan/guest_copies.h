// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace renderer::vulkan {

// What of the guest memory lies copied for the GPU: the small vertex, index and uniform buffers of the draws. A copy is good
//  - for the rest of its scene: the GPU of the console reads when the scene is kicked, a game leaves the memory alone until then;
//  - for as long as nobody writes to its pages, if they were closed for writing before the copy was made.
// (Sly 2: 2650 small copies a scene, 95 of 100 brought what was there already.)
//
// A page is closed only when it is used again some frames later, a few pages a frame, and one that is written to waits four times as
// long before it is tried again: the pages a game fills every frame cost next to nothing.
// Render thread only, but for Page::closed, which whoever writes to the page sets to 0.
class GuestCopies {
public:
    static constexpr uint32_t page_bits = 12;
    static constexpr size_t places = 16384;
    static constexpr uint32_t unknown_index = ~0u;
    static constexpr uint32_t first_wait = 4, longest_wait = 4096, calm = 600; // frames
    static constexpr uint32_t closed_a_frame = 32;

    struct Page {
        std::atomic<uint64_t> closed{ 0 }; // the moment it was closed for writing, 0: it is open
        uint32_t closed_frame = 0;
        uint32_t next_frame = 0; // not closed before this frame
        uint32_t wait = 0;
        bool tried = false; // closed since the last look at `closed`
    };
    // two in a cache line: thousands are asked for in a scene
    struct alignas(32) Copy {
        uint64_t made = 0;
        uint32_t scene = 0;
        uint32_t address = 0;
        uint32_t size = 0;
        // of exactly the first index_size bytes, taken as indices
        uint32_t index_size = 0;
        uint32_t highest = unknown_index;

        uint32_t max_index(const uint32_t bytes) const { return index_size == bytes ? highest : unknown_index; }
    };

    // A scene begins, or the game may write again in the middle of one
    void begin_scene() { scene++; }
    uint32_t scene_time() const { return scene; }
    void begin_frame() {
        frame++;
        may_close = closed_a_frame;
    }
    // Memory comes to the GPU or leaves it: no copy counts any more, and no page is known to be closed
    void forget_all() {
        nothing_before = ++now;
        scene++;
    }

    // These bytes will be asked for soon
    void prefetch(const uint32_t address) const { __builtin_prefetch(&(*table)[index(address)], 1); }

    // The copy that holds these bytes as they are now; nullptr: they have to be copied
    const Copy *find(const uint32_t address, const uint32_t size) {
        Copy &copy = (*table)[index(address)];
        if (copy.address != address || size > copy.size || copy.made <= nothing_before)
            return nullptr;
        if (copy.scene != scene) {
            if (!untouched(copy))
                return nullptr;
            copy.scene = scene;
        }
        return &copy;
    }

    // Before the bytes are read. close(page address, page) has it closed: from then on the first write sets page->closed to 0.
    template <typename Close>
    void before_copy(const uint32_t address, const uint32_t size, Close &&close) {
        for (uint32_t number = address >> page_bits; number <= last_page(address, size); number++) {
            Page &page = page_at(number);
            const uint64_t closed = page.closed.load(std::memory_order_acquire);
            if (closed > nothing_before)
                continue;
            if (page.tried && closed == 0) {
                page.wait = frame - page.closed_frame > calm ? first_wait : std::min(page.wait * 4, longest_wait);
                page.next_frame = frame + page.wait;
            } else if (page.wait == 0) {
                page.wait = first_wait;
                page.next_frame = frame + first_wait;
            }
            page.tried = false;
            if (frame < page.next_frame || may_close == 0)
                continue;
            may_close--;
            page.tried = true;
            page.closed_frame = frame;
            page.closed.store(++now, std::memory_order_release);
            close(number << page_bits, page);
        }
    }
    void copied(const uint32_t address, const uint32_t size) {
        (*table)[index(address)] = { .made = ++now, .scene = scene, .address = address, .size = size };
    }
    void remember_max_index(const uint32_t address, const uint32_t size, const uint32_t highest) {
        Copy &copy = (*table)[index(address)];
        if (copy.address != address || copy.scene != scene || size > copy.size)
            return;
        copy.index_size = size;
        copy.highest = highest;
    }

    // Keeps the pages alive for the watchers that outlive this
    std::shared_ptr<void> keeper() const { return pages; }

    static constexpr size_t index(const uint32_t address) { return address * 0x9E3779B1u >> 18; }

private:
    static constexpr uint32_t chunk_bits = 10;
    using Chunk = std::array<Page, 1u << chunk_bits>;
    using Pages = std::array<std::unique_ptr<Chunk>, 1u << (32 - page_bits - chunk_bits)>;

    static uint32_t last_page(const uint32_t address, const uint32_t size) { return (address + std::max(size, 1u) - 1) >> page_bits; }
    Page &page_at(const uint32_t number) {
        std::unique_ptr<Chunk> &chunk = pages->at(number >> chunk_bits);
        if (!chunk)
            chunk = std::make_unique<Chunk>();
        return (*chunk)[number & ((1u << chunk_bits) - 1)];
    }
    // every page was closed before the copy was made and is closed still
    bool untouched(const Copy &copy) {
        for (uint32_t number = copy.address >> page_bits; number <= last_page(copy.address, copy.size); number++) {
            const uint64_t closed = page_at(number).closed.load(std::memory_order_acquire);
            if (closed <= nothing_before || closed > copy.made)
                return false;
        }
        return true;
    }

    std::unique_ptr<std::array<Copy, places>> table = std::make_unique<std::array<Copy, places>>();
    std::shared_ptr<Pages> pages = std::make_shared<Pages>();
    uint64_t now = 1; // every closed page and every copy has its own moment
    uint64_t nothing_before = 1;
    uint32_t scene = 1;
    uint32_t frame = 0;
    uint32_t may_close = closed_a_frame;
};

} // namespace renderer::vulkan
