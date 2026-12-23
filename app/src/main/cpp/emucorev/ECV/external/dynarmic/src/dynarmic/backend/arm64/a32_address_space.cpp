/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include "dynarmic/backend/arm64/a32_address_space.h"

#include <algorithm>
#include <iterator>

#include "dynarmic/backend/arm64/a32_jitstate.h"
#include "dynarmic/backend/arm64/abi.h"
#include "dynarmic/backend/arm64/devirtualize.h"
#include "dynarmic/backend/arm64/guest_flag_use.h"
#include "dynarmic/backend/arm64/combine_vector.h"
#include "dynarmic/backend/arm64/guest_pointers.h"
#include "dynarmic/backend/arm64/guest_registers.h"
#include "dynarmic/backend/arm64/emit_arm64.h"
#include "dynarmic/backend/arm64/stack_layout.h"
#include "dynarmic/common/cast_util.h"
#include "dynarmic/common/fp/fpcr.h"
#include "dynarmic/frontend/A32/a32_location_descriptor.h"
#include "dynarmic/frontend/A32/translate/a32_translate.h"
#include "dynarmic/interface/A32/config.h"
#include "dynarmic/interface/exclusive_monitor.h"
#include "dynarmic/frontend/A32/a32_types.h"
#include "dynarmic/ir/microinstruction.h"
#include "dynarmic/ir/opcodes.h"
#include "dynarmic/ir/opt/passes.h"

#if ECV_ORACLE
// lab builds only, see tools/oracles/core-hooks/jit_map.cpp
#    include <vector>
extern "C" bool ecv_jit_map_enabled();
extern "C" void ecv_jit_map_block(uint32_t pc, uint32_t guest_size, const uint32_t* guest_words, uint64_t location, const void* host, uint32_t host_size);
#endif

