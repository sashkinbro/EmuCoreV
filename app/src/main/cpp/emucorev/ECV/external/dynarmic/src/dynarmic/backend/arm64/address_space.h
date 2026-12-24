/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include <array>
#include <atomic>
#include <cstdlib>
#include <deque>
#include <memory>
#include <optional>
#include <vector>

#include <mcl/stdint.hpp>
#include <oaknut/code_block.hpp>
#include <oaknut/oaknut.hpp>
#include <tsl/robin_map.h>
#include <tsl/robin_set.h>

#include "dynarmic/backend/arm64/code_table.h"
#include "dynarmic/backend/arm64/emit_arm64.h"
#include "dynarmic/backend/arm64/fastmem.h"
#include "dynarmic/backend/arm64/location_map.h"
#include "dynarmic/backend/arm64/stack_layout.h"
#include "dynarmic/interface/halt_reason.h"
#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/location_descriptor.h"

namespace Dynarmic::Backend::Arm64 {

// What every thread has of its own of the code it shares with the others
class ThreadCode {
public:
    // Guest location -> code, looked up by the emitted dispatcher itself. A copy of what block_entries holds: an entry leaves
    // together with its block. Zero pages mean "empty", so a thread only pays for the part it uses.
    // The thread fills it itself; others only take entries away, by the location alone.
    // Two entries share an index, the younger one comes first: with one, two functions that are called in turn pushed each other out for ever.
    struct FastDispatchEntry {
        u64 inverted_location;
        CodePtr code_ptr;
    };
    static constexpr size_t fast_dispatch_bits = 13;
    static constexpr size_t fast_dispatch_ways = 2;
    static size_t FastDispatchIndex(u64 location) {
        const u32 pc = static_cast<u32>(location);
        return (((pc ^ (pc >> fast_dispatch_bits)) >> 1) & ((size_t{1} << fast_dispatch_bits) - 1)) * fast_dispatch_ways;
    }
    void AllocateFastDispatchTable();
    void AddFastDispatchEntry(IR::LocationDescriptor descriptor, CodePtr code_ptr);
    // The same look-up as in the emitted dispatcher, for the thread itself; null if the entry is not there
    CodePtr FindFast(IR::LocationDescriptor descriptor) const {
        if (!fast_dispatch_table) {
            return nullptr;
        }
        const FastDispatchEntry* const entries = &fast_dispatch_table[FastDispatchIndex(descriptor.Value())];
        for (size_t i = 0; i < fast_dispatch_ways; i++) {
            if (__atomic_load_n(&entries[i].inverted_location, __ATOMIC_RELAXED) == ~descriptor.Value()) {
                return entries[i].code_ptr;
            }
        }
        return nullptr;
    }
    void RemoveFastDispatchEntry(IR::LocationDescriptor descriptor);
    void RemoveAllFastDispatchEntries();
    void* FastDispatchTable() const { return fast_dispatch_table.get(); }

    // The ring of the return stack, see stack_layout.h
    void AllocateReturnStack();
    void ForgetReturns();
    RSBEntry* ReturnStackBase() const { return return_stack ? return_stack.get() + 1 : nullptr; }

private:
    struct FreeDeleter {
        void operator()(void* p) const { std::free(p); }
    };
    std::unique_ptr<FastDispatchEntry[], FreeDeleter> fast_dispatch_table;  // null: not used
    struct FreeReturnStack {
        void operator()(RSBEntry* memory) const;
    };
    std::unique_ptr<RSBEntry, FreeReturnStack> return_stack;  // null: not used. The first entry never matches.
};

class AddressSpace {
public:
    explicit AddressSpace(size_t code_cache_size);
    virtual ~AddressSpace();

    virtual IR::Block GenerateIR(IR::LocationDescriptor) = 0;

    CodePtr Get(IR::LocationDescriptor descriptor);

    // Null if the code can not be had now (see `ahead` and `retired`)
    CodePtr GetOrEmit(IR::LocationDescriptor descriptor);

    void InvalidateBasicBlocks(const tsl::robin_set<IR::LocationDescriptor>& descriptors);

    void DumpDisassembly() const;

protected:
    // GenerateIR found out that what it took for granted is wrong: the code this concerns goes, and it is asked again
    bool start_over = false;
    virtual void RemoveWrongCode() = 0;
    // The code is not needed yet: nothing that is taken for granted changes for its sake
    bool ahead = false;

    virtual EmitConfig GetEmitConfig() = 0;
    virtual void RegisterNewBasicBlock(const IR::Block& block, const EmittedBlockInfo& block_info) = 0;

    void ProtectCodeMemory() {
#if defined(DYNARMIC_ENABLE_NO_EXECUTE_SUPPORT) || defined(__APPLE__) || defined(__OpenBSD__)
        mem.protect();
#endif
    }

    void UnprotectCodeMemory() {
#if defined(DYNARMIC_ENABLE_NO_EXECUTE_SUPPORT) || defined(__APPLE__) || defined(__OpenBSD__)
        mem.unprotect();
#endif
    }

