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
    if (const auto iter = block_entries.find(descriptor); iter != block_entries.end()) {
        return iter->second;
    }
    return nullptr;
}

std::optional<IR::LocationDescriptor> AddressSpace::ReverseGetLocation(CodePtr host_pc) {
    if (auto iter = reverse_block_entries.upper_bound(host_pc); iter != reverse_block_entries.begin()) {
        // upper_bound locates the first value greater than host_pc, so we need to decrement
        --iter;
        return iter->second;
    }
    return std::nullopt;
}

CodePtr AddressSpace::ReverseGetEntryPoint(CodePtr host_pc) {
    if (auto iter = reverse_block_entries.upper_bound(host_pc); iter != reverse_block_entries.begin()) {
        // upper_bound locates the first value greater than host_pc, so we need to decrement
        --iter;
        return iter->first;
    }
    return nullptr;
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
        RemoveWrongCode();
        return GetOrEmit(descriptor);
    }
    return Emit(blocks);
}

void AddressSpace::InvalidateBasicBlocks(const tsl::robin_set<IR::LocationDescriptor>& descriptors) {
    UnprotectCodeMemory();

    for (const auto& descriptor : descriptors) {
        const auto iter = block_entries.find(descriptor);
        if (iter == block_entries.end()) {
            continue;
        }

        // Unlink before removal because InvalidateBasicBlocks can be called within a fastmem callback,
        // and the currently executing block may have references to itself which need to be unlinked.
        RelinkForDescriptor(descriptor, nullptr);
        RemoveFastDispatchEntry(descriptor);

        block_entries.erase(iter);
    }

    ProtectCodeMemory();
}

void AddressSpace::AllocateFastDispatchTable() {
    fast_dispatch_table.reset(static_cast<FastDispatchEntry*>(std::calloc(size_t{1} << fast_dispatch_bits, sizeof(FastDispatchEntry))));
    ASSERT(fast_dispatch_table);
}

void AddressSpace::RemoveFastDispatchEntry(IR::LocationDescriptor descriptor) {
    if (!fast_dispatch_table) {
        return;
    }
    FastDispatchEntry& entry = fast_dispatch_table[FastDispatchIndex(descriptor.Value())];
    if (entry.inverted_location == ~descriptor.Value()) {
        entry = {};
    }
}

