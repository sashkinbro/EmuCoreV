/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include <array>
#include <cstddef>
#include <memory>
#include <vector>

#include <mcl/stdint.hpp>
#include <tsl/robin_map.h>

#include "dynarmic/backend/arm64/fastmem.h"
#include "dynarmic/interface/A32/coprocessor.h"
#include "dynarmic/interface/optimization_flags.h"
#include "dynarmic/ir/location_descriptor.h"

namespace oaknut {
struct CodeGenerator;
struct Label;
}  // namespace oaknut

namespace Dynarmic::FP {
class FPCR;
}  // namespace Dynarmic::FP

namespace Dynarmic::IR {
class Block;
class Inst;
enum class Cond;
enum class Opcode;
}  // namespace Dynarmic::IR

#if ECV_ORACLE
// lab: parts of the JIT left out to find a wrong one (bits 0-20 belong to the emulator)
namespace Dynarmic {
extern std::uint32_t lab_off;
enum : std::uint32_t { lab_combine_vectors = 1u << 21, lab_result_hints = 1u << 22, lab_vector_hints = 1u << 23, lab_block_groups = 1u << 24, lab_guest_pointers = 1u << 25, lab_stored_values = 1u << 26, lab_only_lower = 1u << 27, lab_store_order = 1u << 28 };
}  // namespace Dynarmic
#define ECV_LAB_OFF(part) ((::Dynarmic::lab_off & ::Dynarmic::part) != 0)
#else
#define ECV_LAB_OFF(part) false
#endif

namespace Dynarmic::Backend::Arm64 {

struct EmitContext;

using CodePtr = std::byte*;

enum class LinkTarget {
    ReturnToDispatcher,
    CallDispatcher,  // the same with BL: the call behind it returns to the next instruction
    DispatchTo,      // W0: guest address with the T bit, W1: upper half of its location without the T flag. The state need not know them.
    CallDispatchTo,
    DispatchInMode0,  // W0: guest address with the T bit, of code in one of CodeTable::modes
    DispatchInMode1,
    CallDispatchInMode0,
    CallDispatchInMode1,
    ReturnFromRunCode,
    ReadMemory8,
    ReadMemory16,
    ReadMemory32,
    ReadMemory64,
    ReadMemory128,
    WrappedReadMemory8,
    WrappedReadMemory16,
    WrappedReadMemory32,
    WrappedReadMemory64,
    WrappedReadMemory128,
    ExclusiveReadMemory8,
    ExclusiveReadMemory16,
    ExclusiveReadMemory32,
    ExclusiveReadMemory64,
    ExclusiveReadMemory128,
    WriteMemory8,
    WriteMemory16,
    WriteMemory32,
    WriteMemory64,
    WriteMemory128,
    WrappedWriteMemory8,
    WrappedWriteMemory16,
    WrappedWriteMemory32,
    WrappedWriteMemory64,
    WrappedWriteMemory128,
    ExclusiveWriteMemory8,
    ExclusiveWriteMemory16,
    ExclusiveWriteMemory32,
    ExclusiveWriteMemory64,
    ExclusiveWriteMemory128,
    CallSVC,
    ExceptionRaised,
    InstructionSynchronizationBarrierRaised,
    InstructionCacheOperationRaised,
    DataCacheOperationRaised,
    GetCNTPCT,
    AddTicks,
    GetTicksRemaining,
};

struct Relocation {
    std::ptrdiff_t code_offset;
    LinkTarget target;
};

enum class BlockRelocationType {
    Branch,
    FallThrough,  // the target follows right behind. Once it is gone, its first instruction leads away: nothing else gets there any more.
    BranchIf,  // B.cond, CBZ or CBNZ; goes to the unlinked way if the target is too far for one of these
    // BL to the EmitPushReturn in front of the block; behind the block if there is none
    Call,
};

struct BlockRelocation {
    IR::LocationDescriptor target;
    std::ptrdiff_t code_offset;
    BlockRelocationType type;
    std::ptrdiff_t unlinked_offset;  // where to go as long as the target does not exist
    u32 condition = 0;               // BranchIf: the instruction without its target
};

struct EmittedBlockInfo {
    CodePtr entry_point;
    size_t size;
    std::vector<Relocation> relocations;
    std::vector<BlockRelocation> block_relocations;
    std::vector<std::pair<std::ptrdiff_t, FastmemPatchInfo>> fastmem_patch_info;  // by the offset of the access
};

struct EmitConfig {
    OptimizationFlag optimizations;
    bool HasOptimization(OptimizationFlag f) const { return (f & optimizations) != no_optimizations; }
    // Both live in the same host register
    bool UseReturnStack() const { return HasOptimization(OptimizationFlag::ReturnStackBuffer) && !enable_cycle_counting; }