    size_t GetRemainingSize();
    static constexpr size_t max_blocks_at_once = 8;
    // Where the last branch of a block goes: the block to put right behind it, if there is one to foresee
    virtual std::optional<IR::LocationDescriptor> BlockBehind(const IR::Block& block) const = 0;
    CodePtr Emit(std::vector<IR::Block>& blocks);
    // The branches of new code to what is there already
    void ConnectNewBlock(const EmittedBlockInfo& block, IR::LocationDescriptor location);
    void RelinkForDescriptor(IR::LocationDescriptor target_descriptor, CodePtr target_ptr);

    virtual FakeCall FastmemCallback(u64 host_pc);

    static constexpr size_t fast_dispatch_bits = ThreadCode::fast_dispatch_bits;

    // Everything here is for one thread at a time, but the code itself runs in all of them meanwhile. So code that was emitted once stays as
    // it is, also after its block is gone: only the branches between blocks change.
    std::vector<ThreadCode*> threads;
    // Nobody may come back into this code, and no new code gets in: the cache is full, or somebody wants a new start
    std::atomic<bool> retired = false;
    // Branches of the code that lead to no block yet
    virtual void HasNoCodeYet(IR::LocationDescriptor) {}
    // Not even the blocks that are left may be entered: everybody who runs one comes to the dispatcher at its end
    void ForgetAllBlocks();

    const size_t code_cache_size;
    oaknut::CodeBlock mem;
    oaknut::CodeGenerator code;

    // A IR::LocationDescriptor will have one current CodePtr.
    // However, there can be multiple other CodePtrs which are older, previously invalidated blocks.
    LocationMap<CodePtr> block_entries;
    CodeTable code_table;

    // What is kept of every block that was ever emitted. There are hundreds of thousands of them, so this is packed: offsets are from the
    // start of the code, and lists instead of an allocation for each block. All of them grow in the order of the code.
    struct Block {
        IR::LocationDescriptor location;
        u32 entry_point;
        u32 first_access;  // up to that of the next block
    };
    std::deque<Block> emitted_blocks;
    // A memory access that may fault
    struct Access {
        u32 offset;
        u32 fallback;
        u32 name : 31;  // of the instruction in its block, see DoNotFastmemMarker
        u32 recompile : 1;
    };
    std::deque<Access> accesses;
    // A branch to another block
    static constexpr u32 no_link = ~u32(0);
    struct Link {
        IR::LocationDescriptor target;
        u32 offset : 30;
        u32 type : 2;  // BlockRelocationType
        u32 unlinked;
        u32 condition;
        u32 next;  // of those to the same target
    };
    std::deque<Link> links;
    LocationMap<u32> links_to;  // the newest one

    CodePtr CodeAt(u32 offset) const { return reinterpret_cast<CodePtr>(mem.ptr()) + offset; }
    u32 OffsetOf(CodePtr ptr) const { return static_cast<u32>(ptr - reinterpret_cast<CodePtr>(mem.ptr())); }
    void SetLink(const Link& link, CodePtr target_ptr);

    ExceptionHandler exception_handler;
    FastmemManager fastmem_manager;

    struct PreludeInfo {
        std::ptrdiff_t end_of_prelude;

        using RunCodeFuncType = HaltReason (*)(CodePtr entry_point, void* jit_state, volatile u32* halt_reason);
        RunCodeFuncType run_code;
        RunCodeFuncType step_code;
        void* return_to_dispatcher;
        void* dispatch_to;
        void* return_stack_full;
        void* call_return_to_dispatcher;
        void* call_dispatch_to;
        std::array<void*, CodeTable::modes.size()> dispatch_in_mode;
        std::array<void*, CodeTable::modes.size()> call_dispatch_in_mode;
        void* return_from_run_code;

        void* read_memory_8;
        void* read_memory_16;
        void* read_memory_32;
        void* read_memory_64;
        void* read_memory_128;
        void* wrapped_read_memory_8;
        void* wrapped_read_memory_16;
        void* wrapped_read_memory_32;
        void* wrapped_read_memory_64;
        void* wrapped_read_memory_128;
        void* exclusive_read_memory_8;
        void* exclusive_read_memory_16;
        void* exclusive_read_memory_32;
        void* exclusive_read_memory_64;
        void* exclusive_read_memory_128;
        void* write_memory_8;
        void* write_memory_16;
        void* write_memory_32;
        void* write_memory_64;
        void* write_memory_128;
        void* wrapped_write_memory_8;
        void* wrapped_write_memory_16;
        void* wrapped_write_memory_32;
        void* wrapped_write_memory_64;
        void* wrapped_write_memory_128;
        void* exclusive_write_memory_8;
        void* exclusive_write_memory_16;
        void* exclusive_write_memory_32;
        void* exclusive_write_memory_64;
        void* exclusive_write_memory_128;

        void* call_svc;
        void* exception_raised;
        void* dc_raised;
        void* ic_raised;
        void* isb_raised;

        void* get_cntpct;
        void* add_ticks;
        void* get_ticks_remaining;
    } prelude_info{};
};

}  // namespace Dynarmic::Backend::Arm64
