/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include <cstdlib>
#include <map>
#include <memory>
#include <optional>

#include <mcl/stdint.hpp>
#include <oaknut/code_block.hpp>
#include <oaknut/oaknut.hpp>
#include <tsl/robin_map.h>
#include <tsl/robin_set.h>

#include "dynarmic/backend/arm64/emit_arm64.h"
#include "dynarmic/backend/arm64/fastmem.h"
#include "dynarmic/backend/arm64/stack_layout.h"
#include "dynarmic/interface/halt_reason.h"
#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/location_descriptor.h"

namespace Dynarmic::Backend::Arm64 {

class AddressSpace {
public:
    explicit AddressSpace(size_t code_cache_size);
    virtual ~AddressSpace();

    virtual IR::Block GenerateIR(IR::LocationDescriptor) = 0;

    CodePtr Get(IR::LocationDescriptor descriptor);

    // Returns "most likely" LocationDescriptor assocated with the emitted code at that location
    std::optional<IR::LocationDescriptor> ReverseGetLocation(CodePtr host_pc);

    // Returns "most likely" entry_point associated with the emitted code at that location
    CodePtr ReverseGetEntryPoint(CodePtr host_pc);

    CodePtr GetOrEmit(IR::LocationDescriptor descriptor);

    void InvalidateBasicBlocks(const tsl::robin_set<IR::LocationDescriptor>& descriptors);

    virtual void ClearCache();

    void DumpDisassembly() const;

protected:
    // GenerateIR found out that what it took for granted is wrong: the code this concerns goes, and it is asked again
    bool start_over = false;
    virtual void RemoveWrongCode() = 0;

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
    void Link(EmittedBlockInfo& block);
    void LinkBlockLinks(const EmittedBlockInfo& block_info, IR::LocationDescriptor target_descriptor, const CodePtr target_ptr);
    void RelinkForDescriptor(IR::LocationDescriptor target_descriptor, CodePtr target_ptr);

    FakeCall FastmemCallback(u64 host_pc);

    // Guest location -> code, looked up by the emitted dispatcher itself. A copy of what block_entries holds: an entry leaves
    // together with its block. Zero pages mean "empty", so a thread only pays for the part it uses.
    struct FastDispatchEntry {
        u64 inverted_location;
        CodePtr code_ptr;
    };
    static constexpr size_t fast_dispatch_bits = 13;
    static size_t FastDispatchIndex(u64 location) {
        const u32 pc = static_cast<u32>(location);
        return ((pc ^ (pc >> fast_dispatch_bits)) >> 1) & ((size_t{1} << fast_dispatch_bits) - 1);
    }
    void AllocateFastDispatchTable();
    void RemoveFastDispatchEntry(IR::LocationDescriptor descriptor);

    struct FreeDeleter {
        void operator()(void* p) const { std::free(p); }
    };
    std::unique_ptr<FastDispatchEntry[], FreeDeleter> fast_dispatch_table;  // null: not used by this frontend

    // The ring of the return stack, see stack_layout.h
    void AllocateReturnStack();
    void ForgetReturns();
    RSBEntry* ReturnStackBase() const { return return_stack ? return_stack.get() + 1 : nullptr; }
    struct FreeReturnStack {
        void operator()(RSBEntry* memory) const;
    };
    std::unique_ptr<RSBEntry, FreeReturnStack> return_stack;  // null: not used. The first entry never matches.
    u64 return_stack_full_at = 0;                             // the instruction that found it full

    const size_t code_cache_size;
    oaknut::CodeBlock mem;
    oaknut::CodeGenerator code;

    // A IR::LocationDescriptor will have one current CodePtr.
    // However, there can be multiple other CodePtrs which are older, previously invalidated blocks.
    tsl::robin_map<IR::LocationDescriptor, CodePtr> block_entries;
    std::map<CodePtr, IR::LocationDescriptor> reverse_block_entries;
    tsl::robin_map<CodePtr, std::unique_ptr<EmittedBlockInfo>> block_infos;
    tsl::robin_map<IR::LocationDescriptor, std::vector<CodePtr>> block_references;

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
    } prelude_info;
};

}  // namespace Dynarmic::Backend::Arm64
