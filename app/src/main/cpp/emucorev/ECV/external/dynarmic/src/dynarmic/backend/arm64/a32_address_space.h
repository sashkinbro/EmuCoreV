/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

#include "dynarmic/backend/arm64/a32_jitstate.h"
#include "dynarmic/backend/arm64/address_space.h"
#include "dynarmic/backend/arm64/guest_flag_use.h"
#include "dynarmic/backend/block_range_information.h"
#include "dynarmic/interface/A32/code_share.h"
#include "dynarmic/interface/A32/config.h"

namespace Dynarmic::Backend::Arm64 {

struct EmittedBlockInfo;

class A32AddressSpace final : public AddressSpace {
public:
    explicit A32AddressSpace(const A32::UserConfig& conf);

    IR::Block GenerateIR(IR::LocationDescriptor) override;

    // From here on any thread may call at any time, whatever the others do.

    // What a thread needs to run code from here
    ThreadCode NewThreadCode();
    void Join(ThreadCode& thread);
    void Leave(ThreadCode& thread);
    // The code for the place; if there is none to be had any more, that which leaves Run. remember: the thread will ask for it often
    CodePtr CodeFor(IR::LocationDescriptor location, A32JitState& state, ThreadCode& thread, bool remember);

    void InvalidateCacheRanges(const boost::icl::interval_set<u32>& ranges);
    // Everybody who runs code from here comes out of Run soon, with no reason to halt
    void Retire();
    bool Retired() const { return retired; }
    const void* CodeTableOf(size_t mode) const { return code_table.Data(mode); }

    // code_share.h
    using Place = A32::CodeShare::Place;
    using Experience = A32::CodeShare::Experience;
    bool TranslateAhead(const A32::UserConfig& helper);
    Experience Learned();
    // From here on code is foreseen. Sorted by address
    void Expect(std::shared_ptr<const std::vector<Place>> places);

protected:
    friend class A32Core;

    void EmitPrelude(A32::UserCallbacks* callbacks);
    IR::Block Translate(IR::LocationDescriptor descriptor) const;
    // Translated, up to where the flags matter that the blocks behind it read
    IR::Block Prepare(IR::LocationDescriptor descriptor);
    std::vector<u32> CodeOf(const IR::Block& block) const;
    u32 CodeWordAt(IR::LocationDescriptor location) const;
    std::optional<IR::LocationDescriptor> BlockBehind(const IR::Block& block) const override;
    EmitConfig GetEmitConfig() override;
    void RegisterNewBasicBlock(const IR::Block& block, const EmittedBlockInfo& block_info) override;
    void RemoveWrongCode() override;
    FakeCall FastmemCallback(u64 host_pc) override;
    void HasNoCodeYet(IR::LocationDescriptor location) override;

    // The mutex for a thread of the guest: the one who translates ahead takes it again and again, and stays away while somebody waits here.
    // Without that a thread that is born, ends or meets a watched page can lose the mutex to it for many milliseconds.
    class GuestLock {
    public:
        explicit GuestLock(A32AddressSpace& space)
                : lock(space.mutex, std::defer_lock) {
            space.waiting.fetch_add(1, std::memory_order_relaxed);
            lock.lock();
            space.waiting.fetch_sub(1, std::memory_order_relaxed);
        }

    private:
        std::unique_lock<std::mutex> lock;
    };

    std::mutex mutex;
    const A32::UserConfig conf;                // what all threads have in common
    const A32::UserConfig* serving = nullptr;  // that of the thread code is made for right now
    std::atomic<int> waiting = 0;              // threads of the guest that wait for the mutex
    std::atomic<u32> translated_for_threads = 0;
    u32 translated_for_threads_seen = 0;       // by the one who translates ahead
    std::vector<Place> entries;
    std::deque<Place> expected;
    // What only code that nobody runs yet leads to: the rest of the program. There is time for that, so it gets a small part of a core.
    std::deque<Place> someday;
    std::chrono::steady_clock::duration spent_on_someday{};
    std::condition_variable something_expected;
    std::shared_ptr<const std::vector<Place>> known;  // null: nobody translates ahead
    BlockRangeInformation<u32> block_ranges;
    GuestFlagUse flag_use;
    // Blocks that were only looked at are mostly the next to be needed
    struct PreparedBlock {
        IR::Block block;
        std::vector<u32> code;  // code may appear without any word about it, as long as it never ran
    };
    std::vector<PreparedBlock> prepared;
    size_t next_prepared = 0;
    boost::icl::interval_set<u32> wrong_code;  // see start_over; empty: all of it
};

}  // namespace Dynarmic::Backend::Arm64