    bool hook_isb;

    // System registers
    u64 cntfreq_el0;
    u32 ctr_el0;
    u32 dczid_el0;
    const u64* tpidrro_el0;
    u64* tpidr_el0;

    // Memory
    bool check_halt_on_memory_access;

    // Page table
    u64 page_table_pointer;
    size_t page_table_address_space_bits;
    int page_table_pointer_mask_bits;
    bool silently_mirror_page_table;
    bool absolute_offset_page_table;
    u8 detect_misaligned_access_via_page_table;
    bool only_detect_misalignment_via_page_table_on_page_boundary;

    // Fastmem
    std::optional<u64> fastmem_pointer;
    bool recompile_on_fastmem_failure;
    size_t fastmem_address_space_bits;
    bool silently_mirror_fastmem;
    bool fastmem_has_guards;

    // The NZCV of the host are the guest's flags whenever one block goes to the next
    bool FlagsStayInHost() const { return !enable_cycle_counting && !check_halt_on_memory_access; }

    // An access is the memory instruction alone and never ends the block
    bool PlainFastmem() const {
        return fastmem_pointer && !check_halt_on_memory_access && (fastmem_address_space_bits == 64 || (fastmem_address_space_bits == 32 && silently_mirror_fastmem));
    }

    // guest_pointers.h
    bool UseGuestPointers() const { return PlainFastmem() && fastmem_has_guards && fastmem_address_space_bits == 32; }
    // guest_registers.h
    bool StackPointerIsPointer() const { return UseGuestPointers() && static_cast<u32>(*fastmem_pointer) == 0; }

    // Timing
    bool wall_clock_cntpct;
    bool enable_cycle_counting;

    // Endianness
    bool always_little_endian;

    // Frontend specific callbacks
    FP::FPCR (*descriptor_to_fpcr)(const IR::LocationDescriptor& descriptor);
    void (*emit_block_condition)(oaknut::CodeGenerator& code, EmitContext& ctx);
    void (*emit_terminal)(oaknut::CodeGenerator& code, EmitContext& ctx);
    void (*emit_check_memory_abort)(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst, oaknut::Label& end);

    // State offsets
    size_t state_nzcv_offset;
    size_t state_fpsr_offset;
    size_t state_exclusive_offset;  // VersionedMonitor::Reservation
    size_t state_exclusive_counters_offset;

    size_t state_coprocessor_data_offset;

    // A32 specific: those of the thread the code is made for. Its words are found through the state by the others (UserConfig::coprocessor_data).
    const std::array<std::shared_ptr<A32::Coprocessor>, 16>* coprocessors = nullptr;
    const void* coprocessor_data = nullptr;

    // Debugging
    bool very_verbose_debugging_output;
};

// Blocks that follow each other. Their usual ways come first, one behind the other, and everything unusual behind all of them: where the
// last branch of a block goes to the next one, it needs no branch.
std::vector<EmittedBlockInfo> EmitArm64(oaknut::CodeGenerator& code, std::vector<IR::Block>& blocks, const EmitConfig& emit_conf, FastmemManager& fastmem_manager);

template<IR::Opcode op>
void EmitIR(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst);
void EmitRelocation(oaknut::CodeGenerator& code, EmitContext& ctx, LinkTarget link_target);
void EmitBlockLinkRelocation(oaknut::CodeGenerator& code, EmitContext& ctx, const IR::LocationDescriptor& descriptor, BlockRelocationType type, std::ptrdiff_t branch_offset, u32 condition = 0);
void EmitA32BlockCondition(oaknut::CodeGenerator& code, EmitContext& ctx);
std::optional<IR::LocationDescriptor> A32BlockBehind(const IR::Block& block);
void EmitA32Terminal(oaknut::CodeGenerator& code, EmitContext& ctx);
void EmitA32CheckMemoryAbort(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst, oaknut::Label& end);

}  // namespace Dynarmic::Backend::Arm64
