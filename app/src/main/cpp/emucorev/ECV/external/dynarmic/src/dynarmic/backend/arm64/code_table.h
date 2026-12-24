/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <type_traits>

namespace Dynarmic::Backend::Arm64 {

// Where the code of a guest address is, for branches through a register. The emitted dispatcher reads it, and all threads share it: what one
// of them found the others need not look for, and the cache of the host holds it once.
//
// An entry is one word that is read and written as a whole: the guest address as a branch gets it (bit 0: Thumb) in the lower half, the offset
// from the start of the code in the upper one. Neighbours in the guest are neighbours here, so the functions of a class share a cache line.
// There is a table for each of the two modes of the FPU that programs use, and only code without an IT state is in them. That is nearly all of
// it, and there an address alone names the code.
class CodeTable {
    using u32 = std::uint32_t;
    using u64 = std::uint64_t;

public:
    // The upper half of the location, without the T flag: default NaN and flush to zero (what a thread of the console starts with), and nothing
    static constexpr std::array<u32, 2> modes{0x0300'0000, 0};
    static constexpr size_t index_bits = 16;
    static constexpr size_t index_shift = 2;
    static constexpr size_t fold_shift = index_bits - 1;

    static constexpr size_t Index(u32 address) {
        return ((address ^ (address >> fold_shift)) >> index_shift) & ((size_t{1} << index_bits) - 1);
    }

    // The memory comes as zero pages: only what is used costs something
    CodeTable()
            : entries(static_cast<Entry*>(std::calloc(modes.size() << index_bits, sizeof(Entry)))) {
        if (!entries) {
            std::abort();
        }
        Clear();
    }

    const void* Data(size_t mode) const { return &entries[mode << index_bits]; }

    void Add(u64 location, u32 offset) {
        if (Entry* const entry = EntryOf(location)) {
            entry->store((u64{offset} << 32) | Address(location), std::memory_order_release);
        }
    }

    void Remove(u64 location) {
        Entry* const entry = EntryOf(location);
        if (entry && static_cast<u32>(entry->load(std::memory_order_relaxed)) == Address(location)) {
            entry->store(Nothing(entry - entries.get()), std::memory_order_relaxed);
        }
    }

    void Clear() {
        for (size_t i = 0; i < modes.size() << index_bits; i++) {
            if (entries[i].load(std::memory_order_relaxed) != Nothing(i)) {
                entries[i].store(Nothing(i), std::memory_order_relaxed);
            }
        }
    }

    // What the emitted code does; 0 if it is not there
    u32 Find(size_t mode, u32 address) const {
        const u64 entry = entries[(mode << index_bits) + Index(address)].load(std::memory_order_acquire);
        return static_cast<u32>(entry) == address ? static_cast<u32>(entry >> 32) : 0;
    }

private:
    using Entry = std::atomic<u64>;
    static_assert(sizeof(Entry) == sizeof(u64) && Entry::is_always_lock_free && std::is_trivially_destructible_v<Entry>);

    // An address that has another index: nobody finds an empty entry
    static constexpr u64 Nothing(size_t i) { return (i & ((size_t{1} << index_bits) - 1)) == 0 ? u64{1} << index_shift : 0; }

    Entry* EntryOf(u64 location) const {
        for (size_t mode = 0; mode < modes.size(); mode++) {
            if ((static_cast<u32>(location >> 32) & ~u32{1}) == modes[mode]) {
                return &entries[(mode << index_bits) + Index(Address(location))];
            }
        }
        return nullptr;
    }
    static constexpr u32 Address(u64 location) { return static_cast<u32>(location) | (static_cast<u32>(location >> 32) & 1); }

    struct FreeDeleter {
        void operator()(Entry* p) const { std::free(p); }
    };
    std::unique_ptr<Entry[], FreeDeleter> entries;
};
static_assert(CodeTable::Index(1u << CodeTable::index_shift) != 0 && CodeTable::Index(0) == 0);

}  // namespace Dynarmic::Backend::Arm64