namespace Dynarmic::Backend::Arm64 {

// X0: object, X1..: arguments, set by the caller. The guest registers are in the state while the function runs.
template<bool changes_state>
static void EmitCallAsState(oaknut::CodeGenerator& code, oaknut::Label& l_this, oaknut::Label& l_addr, bool sp_is_pointer = false) {
    using namespace oaknut::util;

    code.STR(X30, SP, PRE_INDEXED, -16);
    EmitStoreGuestRegisters(code);
    code.LDR(X0, l_this);
    code.LDR(Xscratch0, l_addr);
    code.BLR(Xscratch0);
    if constexpr (changes_state) {
        EmitLoadGuestRegisters(code, sp_is_pointer);
    } else {
        EmitReloadGuestRegisters(code);
    }
    code.LDR(X30, SP, POST_INDEXED, 16);
    code.RET();
}

template<auto mfp, bool changes_state = false, typename T>
static void* EmitCallTrampoline(oaknut::CodeGenerator& code, T* this_, bool sp_is_pointer = false) {
    using namespace oaknut::util;

    const auto info = Devirtualize<mfp>(this_);

    oaknut::Label l_addr, l_this;

    void* target = code.xptr<void*>();
    EmitCallAsState<changes_state>(code, l_this, l_addr, sp_is_pointer);

    code.align(8);
    code.l(l_this);
    code.dx(info.this_ptr);
    code.l(l_addr);
    code.dx(info.fn_ptr);

    return target;
}

template<auto mfp, typename T>
static void* EmitWrappedReadCallTrampoline(oaknut::CodeGenerator& code, T* this_) {
    using namespace oaknut::util;

    const auto info = Devirtualize<mfp>(this_);

    oaknut::Label l_addr, l_this;

    constexpr u64 save_regs = ABI_CALLER_SAVE & ~ToRegList(Xscratch0);

    void* target = code.xptr<void*>();
    ABI_PushRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    EmitStoreGuestRegisters(code);
    code.LDR(X0, l_this);
    code.MOV(X1, Xscratch0);
    ABI_SaveFpsr(code);
    code.LDR(Xscratch0, l_addr);
    code.BLR(Xscratch0);
    ABI_RestoreFpsr(code);
    // AAPCS64 leaves the bits above an 8- or 16-bit result undefined
    using Value = decltype((this_->*mfp)(A32::VAddr{}));
    if constexpr (sizeof(Value) == 1) {
        code.UXTB(W0, W0);
    } else if constexpr (sizeof(Value) == 2) {
        code.UXTH(W0, W0);
    }
    code.MOV(Xscratch0, X0);
    ABI_PopRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    code.RET();

    code.align(8);
    code.l(l_this);
    code.dx(info.this_ptr);
    code.l(l_addr);
    code.dx(info.fn_ptr);

    return target;
}

// Xscratch0: address, then the value. Keeps all other registers like the wrapped reads.
template<auto callback, typename T>
static void* EmitExclusiveReadCallTrampoline(oaknut::CodeGenerator& code, const A32::UserConfig& conf) {
    using namespace oaknut::util;

    oaknut::Label l_addr, l_conf;

    auto fn = [](const A32::UserConfig& conf, A32::VAddr vaddr, A32JitState& state) -> u64 {
        return conf.global_monitor->ReadAndMark<T>(state.exclusive, vaddr, [&]() -> T {
            return (conf.callbacks->*callback)(vaddr);
        });
    };

    const u64 save_regs = ABI_CALLER_SAVE & ~ToRegList(Xscratch0);

    void* target = code.xptr<void*>();
    ABI_PushRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    EmitStoreGuestRegisters(code);
    code.LDR(X0, l_conf);
    code.MOV(X1, Xscratch0);
    code.MOV(X2, Xstate);
    ABI_SaveFpsr(code);
    code.LDR(Xscratch0, l_addr);
    code.BLR(Xscratch0);
    ABI_RestoreFpsr(code);
    code.MOV(Xscratch0, X0);
    ABI_PopRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    code.RET();

    code.align(8);
    code.l(l_conf);
    code.dx(mcl::bit_cast<u64>(&conf));
    code.l(l_addr);
    code.dx(mcl::bit_cast<u64>(Common::FptrCast(fn)));

    return target;
}

template<auto mfp, typename T>
static void* EmitWrappedWriteCallTrampoline(oaknut::CodeGenerator& code, T* this_) {
    using namespace oaknut::util;

    const auto info = Devirtualize<mfp>(this_);

    oaknut::Label l_addr, l_this;

    constexpr u64 save_regs = ABI_CALLER_SAVE;

    void* target = code.xptr<void*>();
    ABI_PushRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    EmitStoreGuestRegisters(code);
    code.LDR(X0, l_this);
    code.MOV(X1, Xscratch0);
    code.MOV(X2, Xscratch1);
    ABI_SaveFpsr(code);
    code.LDR(Xscratch0, l_addr);
    code.BLR(Xscratch0);
    ABI_RestoreFpsr(code);
    ABI_PopRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    code.RET();

    code.align(8);
    code.l(l_this);
    code.dx(info.this_ptr);
    code.l(l_addr);
    code.dx(info.fn_ptr);

    return target;
}

// Xscratch0: address, then the result (0: stored). Xscratch1: value. Keeps all other registers like the wrapped writes.
template<auto callback, typename T>
static void* EmitExclusiveWriteCallTrampoline(oaknut::CodeGenerator& code, const A32::UserConfig& conf) {
    using namespace oaknut::util;

    oaknut::Label l_addr, l_conf;

    auto fn = [](const A32::UserConfig& conf, A32::VAddr vaddr, u64 value, A32JitState& state) -> u64 {
        const bool stored = conf.global_monitor->DoExclusiveOperation<T>(state.exclusive, vaddr, [&](T expected) -> bool {
            return (conf.callbacks->*callback)(vaddr, static_cast<T>(value), expected);
        });
        return stored ? 0 : 1;
    };

    const u64 save_regs = ABI_CALLER_SAVE & ~ToRegList(Xscratch0);

    void* target = code.xptr<void*>();
    ABI_PushRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    EmitStoreGuestRegisters(code);
    code.LDR(X0, l_conf);
    code.MOV(X1, Xscratch0);
    code.MOV(X2, Xscratch1);
    code.MOV(X3, Xstate);
    ABI_SaveFpsr(code);
    code.LDR(Xscratch0, l_addr);
    code.BLR(Xscratch0);
    ABI_RestoreFpsr(code);
    code.MOV(Xscratch0, X0);
    ABI_PopRegisters(code, save_regs, ABI_FPSR_SLOT_SIZE);
    code.RET();

    code.align(8);
    code.l(l_conf);
    code.dx(mcl::bit_cast<u64>(&conf));
    code.l(l_addr);
    code.dx(mcl::bit_cast<u64>(Common::FptrCast(fn)));

    return target;
}

A32AddressSpace::A32AddressSpace(const A32::UserConfig& conf)
        : AddressSpace(conf.code_cache_size)
        , conf(conf)
        , flag_use([this](IR::LocationDescriptor location) -> const IR::Block* {
            constexpr size_t max_prepared = 8;
            if (!this->conf.callbacks->IsCodeReadable(A32::LocationDescriptor{location}.PC())) {
                return nullptr;
            }
            IR::Block block = Prepare(location);
            std::vector<u32> block_code = CodeOf(block);
            if (prepared.size() < max_prepared) {
                prepared.push_back({std::move(block), std::move(block_code)});
                return &prepared.back().block;
            }
            PreparedBlock& oldest = prepared[next_prepared++ % max_prepared];
            oldest = {std::move(block), std::move(block_code)};
            return &oldest.block;
        }) {
    flag_use.SetEndWithFunctions(conf.flags_end_with_functions);
    if (conf.HasOptimization(OptimizationFlag::FastDispatch)) {
        AllocateFastDispatchTable();
    }
    if (GetEmitConfig().UseReturnStack()) {
        AllocateReturnStack();
    }
    EmitPrelude();
}

// "POP {..., PC}" writes SP behind PC. With the branch as the last instruction of the block the code of a return needs no detour over the state.
static void MoveReturnToEnd(IR::Block& block) {
    const auto branch = std::find_if(block.begin(), block.end(), [](const IR::Inst& inst) { return inst.GetOpcode() == IR::Opcode::A32BXWritePC; });
    if (branch == block.end() || !std::all_of(std::next(branch), block.end(), [](const IR::Inst& inst) {
            switch (inst.GetOpcode()) {
            case IR::Opcode::Add32:
            case IR::Opcode::Sub32:
                return true;
            case IR::Opcode::A32SetRegister:
                return inst.GetArg(0).GetA32RegRef() != A32::Reg::PC;
            default:
                return false;
            }
        })) {
        return;
    }
    IR::Inst* const inst = &*branch;
    block.Instructions().remove(inst);
    block.Instructions().push_back(inst);
}

IR::Block A32AddressSpace::Translate(IR::LocationDescriptor descriptor) const {
    return A32::Translate(A32::LocationDescriptor{descriptor}, conf.callbacks, {conf.arch_version, conf.define_unpredictable_behaviour, conf.hook_hint_instructions, conf.hook_wfi_instruction, !conf.check_halt_on_memory_access});
}

std::optional<IR::LocationDescriptor> A32AddressSpace::BlockBehind(const IR::Block& block) const {
    if (!conf.HasOptimization(OptimizationFlag::BlockLinking) || conf.enable_cycle_counting) {
        return std::nullopt;
    }
    const auto next = A32BlockBehind(block);
    if (!next || !conf.callbacks->IsCodeReadable(A32::LocationDescriptor{*next}.PC())) {
        return std::nullopt;
    }
    return next;
}

std::vector<u32> A32AddressSpace::CodeOf(const IR::Block& block) const {
    const u32 begin = A32::LocationDescriptor{block.Location()}.PC(), end = A32::LocationDescriptor{block.EndLocation()}.PC();
    std::vector<u32> result;
    result.reserve((end - begin) / 4 + 2);
    for (u32 pc = begin & ~u32(3); pc < end; pc += 4) {
        result.push_back(conf.callbacks->MemoryReadCode(pc).value_or(0));
    }
    return result;
}

IR::Block A32AddressSpace::Prepare(IR::LocationDescriptor descriptor) {
    IR::Block ir_block = Translate(descriptor);
    Optimization::PolyfillPass(ir_block, {});
    if (GetEmitConfig().UseGuestPointers()) {
        SplitDoublewords(ir_block);
    }
    Optimization::NamingPass(ir_block);
    if (conf.HasOptimization(OptimizationFlag::GetSetElimination)) {
        Optimization::A32GetSetElimination(ir_block, {.convert_nzc_to_nz = true});
        Optimization::DeadCodeElimination(ir_block);
    }
    return ir_block;
}

IR::Block A32AddressSpace::GenerateIR(IR::LocationDescriptor descriptor) {
    IR::Block ir_block = [&] {
        const auto iter = std::find_if(prepared.begin(), prepared.end(), [&](const PreparedBlock& p) { return p.block.Location() == descriptor; });
        if (iter != prepared.end()) {
            PreparedBlock found = std::move(*iter);
            *iter = std::move(prepared.back());
            prepared.pop_back();
            if (found.block.OtherCode().empty() && found.code == CodeOf(found.block)) {
                return std::move(found.block);
            }
        }
        return Prepare(descriptor);
    }();
    for (const auto& [begin, end] : ir_block.OtherCode()) {
        block_ranges.AddRange(boost::icl::discrete_interval<u32>::closed(begin, end - 1), descriptor);
    }

    if (conf.HasOptimization(OptimizationFlag::GetSetElimination)) {
        if (conf.HasOptimization(OptimizationFlag::BlockLinking)) {
            if (conf.callbacks->IsCodeReadable(A32::LocationDescriptor{descriptor}.PC())) {
                flag_use.Remember(ir_block);
            }
            GuestFlagUse::LookedAt looked_at;
            bool end_at_calls = flag_use.EndWithFunctions();
            if (end_at_calls) {
                switch (flag_use.ReadsFlagsBehindCall(ir_block, looked_at)) {
                case GuestFlagUse::ReadsBehind::Nothing:
                    break;
                case GuestFlagUse::ReadsBehind::SupervisorCall:
                    end_at_calls = false;
                    break;
                case GuestFlagUse::ReadsBehind::Callee:
                    if (const auto code = flag_use.KeepFlagsOf(ir_block); !code.empty()) {
                        wrong_code += code;
                        start_over = true;
                    }
                    break;
                case GuestFlagUse::ReadsBehind::SomeCallee:
                    flag_use.SetEndWithFunctions(false);
                    end_at_calls = false;
                    wrong_code.clear();
                    start_over = true;
                    break;
                }
            }
            ir_block.SetFlagsEndAtCalls(end_at_calls);
            RemoveUnusedFlagWrites(ir_block, flag_use.LiveBehind(ir_block, looked_at));
            // The block is only good for as long as that code stays the same
            for (const auto& [begin, end] : looked_at) {
                if (begin < end) {
                    block_ranges.AddRange(boost::icl::discrete_interval<u32>::closed(begin, end - 1), descriptor);
                }
            }
        }
        Optimization::DeadCodeElimination(ir_block);
    }
    if (conf.HasOptimization(OptimizationFlag::ConstProp)) {
        // The block is only good for as long as what it has read stays the same
        Optimization::A32ConstantMemoryReads(ir_block, conf.callbacks, [&](u32 vaddr, u32 size) {
            block_ranges.AddRange(boost::icl::discrete_interval<u32>::closed(vaddr, vaddr + size - 1), descriptor);
        });
        Optimization::ConstantPropagation(ir_block);
        Optimization::DeadCodeElimination(ir_block);
    }
    if (conf.HasOptimization(OptimizationFlag::GetSetElimination)) {
        Optimization::IdentityRemovalPass(ir_block);
        if (!ECV_LAB_OFF(lab_combine_vectors)) {
            CombineVectorOperations(ir_block);
        }
        Optimization::DeadCodeElimination(ir_block);
    }
    Optimization::IdentityRemovalPass(ir_block);
    MoveReturnToEnd(ir_block);
#if DYNARMIC_CHECKS
    Optimization::VerificationPass(ir_block);
#endif

    return ir_block;
}

void A32AddressSpace::RemoveWrongCode() {
    if (!flag_use.EndWithFunctions()) {
        ClearCache();
    } else {
        InvalidateCacheRanges(wrong_code);
    }
    wrong_code.clear();
}

void A32AddressSpace::ClearCache() {
    flag_use.Clear();
    prepared.clear();
    AddressSpace::ClearCache();
}

void A32AddressSpace::InvalidateCacheRanges(const boost::icl::interval_set<u32>& ranges) {
    flag_use.Clear();
    prepared.clear();
    InvalidateBasicBlocks(block_ranges.InvalidateRanges(ranges));
}

void A32AddressSpace::EmitPrelude() {
    using namespace oaknut::util;

    UnprotectCodeMemory();

    const bool sp_is_pointer = GetEmitConfig().StackPointerIsPointer();

    prelude_info.read_memory_8 = EmitCallTrampoline<&A32::UserCallbacks::MemoryRead8>(code, conf.callbacks);
    prelude_info.read_memory_16 = EmitCallTrampoline<&A32::UserCallbacks::MemoryRead16>(code, conf.callbacks);
    prelude_info.read_memory_32 = EmitCallTrampoline<&A32::UserCallbacks::MemoryRead32>(code, conf.callbacks);
    prelude_info.read_memory_64 = EmitCallTrampoline<&A32::UserCallbacks::MemoryRead64>(code, conf.callbacks);
    prelude_info.wrapped_read_memory_8 = EmitWrappedReadCallTrampoline<&A32::UserCallbacks::MemoryRead8>(code, conf.callbacks);
    prelude_info.wrapped_read_memory_16 = EmitWrappedReadCallTrampoline<&A32::UserCallbacks::MemoryRead16>(code, conf.callbacks);
    prelude_info.wrapped_read_memory_32 = EmitWrappedReadCallTrampoline<&A32::UserCallbacks::MemoryRead32>(code, conf.callbacks);
    prelude_info.wrapped_read_memory_64 = EmitWrappedReadCallTrampoline<&A32::UserCallbacks::MemoryRead64>(code, conf.callbacks);
    prelude_info.exclusive_read_memory_8 = EmitExclusiveReadCallTrampoline<&A32::UserCallbacks::MemoryRead8, u8>(code, conf);
    prelude_info.exclusive_read_memory_16 = EmitExclusiveReadCallTrampoline<&A32::UserCallbacks::MemoryRead16, u16>(code, conf);
    prelude_info.exclusive_read_memory_32 = EmitExclusiveReadCallTrampoline<&A32::UserCallbacks::MemoryRead32, u32>(code, conf);
    prelude_info.exclusive_read_memory_64 = EmitExclusiveReadCallTrampoline<&A32::UserCallbacks::MemoryRead64, u64>(code, conf);
    prelude_info.write_memory_8 = EmitCallTrampoline<&A32::UserCallbacks::MemoryWrite8>(code, conf.callbacks);
    prelude_info.write_memory_16 = EmitCallTrampoline<&A32::UserCallbacks::MemoryWrite16>(code, conf.callbacks);
    prelude_info.write_memory_32 = EmitCallTrampoline<&A32::UserCallbacks::MemoryWrite32>(code, conf.callbacks);
    prelude_info.write_memory_64 = EmitCallTrampoline<&A32::UserCallbacks::MemoryWrite64>(code, conf.callbacks);
    prelude_info.wrapped_write_memory_8 = EmitWrappedWriteCallTrampoline<&A32::UserCallbacks::MemoryWrite8>(code, conf.callbacks);
    prelude_info.wrapped_write_memory_16 = EmitWrappedWriteCallTrampoline<&A32::UserCallbacks::MemoryWrite16>(code, conf.callbacks);
    prelude_info.wrapped_write_memory_32 = EmitWrappedWriteCallTrampoline<&A32::UserCallbacks::MemoryWrite32>(code, conf.callbacks);
    prelude_info.wrapped_write_memory_64 = EmitWrappedWriteCallTrampoline<&A32::UserCallbacks::MemoryWrite64>(code, conf.callbacks);
    prelude_info.exclusive_write_memory_8 = EmitExclusiveWriteCallTrampoline<&A32::UserCallbacks::MemoryWriteExclusive8, u8>(code, conf);
    prelude_info.exclusive_write_memory_16 = EmitExclusiveWriteCallTrampoline<&A32::UserCallbacks::MemoryWriteExclusive16, u16>(code, conf);
    prelude_info.exclusive_write_memory_32 = EmitExclusiveWriteCallTrampoline<&A32::UserCallbacks::MemoryWriteExclusive32, u32>(code, conf);
    prelude_info.exclusive_write_memory_64 = EmitExclusiveWriteCallTrampoline<&A32::UserCallbacks::MemoryWriteExclusive64, u64>(code, conf);
    prelude_info.call_svc = EmitCallTrampoline<&A32::UserCallbacks::CallSVC, true>(code, conf.callbacks, sp_is_pointer);
    prelude_info.exception_raised = EmitCallTrampoline<&A32::UserCallbacks::ExceptionRaised, true>(code, conf.callbacks, sp_is_pointer);
    prelude_info.isb_raised = EmitCallTrampoline<&A32::UserCallbacks::InstructionSynchronizationBarrierRaised, true>(code, conf.callbacks, sp_is_pointer);
    prelude_info.add_ticks = EmitCallTrampoline<&A32::UserCallbacks::AddTicks>(code, conf.callbacks);
    prelude_info.get_ticks_remaining = EmitCallTrampoline<&A32::UserCallbacks::GetTicksRemaining>(code, conf.callbacks);

    oaknut::Label return_from_run_code, l_return_stack;
    const bool flags_stay_in_host = GetEmitConfig().FlagsStayInHost();

    prelude_info.run_code = code.xptr<PreludeInfo::RunCodeFuncType>();
    {
        ABI_PushRegisters(code, ABI_CALLEE_SAVE | (1 << 30), sizeof(StackLayout));

        code.MOV(Xstate, X1);
        code.MOV(Xhalt, X2);
        code.STR(X0, SP, offsetof(StackLayout, entry_point));
        if (conf.page_table) {
            code.MOV(Xpagetable, mcl::bit_cast<u64>(conf.page_table));
        }
        if (conf.fastmem_pointer) {
            code.MOV(Xfastmem, *conf.fastmem_pointer);
        }
        EmitLoadGuestRegisters(code, sp_is_pointer);

        if (return_stack) {
            code.LDR(Xrsb, l_return_stack);
            code.STR(Xrsb, SP, offsetof(StackLayout, rsb_base));
        }

        if (conf.enable_cycle_counting) {
            code.BL(prelude_info.get_ticks_remaining);
            code.MOV(Xticks, X0);
            code.STR(Xticks, SP, offsetof(StackLayout, cycles_to_run));
        }

        code.LDR(Wscratch0, Xstate, offsetof(A32JitState, upper_location_descriptor));
        code.AND(Wscratch0, Wscratch0, 0xffff0000);
        code.MRS(Xscratch1, oaknut::SystemReg::FPCR);
        code.STR(Wscratch1, SP, offsetof(StackLayout, save_host_fpcr));
        code.LDR(Wscratch1, Xstate, offsetof(A32JitState, fpsr));
        code.MSR(oaknut::SystemReg::FPSR, Xscratch1);
        if (flags_stay_in_host) {
            code.LDR(Wscratch1, Xstate, offsetof(A32JitState, cpsr_nzcv));
            code.MSR(oaknut::SystemReg::NZCV, Xscratch1);
        }
        code.MSR(oaknut::SystemReg::FPCR, Xscratch0);

        code.LDAR(Wscratch0, Xhalt);
        code.CBNZ(Wscratch0, return_from_run_code);

        code.LDR(Xscratch0, SP, offsetof(StackLayout, entry_point));
        code.BR(Xscratch0);
    }

    prelude_info.step_code = code.xptr<PreludeInfo::RunCodeFuncType>();
    {
        ABI_PushRegisters(code, ABI_CALLEE_SAVE | (1 << 30), sizeof(StackLayout));

        code.MOV(Xstate, X1);
        code.MOV(Xhalt, X2);
        code.STR(X0, SP, offsetof(StackLayout, entry_point));
        if (conf.page_table) {
            code.MOV(Xpagetable, mcl::bit_cast<u64>(conf.page_table));
        }
        if (conf.fastmem_pointer) {
            code.MOV(Xfastmem, *conf.fastmem_pointer);
        }
        EmitLoadGuestRegisters(code, sp_is_pointer);

        if (return_stack) {
            code.LDR(Xrsb, l_return_stack);
            code.STR(Xrsb, SP, offsetof(StackLayout, rsb_base));
        }

        if (conf.enable_cycle_counting) {
            code.MOV(Xticks, 1);
            code.STR(Xticks, SP, offsetof(StackLayout, cycles_to_run));
        }

        code.LDR(Wscratch0, Xstate, offsetof(A32JitState, upper_location_descriptor));
        code.AND(Wscratch0, Wscratch0, 0xffff0000);
        code.MRS(Xscratch1, oaknut::SystemReg::FPCR);
        code.STR(Wscratch1, SP, offsetof(StackLayout, save_host_fpcr));
        code.LDR(Wscratch1, Xstate, offsetof(A32JitState, fpsr));
        code.MSR(oaknut::SystemReg::FPSR, Xscratch1);
        if (flags_stay_in_host) {
            code.LDR(Wscratch1, Xstate, offsetof(A32JitState, cpsr_nzcv));
            code.MSR(oaknut::SystemReg::NZCV, Xscratch1);
        }
        code.MSR(oaknut::SystemReg::FPCR, Xscratch0);

        oaknut::Label step_hr_loop;
        code.l(step_hr_loop);
        code.LDAXR(Wscratch0, Xhalt);
        code.CBNZ(Wscratch0, return_from_run_code);
        code.ORR(Wscratch0, Wscratch0, static_cast<u32>(HaltReason::Step));
        code.STLXR(Wscratch1, Wscratch0, Xhalt);
        code.CBNZ(Wscratch1, step_hr_loop);

        code.LDR(Xscratch0, SP, offsetof(StackLayout, entry_point));
        code.BR(Xscratch0);
    }

    static_assert(offsetof(A32JitState, regs) + 16 * sizeof(u32) == offsetof(A32JitState, upper_location_descriptor));
    constexpr int location_offset = offsetof(A32JitState, regs) + 15 * sizeof(u32);
    oaknut::Label look_up;

    prelude_info.return_stack_full = code.xptr<void*>();
    {
        oaknut::Label l_full_at;
        code.LDR(Xrsb, SP, offsetof(StackLayout, rsb_base));
        code.LDR(Xscratch0, l_full_at);
        code.LDR(Xscratch0, Xscratch0);
        code.BR(Xscratch0);
        code.align(8);
        code.l(l_full_at);
        code.dx(mcl::bit_cast<u64>(&return_stack_full_at));
    }

    prelude_info.call_return_to_dispatcher = code.xptr<void*>();
    oaknut::Label return_to_dispatcher;
    if (conf.HasOptimization(OptimizationFlag::ReturnStackBuffer)) {
        EmitPushReturn(code);
    }
    code.B(return_to_dispatcher);

    // LinkTarget::DispatchTo
    prelude_info.call_dispatch_to = code.xptr<void*>();
    if (conf.HasOptimization(OptimizationFlag::ReturnStackBuffer)) {
        EmitPushReturn(code);
    }
    prelude_info.dispatch_to = code.xptr<void*>();
    {
        // X0: location (the T flag is bit 32, not bit 0)
        code.AND(W2, W0, 1);
        code.EOR(W0, W0, W2);
        code.ORR(W1, W1, W2);
        code.ORR(X0, X0, X1, LSL, 32);
        code.B(look_up);
    }

    prelude_info.return_to_dispatcher = code.xptr<void*>();
    {
        oaknut::Label l_this, l_addr, l_table, table_miss, halted, thumb;

        code.l(return_to_dispatcher);
        code.LDUR(X0, Xstate, location_offset);

        code.l(look_up);
        code.LDR(Wscratch0, Xhalt);
        code.CBNZ(Wscratch0, halted);

        if (conf.enable_cycle_counting) {
            code.CMP(Xticks, 0);
            code.B(LE, halted);
        }

        if (fast_dispatch_table) {
            // the index has to match FastDispatchIndex
            static_assert(sizeof(FastDispatchEntry) == 16 && offsetof(FastDispatchEntry, code_ptr) == 8);
            code.LDR(X2, l_table);
            code.EOR(W1, W0, W0, LSR, fast_dispatch_bits);
            code.UBFX(W1, W1, 1, fast_dispatch_bits);
            code.ADD(X1, X2, X1, LSL, 4);
            code.LDP(X2, X3, X1);
            code.EON(X2, X2, X0);
            code.CBNZ(X2, table_miss);
            code.BR(X3);
        }

        code.l(table_miss);
        // From here on the state has to know. Code for ARM is aligned.
        code.TBNZ(X0, 32, thumb);
        code.AND(X0, X0, ~u64{3});
        code.l(thumb);
        code.STUR(X0, Xstate, location_offset);
        EmitStoreGuestRegisters(code);
        code.MRS(Xscratch0, oaknut::SystemReg::FPSR);
        code.STR(Wscratch0, Xstate, offsetof(A32JitState, fpsr));
        if (flags_stay_in_host) {
            code.MRS(Xscratch0, oaknut::SystemReg::NZCV);
            code.STR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_nzcv));
        }
        code.LDR(X0, l_this);
        code.MOV(X1, Xstate);
        code.LDR(Xscratch0, l_addr);
        code.BLR(Xscratch0);
        code.LDR(Wscratch0, Xstate, offsetof(A32JitState, fpsr));
        code.MSR(oaknut::SystemReg::FPSR, Xscratch0);
        if (flags_stay_in_host) {
            code.LDR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_nzcv));
            code.MSR(oaknut::SystemReg::NZCV, Xscratch0);
        }
        EmitReloadGuestRegisters(code);
        code.BR(X0);

        code.l(halted);
        oaknut::Label halted_in_thumb;
        code.TBNZ(X0, 32, halted_in_thumb);
        code.AND(X0, X0, ~u64{3});
        code.l(halted_in_thumb);
        code.STUR(X0, Xstate, location_offset);
        code.B(return_from_run_code);

        const auto fn = [](A32AddressSpace& self, A32JitState& context) -> CodePtr {
            const IR::LocationDescriptor location = context.GetLocationDescriptor();
            const CodePtr code_ptr = self.GetOrEmit(location);
            if (self.fast_dispatch_table) {
                self.fast_dispatch_table[FastDispatchIndex(location.Value())] = {~location.Value(), code_ptr};
            }
            return code_ptr;
        };

        code.align(8);
        code.l(l_this);
        code.dx(mcl::bit_cast<u64>(this));
        code.l(l_addr);
        code.dx(mcl::bit_cast<u64>(Common::FptrCast(fn)));
        code.l(l_table);
        code.dx(mcl::bit_cast<u64>(fast_dispatch_table.get()));
    }

    prelude_info.return_from_run_code = code.xptr<void*>();
    {
        code.l(return_from_run_code);

        code.MRS(Xscratch0, oaknut::SystemReg::FPSR);
        code.STR(Wscratch0, Xstate, offsetof(A32JitState, fpsr));
        if (flags_stay_in_host) {
            code.MRS(Xscratch0, oaknut::SystemReg::NZCV);
            code.STR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_nzcv));
        }

        EmitStoreGuestRegisters(code);

        if (conf.enable_cycle_counting) {
            code.LDR(X1, SP, offsetof(StackLayout, cycles_to_run));
            code.SUB(X1, X1, Xticks);
            code.BL(prelude_info.add_ticks);
        }

        code.LDR(Wscratch0, SP, offsetof(StackLayout, save_host_fpcr));
        code.MSR(oaknut::SystemReg::FPCR, Xscratch0);

        oaknut::Label exit_hr_loop;
        code.l(exit_hr_loop);
        code.LDAXR(W0, Xhalt);
        code.STLXR(Wscratch0, WZR, Xhalt);
        code.CBNZ(Wscratch0, exit_hr_loop);

        ABI_PopRegisters(code, ABI_CALLEE_SAVE | (1 << 30), sizeof(StackLayout));
        code.RET();
    }

    code.align(8);
    code.l(l_return_stack);
    code.dx(mcl::bit_cast<u64>(ReturnStackBase()));

    prelude_info.end_of_prelude = code.offset();

    // Only the prelude has been written: maintaining the caches over the whole code cache (128 MiB) costs about 10 ms
    // for every guest thread that is created.
    mem.invalidate(mem.ptr(), static_cast<std::size_t>(code.offset()));
    ProtectCodeMemory();
}

