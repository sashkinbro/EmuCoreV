/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include <sys/mman.h>

#include <cstring>
#include <algorithm>
#include <cstdio>

#include <mcl/bit_cast.hpp>

#include "dynarmic/backend/arm64/address_space.h"
#include "dynarmic/backend/arm64/abi.h"
#include "dynarmic/backend/arm64/devirtualize.h"
#include "dynarmic/backend/arm64/emit_arm64.h"
#include "dynarmic/backend/arm64/stack_layout.h"
#include "dynarmic/common/cast_util.h"
#include "dynarmic/common/fp/fpcr.h"
#include "dynarmic/common/llvm_disassemble.h"
#include "dynarmic/interface/exclusive_monitor.h"

namespace Dynarmic::Backend::Arm64 {

AddressSpace::AddressSpace(size_t code_cache_size)
        : code_cache_size(code_cache_size)
        , mem(code_cache_size)
        , code(mem.ptr(), mem.ptr())
        , fastmem_manager(exception_handler) {
    ASSERT_MSG(code_cache_size <= 128 * 1024 * 1024, "code_cache_size > 128 MiB not currently supported");

    exception_handler.Register(mem, code_cache_size);
    exception_handler.SetFastmemCallback([this](u64 host_pc) {
        return FastmemCallback(host_pc);
    });
}

AddressSpace::~AddressSpace() = default;

CodePtr AddressSpace::Get(IR::LocationDescriptor descriptor) {
    const CodePtr* const entry = block_entries.Find(descriptor.Value());
    return entry ? *entry : nullptr;
}

CodePtr AddressSpace::GetOrEmit(IR::LocationDescriptor descriptor) {
    if (CodePtr block_entry = Get(descriptor)) {
        return block_entry;
    }

    // The blocks that most likely come behind this one go right behind it
    std::vector<IR::Block> blocks;
    blocks.push_back(GenerateIR(descriptor));
    while (blocks.size() < (ECV_LAB_OFF(lab_block_groups) ? 1 : max_blocks_at_once)) {
        const auto next = BlockBehind(blocks.back());
        if (!next || Get(*next) || std::any_of(blocks.begin(), blocks.end(), [&](const IR::Block& b) { return b.Location() == *next; })) {
            break;
        }
        blocks.push_back(GenerateIR(*next));
    }
    if (std::exchange(start_over, false)) {
        if (ahead) {
            return nullptr;
        }
        RemoveWrongCode();
        return GetOrEmit(descriptor);
    }
    if (GetRemainingSize() < 1024 * 1024) {
        retired = true;
        ForgetAllBlocks();
        return nullptr;
    }
    return Emit(blocks);
}

void AddressSpace::InvalidateBasicBlocks(const tsl::robin_set<IR::LocationDescriptor>& descriptors) {
    UnprotectCodeMemory();

    for (const auto& descriptor : descriptors) {
        if (!block_entries.Find(descriptor.Value())) {
            continue;
        }

        // Unlink before removal because InvalidateBasicBlocks can be called within a fastmem callback,
        // and the currently executing block may have references to itself which need to be unlinked.
        RelinkForDescriptor(descriptor, nullptr);
        code_table.Remove(descriptor.Value());
        for (ThreadCode* const thread : threads) {
            thread->RemoveFastDispatchEntry(descriptor);
        }

        block_entries.Erase(descriptor.Value());
    }

    ProtectCodeMemory();
}

void AddressSpace::ForgetAllBlocks() {
    for (const Link& link : links) {
        SetLink(link, nullptr);
    }
    mem.invalidate(mem.ptr(), static_cast<std::size_t>(code.offset()));
    block_entries.Clear();
    links_to.Clear();
    code_table.Clear();
    for (ThreadCode* const thread : threads) {
        thread->RemoveAllFastDispatchEntries();
    }
}

void ThreadCode::AllocateFastDispatchTable() {
    fast_dispatch_table.reset(static_cast<FastDispatchEntry*>(std::calloc(fast_dispatch_ways << fast_dispatch_bits, sizeof(FastDispatchEntry))));
    ASSERT(fast_dispatch_table);
}

void ThreadCode::AddFastDispatchEntry(IR::LocationDescriptor descriptor, CodePtr code_ptr) {
    if (fast_dispatch_table) {
        FastDispatchEntry* const entries = &fast_dispatch_table[FastDispatchIndex(descriptor.Value())];
        if (entries[0].inverted_location != ~descriptor.Value()) {
            entries[1] = entries[0];
        }
        entries[0] = {~descriptor.Value(), code_ptr};
    }
}

static void TakeAway(ThreadCode::FastDispatchEntry& entry) {
    __atomic_store_n(&entry.inverted_location, u64(0), __ATOMIC_RELAXED);
}

void ThreadCode::RemoveFastDispatchEntry(IR::LocationDescriptor descriptor) {
    if (!fast_dispatch_table) {
        return;
    }
    FastDispatchEntry* const entries = &fast_dispatch_table[FastDispatchIndex(descriptor.Value())];
    for (size_t i = 0; i < fast_dispatch_ways; i++) {
        if (entries[i].inverted_location == ~descriptor.Value()) {
            TakeAway(entries[i]);
        }
    }
}

void ThreadCode::RemoveAllFastDispatchEntries() {
    if (!fast_dispatch_table) {
        return;
    }
    for (size_t i = 0; i < fast_dispatch_ways << fast_dispatch_bits; i++) {
        if (fast_dispatch_table[i].inverted_location != 0) {
            TakeAway(fast_dispatch_table[i]);
        }
    }
}

void ThreadCode::AllocateReturnStack() {
    void* const memory = mmap(nullptr, 2 * RSBSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ASSERT(memory != MAP_FAILED && mprotect(memory, RSBSize, PROT_READ | PROT_WRITE) == 0);
    return_stack.reset(static_cast<RSBEntry*>(memory));
    ForgetReturns();
}

void ThreadCode::FreeReturnStack::operator()(RSBEntry* memory) const {
    munmap(memory, 2 * RSBSize);
}

void ThreadCode::ForgetReturns() {
    if (return_stack) {
        std::fill_n(return_stack.get(), RSBCount, RSBEntry{~u64(0), 0});
    }
}

void AddressSpace::DumpDisassembly() const {
    for (u32* ptr = mem.ptr(); ptr < code.xptr<u32*>(); ptr++) {
        std::printf("%s", Common::DisassembleAArch64(*ptr, mcl::bit_cast<u64>(ptr)).c_str());
    }
}

size_t AddressSpace::GetRemainingSize() {
    return code_cache_size - static_cast<size_t>(code.offset());
}

CodePtr AddressSpace::Emit(std::vector<IR::Block>& blocks) {
    UnprotectCodeMemory();

    const CodePtr begin = code.xptr<CodePtr>();
    std::vector<EmittedBlockInfo> infos = EmitArm64(code, blocks, GetEmitConfig(), fastmem_manager);

    for (size_t i = 0; i < blocks.size(); i++) {
        ASSERT(block_entries.Insert(blocks[i].Location().Value(), infos[i].entry_point).second);
    }
    for (size_t i = 0; i < blocks.size(); i++) {
        ConnectNewBlock(infos[i], blocks[i].Location());
    }
    // Whole before anybody can come here from the blocks there are
    mem.invalidate(reinterpret_cast<u32*>(begin), code.xptr<CodePtr>() - begin);
    for (size_t i = 0; i < blocks.size(); i++) {
        RelinkForDescriptor(blocks[i].Location(), infos[i].entry_point);
    }
    ProtectCodeMemory();

    for (size_t i = 0; i < blocks.size(); i++) {
        RegisterNewBasicBlock(blocks[i], infos[i]);
    }

    return infos[0].entry_point;
}

void AddressSpace::ConnectNewBlock(const EmittedBlockInfo& block_info, IR::LocationDescriptor location) {
    using namespace oaknut;
    using namespace oaknut::util;

    for (auto [ptr_offset, target] : block_info.relocations) {
        CodeGenerator c{mem.ptr(), mem.ptr()};
        c.set_xptr(reinterpret_cast<u32*>(block_info.entry_point + ptr_offset));

        switch (target) {
        case LinkTarget::ReturnToDispatcher:
            c.B(prelude_info.return_to_dispatcher);
            break;
        case LinkTarget::CallDispatcher:
            c.BL(prelude_info.call_return_to_dispatcher);
            break;
        case LinkTarget::DispatchTo:
            c.B(prelude_info.dispatch_to);
            break;
        case LinkTarget::CallDispatchTo:
            c.BL(prelude_info.call_dispatch_to);
            break;
        case LinkTarget::DispatchInMode0:
            c.B(prelude_info.dispatch_in_mode[0]);
            break;
        case LinkTarget::DispatchInMode1:
            c.B(prelude_info.dispatch_in_mode[1]);
            break;
        case LinkTarget::CallDispatchInMode0:
            c.BL(prelude_info.call_dispatch_in_mode[0]);
            break;
        case LinkTarget::CallDispatchInMode1:
            c.BL(prelude_info.call_dispatch_in_mode[1]);
            break;
        case LinkTarget::ReturnFromRunCode:
            c.B(prelude_info.return_from_run_code);
            break;
        case LinkTarget::ReadMemory8:
            c.BL(prelude_info.read_memory_8);
            break;
        case LinkTarget::ReadMemory16:
            c.BL(prelude_info.read_memory_16);
            break;
        case LinkTarget::ReadMemory32:
            c.BL(prelude_info.read_memory_32);
            break;
        case LinkTarget::ReadMemory64:
            c.BL(prelude_info.read_memory_64);
            break;
        case LinkTarget::ReadMemory128:
            c.BL(prelude_info.read_memory_128);
            break;
        case LinkTarget::WrappedReadMemory8:
            c.BL(prelude_info.wrapped_read_memory_8);
            break;
        case LinkTarget::WrappedReadMemory16:
            c.BL(prelude_info.wrapped_read_memory_16);
            break;
        case LinkTarget::WrappedReadMemory32:
            c.BL(prelude_info.wrapped_read_memory_32);
            break;
        case LinkTarget::WrappedReadMemory64:
            c.BL(prelude_info.wrapped_read_memory_64);
            break;
        case LinkTarget::WrappedReadMemory128:
            c.BL(prelude_info.wrapped_read_memory_128);
            break;
        case LinkTarget::ExclusiveReadMemory8:
            c.BL(prelude_info.exclusive_read_memory_8);
            break;
        case LinkTarget::ExclusiveReadMemory16:
            c.BL(prelude_info.exclusive_read_memory_16);
            break;
        case LinkTarget::ExclusiveReadMemory32:
            c.BL(prelude_info.exclusive_read_memory_32);
            break;
        case LinkTarget::ExclusiveReadMemory64:
            c.BL(prelude_info.exclusive_read_memory_64);
            break;
        case LinkTarget::ExclusiveReadMemory128:
            c.BL(prelude_info.exclusive_read_memory_128);
            break;
        case LinkTarget::WriteMemory8:
            c.BL(prelude_info.write_memory_8);
            break;
        case LinkTarget::WriteMemory16:
            c.BL(prelude_info.write_memory_16);
            break;
        case LinkTarget::WriteMemory32:
            c.BL(prelude_info.write_memory_32);
            break;
        case LinkTarget::WriteMemory64:
            c.BL(prelude_info.write_memory_64);
            break;
        case LinkTarget::WriteMemory128:
            c.BL(prelude_info.write_memory_128);
            break;
        case LinkTarget::WrappedWriteMemory8:
            c.BL(prelude_info.wrapped_write_memory_8);
            break;
        case LinkTarget::WrappedWriteMemory16:
            c.BL(prelude_info.wrapped_write_memory_16);
            break;
        case LinkTarget::WrappedWriteMemory32:
            c.BL(prelude_info.wrapped_write_memory_32);
            break;
        case LinkTarget::WrappedWriteMemory64:
            c.BL(prelude_info.wrapped_write_memory_64);
            break;
        case LinkTarget::WrappedWriteMemory128:
            c.BL(prelude_info.wrapped_write_memory_128);
            break;
        case LinkTarget::ExclusiveWriteMemory8:
            c.BL(prelude_info.exclusive_write_memory_8);
            break;
        case LinkTarget::ExclusiveWriteMemory16:
            c.BL(prelude_info.exclusive_write_memory_16);
            break;
        case LinkTarget::ExclusiveWriteMemory32:
            c.BL(prelude_info.exclusive_write_memory_32);
            break;
        case LinkTarget::ExclusiveWriteMemory64:
            c.BL(prelude_info.exclusive_write_memory_64);
            break;
        case LinkTarget::ExclusiveWriteMemory128:
            c.BL(prelude_info.exclusive_write_memory_128);
            break;
        case LinkTarget::CallSVC:
            c.BL(prelude_info.call_svc);
            break;
        case LinkTarget::ExceptionRaised:
            c.BL(prelude_info.exception_raised);
            break;
        case LinkTarget::InstructionSynchronizationBarrierRaised:
            c.BL(prelude_info.isb_raised);
            break;
        case LinkTarget::InstructionCacheOperationRaised:
            c.BL(prelude_info.ic_raised);
            break;
        case LinkTarget::DataCacheOperationRaised:
            c.BL(prelude_info.dc_raised);
            break;
        case LinkTarget::GetCNTPCT:
            c.BL(prelude_info.get_cntpct);
            break;
        case LinkTarget::AddTicks:
            c.BL(prelude_info.add_ticks);
            break;
        case LinkTarget::GetTicksRemaining:
            c.BL(prelude_info.get_ticks_remaining);
            break;
        default:
            ASSERT_FALSE("Invalid relocation target");
        }
    }

    const u32 entry_point = OffsetOf(block_info.entry_point);
    emitted_blocks.push_back({location, entry_point, static_cast<u32>(accesses.size())});
    for (const auto& [offset, info] : block_info.fastmem_patch_info) {
        accesses.push_back({static_cast<u32>(entry_point + offset), OffsetOf(mcl::bit_cast<CodePtr>(info.fc.call_pc)), std::get<1>(info.marker), info.recompile});
    }

    const auto& relocations = block_info.block_relocations;
    for (auto relocation = relocations.begin(); relocation != relocations.end(); ++relocation) {
        u32& newest = *links_to.Insert(relocation->target.Value(), no_link).first;
        links.push_back({
            .target = relocation->target,
            .offset = static_cast<u32>(entry_point + relocation->code_offset),
            .type = static_cast<u32>(relocation->type),
            .unlinked = static_cast<u32>(entry_point + relocation->unlinked_offset),
            .condition = relocation->condition,
            .next = newest,
        });
        newest = static_cast<u32>(links.size() - 1);

        const CodePtr target_ptr = Get(relocation->target);
        if (!target_ptr && std::none_of(relocations.begin(), relocation, [&](const BlockRelocation& before) { return before.target == relocation->target; })) {
            HasNoCodeYet(relocation->target);
        }
        SetLink(links.back(), target_ptr);
    }
}

void AddressSpace::SetLink(const Link& link, CodePtr target_ptr) {
    using namespace oaknut;
    using namespace oaknut::util;

    const CodePtr place = CodeAt(link.offset), unlinked = CodeAt(link.unlinked);
    CodeGenerator c{mem.ptr(), mem.ptr()};
    c.set_xptr(reinterpret_cast<u32*>(place));

    // Other threads may be running this code: one word at a time, and each of them leads somewhere right
    switch (static_cast<BlockRelocationType>(link.type)) {
    case BlockRelocationType::Branch:
        if (target_ptr == place + 4) {
            c.NOP();
        } else {
            c.B((void*)(target_ptr ? target_ptr : unlinked));
        }
        break;
    case BlockRelocationType::FallThrough:
        if (target_ptr != place) {
            c.B((void*)(target_ptr ? target_ptr : unlinked));
        }
        break;
    case BlockRelocationType::BranchIf: {
        constexpr std::ptrdiff_t range = 1024 * 1024;
        std::ptrdiff_t distance = unlinked - place;
        if (target_ptr) {
            const std::ptrdiff_t direct = target_ptr - place;
            if (direct >= -range && direct < range) {
                distance = direct;
            }
        }
        c.dw(link.condition | ((static_cast<u32>(distance >> 2) & 0x7FFFF) << 5));
        break;
    }
    case BlockRelocationType::Call: {
        u32 in_front = 0;
        if (target_ptr) {
            std::memcpy(&in_front, target_ptr - sizeof(in_front), sizeof(in_front));
        }
        c.BL((void*)(in_front == push_return_instruction ? target_ptr - sizeof(in_front) : unlinked));
        break;
    }
    default:
        ASSERT_FALSE("Invalid BlockRelocationType");
    }
}

void AddressSpace::RelinkForDescriptor(IR::LocationDescriptor target_descriptor, CodePtr target_ptr) {
    const u32* const newest = links_to.Find(target_descriptor.Value());
    if (!newest) {
        return;
    }
    for (u32 i = *newest; i != no_link; i = links[i].next) {
        SetLink(links[i], target_ptr);
        mem.invalidate(reinterpret_cast<u32*>(CodeAt(links[i].offset)), sizeof(u32));
    }
}

FakeCall AddressSpace::FastmemCallback(u64 host_pc) {
    {
        const auto host_ptr = mcl::bit_cast<CodePtr>(host_pc);

        // The return stack is full. Start anew and do it again.
        if (u32 instruction; prelude_info.return_stack_full && (std::memcpy(&instruction, host_ptr, sizeof(instruction)), instruction == push_return_instruction)) {
            return FakeCall{.call_pc = mcl::bit_cast<u64>(prelude_info.return_stack_full), .scratch = host_pc};
        }

        const u32 offset = OffsetOf(host_ptr);
        const auto behind = std::partition_point(emitted_blocks.begin(), emitted_blocks.end(), [&](const Block& block) { return block.entry_point <= offset; });
        if (behind == emitted_blocks.begin()) {
            goto fail;
        }

        const Block& block = *std::prev(behind);
        const auto last = behind == emitted_blocks.end() ? accesses.end() : accesses.begin() + behind->first_access;
        const auto access = std::find_if(accesses.begin() + block.first_access, last, [&](const Access& a) { return a.offset == offset; });
        if (access == last) {
            goto fail;
        }

        const FakeCall fc{.call_pc = mcl::bit_cast<u64>(CodeAt(access->fallback))};
        if (access->recompile) {
            fastmem_manager.MarkDoNotFastmem({block.location, u32(access->name)});
            InvalidateBasicBlocks({block.location});
        }

        return fc;
    }

fail:
    // The fault is inside the code cache but not at a fastmem access: an inline page table access (no fastmem pointer), an
    // instruction fetch or an access the embedder traps on purpose (write-protected guest pages). It is not ours to resolve:
    // call_pc == 0 tells the signal handler to pass the signal on to the handler that was installed before it.
    return FakeCall{.call_pc = 0};
}

}  // namespace Dynarmic::Backend::Arm64