void AddressSpace::AllocateReturnStack() {
    void* const memory = mmap(nullptr, 2 * RSBSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ASSERT(memory != MAP_FAILED && mprotect(memory, RSBSize, PROT_READ | PROT_WRITE) == 0);
    return_stack.reset(static_cast<RSBEntry*>(memory));
    ForgetReturns();
}

void AddressSpace::FreeReturnStack::operator()(RSBEntry* memory) const {
    munmap(memory, 2 * RSBSize);
}

void AddressSpace::ForgetReturns() {
    if (return_stack) {
        std::fill_n(return_stack.get(), RSBCount, RSBEntry{~u64(0), 0});
    }
}

void AddressSpace::ClearCache() {
    ForgetReturns();
    if (fast_dispatch_table) {
        std::fill_n(fast_dispatch_table.get(), size_t{1} << fast_dispatch_bits, FastDispatchEntry{});
    }
    block_entries.clear();
    reverse_block_entries.clear();
    block_infos.clear();
    block_references.clear();
    code.set_offset(prelude_info.end_of_prelude);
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
    if (GetRemainingSize() < 1024 * 1024) {
        ClearCache();
    }

    UnprotectCodeMemory();

    const CodePtr begin = code.xptr<CodePtr>();
    std::vector<EmittedBlockInfo> infos = EmitArm64(code, blocks, GetEmitConfig(), fastmem_manager);

    std::vector<EmittedBlockInfo*> emitted;
    for (size_t i = 0; i < blocks.size(); i++) {
        ASSERT(block_entries.insert({blocks[i].Location(), infos[i].entry_point}).second);
        // (new code lies behind all the code there is)
        reverse_block_entries.insert_or_assign(reverse_block_entries.end(), infos[i].entry_point, blocks[i].Location());
        auto& info = block_infos[infos[i].entry_point];
        ASSERT(!info);
        info = std::make_unique<EmittedBlockInfo>(std::move(infos[i]));
        emitted.push_back(info.get());
    }
    for (size_t i = 0; i < blocks.size(); i++) {
        Link(*emitted[i]);
        RelinkForDescriptor(blocks[i].Location(), emitted[i]->entry_point);
    }

    mem.invalidate(reinterpret_cast<u32*>(begin), code.xptr<CodePtr>() - begin);
    ProtectCodeMemory();

    for (size_t i = 0; i < blocks.size(); i++) {
        RegisterNewBasicBlock(blocks[i], *emitted[i]);
    }

    return emitted[0]->entry_point;
}

void AddressSpace::Link(EmittedBlockInfo& block_info) {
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

    const auto& links = block_info.block_relocations;
    for (auto link = links.begin(); link != links.end(); ++link) {
        // All links to one target at once
        if (std::any_of(links.begin(), link, [&](const BlockRelocation& before) { return before.target == link->target; })) {
            continue;
        }
        block_references[link->target].push_back(block_info.entry_point);
        LinkBlockLinks(block_info, link->target, Get(link->target));
    }
}

void AddressSpace::LinkBlockLinks(const EmittedBlockInfo& block_info, IR::LocationDescriptor target_descriptor, const CodePtr target_ptr) {
    using namespace oaknut;
    using namespace oaknut::util;

    const CodePtr entry_point = block_info.entry_point;
    for (const auto& [target, ptr_offset, type, unlinked_offset, condition] : block_info.block_relocations) {
        if (target != target_descriptor) {
            continue;
        }
        CodeGenerator c{mem.ptr(), mem.ptr()};
        c.set_xptr(reinterpret_cast<u32*>(entry_point + ptr_offset));

        switch (type) {
        case BlockRelocationType::Branch:
            if (target_ptr == entry_point + ptr_offset + 4) {
                c.NOP();
            } else {
                c.B((void*)(target_ptr ? target_ptr : entry_point + unlinked_offset));
            }
            break;
        case BlockRelocationType::FallThrough:
            if (target_ptr != entry_point + ptr_offset) {
                c.B((void*)(target_ptr ? target_ptr : entry_point + unlinked_offset));
            }
            break;
        case BlockRelocationType::BranchIf: {
            constexpr std::ptrdiff_t range = 1024 * 1024;
            std::ptrdiff_t distance = unlinked_offset - ptr_offset;
            if (target_ptr) {
                const std::ptrdiff_t direct = target_ptr - (entry_point + ptr_offset);
                if (direct >= -range && direct < range) {
                    distance = direct;
                }
            }
            c.dw(condition | ((static_cast<u32>(distance >> 2) & 0x7FFFF) << 5));
            break;
        }
        case BlockRelocationType::Call: {
            u32 in_front = 0;
            if (target_ptr) {
                std::memcpy(&in_front, target_ptr - sizeof(in_front), sizeof(in_front));
            }
            c.BL((void*)(in_front == push_return_instruction ? target_ptr - sizeof(in_front) : entry_point + unlinked_offset));
            break;
        }
        default:
            ASSERT_FALSE("Invalid BlockRelocationType");
        }
    }
}

void AddressSpace::RelinkForDescriptor(IR::LocationDescriptor target_descriptor, CodePtr target_ptr) {
    const auto references = block_references.find(target_descriptor);
    if (references == block_references.end()) {
        return;
    }
    for (const CodePtr code_ptr : references->second) {
        const auto block_iter = block_infos.find(code_ptr);
        if (block_iter == block_infos.end()) {
            continue;
        }
        const EmittedBlockInfo& block_info = *block_iter->second;
        LinkBlockLinks(block_info, target_descriptor, target_ptr);
        for (const auto& relocation : block_info.block_relocations) {
            if (relocation.target == target_descriptor) {
                mem.invalidate(reinterpret_cast<u32*>(block_info.entry_point + relocation.code_offset), sizeof(u32));
            }
        }
    }
}

FakeCall AddressSpace::FastmemCallback(u64 host_pc) {
    {
        const auto host_ptr = mcl::bit_cast<CodePtr>(host_pc);

        // The return stack is full. Start anew and do it again.
        if (u32 instruction; return_stack && (std::memcpy(&instruction, host_ptr, sizeof(instruction)), instruction == push_return_instruction)) {
            return_stack_full_at = host_pc;
            return FakeCall{.call_pc = mcl::bit_cast<u64>(prelude_info.return_stack_full)};
        }

        const auto entry_point = ReverseGetEntryPoint(host_ptr);
        if (!entry_point) {
            goto fail;
        }

        const auto block_info = block_infos.find(entry_point);
        if (block_info == block_infos.end()) {
            goto fail;
        }

        const auto patch_entry = std::find_if(block_info->second->fastmem_patch_info.begin(), block_info->second->fastmem_patch_info.end(), [&](const auto& entry) { return entry.first == host_ptr - entry_point; });
        if (patch_entry == block_info->second->fastmem_patch_info.end()) {
            goto fail;
        }

        const auto fc = patch_entry->second.fc;

        if (patch_entry->second.recompile) {
            const auto marker = patch_entry->second.marker;
            fastmem_manager.MarkDoNotFastmem(marker);
            InvalidateBasicBlocks({std::get<0>(marker)});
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