EmitConfig A32AddressSpace::GetEmitConfig() {
    return EmitConfig{
        .optimizations = conf.unsafe_optimizations ? conf.optimizations : conf.optimizations & all_safe_optimizations,

        .hook_isb = conf.hook_isb,

        .cntfreq_el0{},
        .ctr_el0{},
        .dczid_el0{},
        .tpidrro_el0{},
        .tpidr_el0{},

        .check_halt_on_memory_access = conf.check_halt_on_memory_access,

        .page_table_pointer = mcl::bit_cast<u64>(conf.page_table),
        .page_table_address_space_bits = 32,
        .page_table_pointer_mask_bits = conf.page_table_pointer_mask_bits,
        .silently_mirror_page_table = true,
        .absolute_offset_page_table = conf.absolute_offset_page_table,
        .detect_misaligned_access_via_page_table = conf.detect_misaligned_access_via_page_table,
        .only_detect_misalignment_via_page_table_on_page_boundary = conf.only_detect_misalignment_via_page_table_on_page_boundary,

        .fastmem_pointer = conf.fastmem_pointer,
        .recompile_on_fastmem_failure = conf.recompile_on_fastmem_failure,
        .fastmem_address_space_bits = 32,
        .silently_mirror_fastmem = true,
        .fastmem_has_guards = conf.fastmem_has_guards,

        .wall_clock_cntpct = conf.wall_clock_cntpct,
        .enable_cycle_counting = conf.enable_cycle_counting,

        .always_little_endian = conf.always_little_endian,

        .descriptor_to_fpcr = [](const IR::LocationDescriptor& location) { return FP::FPCR{A32::LocationDescriptor{location}.FPSCR().Value()}; },
        .emit_block_condition = EmitA32BlockCondition,
        .emit_terminal = EmitA32Terminal,
        .emit_check_memory_abort = EmitA32CheckMemoryAbort,

        .state_nzcv_offset = offsetof(A32JitState, cpsr_nzcv),
        .state_fpsr_offset = offsetof(A32JitState, fpsr),
        .state_exclusive_offset = offsetof(A32JitState, exclusive),
        .state_exclusive_counters_offset = offsetof(A32JitState, exclusive_counters),

        .coprocessors = conf.coprocessors,

        .very_verbose_debugging_output = conf.very_verbose_debugging_output,
    };
}

void A32AddressSpace::RegisterNewBasicBlock(const IR::Block& block, [[maybe_unused]] const EmittedBlockInfo& block_info) {
    const A32::LocationDescriptor descriptor{block.Location()};
    const A32::LocationDescriptor end_location{block.EndLocation()};
    const auto range = boost::icl::discrete_interval<u32>::closed(descriptor.PC(), end_location.PC() - 1);
    block_ranges.AddRange(range, descriptor);

#if ECV_ORACLE
    if (ecv_jit_map_enabled()) {
        std::vector<u32> words;
        for (u32 pc = descriptor.PC() & ~u32(3); pc < end_location.PC(); pc += 4) {
            words.push_back(conf.callbacks->MemoryReadCode(pc).value_or(0));
        }
        ecv_jit_map_block(descriptor.PC(), static_cast<u32>(words.size() * 4), words.data(), block.Location().Value(), block_info.entry_point, static_cast<u32>(block_info.size));
    }
#endif
}

}  // namespace Dynarmic::Backend::Arm64
