/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include <algorithm>
#include <cstring>

#include <boost/variant/get.hpp>
#include <mcl/bit/bit_field.hpp>
#include <oaknut/oaknut.hpp>

#include "dynarmic/backend/arm64/a32_jitstate.h"
#include "dynarmic/backend/arm64/abi.h"
#include "dynarmic/backend/arm64/code_table.h"
#include "dynarmic/backend/arm64/emit_arm64.h"
#include "dynarmic/backend/arm64/emit_arm64_memory.h"
#include "dynarmic/backend/arm64/emit_context.h"
#include "dynarmic/backend/arm64/fpsr_manager.h"
#include "dynarmic/backend/arm64/guest_registers.h"
#include "dynarmic/backend/arm64/reg_alloc.h"
#include "dynarmic/backend/arm64/stack_layout.h"
#include "dynarmic/frontend/A32/a32_types.h"
#include "dynarmic/interface/halt_reason.h"
#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/microinstruction.h"
#include "dynarmic/ir/opcodes.h"

namespace Dynarmic::Backend::Arm64 {

using namespace oaknut::util;

static constexpr u32 host_flags_nz = 0xC000'0000;
static constexpr u32 host_flags_nzcv = 0xF000'0000;

static u32 FlagsReadByCond(IR::Cond cond) {
    switch (cond) {
    case IR::Cond::EQ:
    case IR::Cond::NE:
    case IR::Cond::MI:
    case IR::Cond::PL:
        return host_flags_nz;
    default:
        return host_flags_nzcv;
    }
}

bool HostFlagsAreGood(const EmitContext& ctx, IR::Cond cond) {
    return (FlagsReadByCond(cond) & ~ctx.host_flags_valid) == 0;
}

void EmitLoadGuestFlags(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Cond cond) {
    if (!HostFlagsAreGood(ctx, cond)) {
        ASSERT(ctx.flags_in_state);
        code.LDR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_nzcv));
        code.MSR(oaknut::SystemReg::NZCV, Xscratch0);
        ctx.host_flags_valid = host_flags_nzcv;
    }
}

void EmitStoreGuestFlags(oaknut::CodeGenerator& code, EmitContext& ctx, std::optional<oaknut::WReg> Wnzcv) {
    if (ctx.flags_in_state || ctx.host_flags_valid != host_flags_nzcv) {
        return;
    }
    if (!Wnzcv) {
        code.MRS(Xscratch0, oaknut::SystemReg::NZCV);
        Wnzcv = Wscratch0;
    }
    code.STR(*Wnzcv, Xstate, offsetof(A32JitState, cpsr_nzcv));
    ctx.flags_in_state = true;
}

void EmitFlagsForNextBlock(oaknut::CodeGenerator& code, EmitContext& ctx) {
    if (ctx.conf.FlagsStayInHost() && (ctx.block.FlagsLiveBehind() & 0xF000'0000) != 0) {
        EmitLoadGuestFlags(code, ctx, IR::Cond::GT);  // reads N, Z and V: all of them
    }
}

void EmitA32Terminal(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Term::Terminal terminal, IR::LocationDescriptor initial_location, bool is_single_step);

void EmitA32Terminal(oaknut::CodeGenerator&, EmitContext&, IR::Term::Interpret, IR::LocationDescriptor, bool) {
    ASSERT_FALSE("Interpret should never be emitted.");
}

void EmitA32Terminal(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Term::ReturnToDispatch, IR::LocationDescriptor, bool) {
    if (ctx.conf.UseReturnStack()) {
        // comes behind everything unusual, after which the entries may be wrong
        code.LDR(Xrsb, SP, offsetof(StackLayout, rsb_base));
    }
    EmitRelocation(code, ctx, LinkTarget::ReturnToDispatcher);
}

// The state holds the location of the guest (PC and the upper half of the location) only where somebody can ask for it: on the way to the
// dispatcher and around calls. Linked blocks know where they are, so they do not maintain it.
static u32 UpperLocation(EmitContext& ctx, IR::LocationDescriptor location) {
    const u32 mask = ~u32(ctx.conf.always_little_endian ? 0x2 : 0);
    return static_cast<u32>(A32::LocationDescriptor{location}.SetSingleStepping(false).UniqueHash() >> 32) & mask;
}

static u64 StateLocation(EmitContext& ctx, IR::LocationDescriptor location) {
    return (u64{UpperLocation(ctx, location)} << 32) | A32::LocationDescriptor{location}.PC();
}

// What a location has besides the PC, the T flag and the IT state. Return stack entries are only good for the one they were made with.
static u32 LocationMode(EmitContext& ctx, IR::LocationDescriptor location) {
    return UpperLocation(ctx, location) & 0xFFFF'0002;
}

static_assert(offsetof(A32JitState, regs) + 16 * sizeof(u32) == offsetof(A32JitState, upper_location_descriptor));
constexpr int state_location_offset = offsetof(A32JitState, regs) + 15 * sizeof(u32);

static void EmitStoreLocation(oaknut::CodeGenerator& code, EmitContext& ctx, IR::LocationDescriptor location) {
    code.MOV(Xscratch0, StateLocation(ctx, location));
    code.STUR(Xscratch0, Xstate, state_location_offset);
}

static void EmitForgetReturns(oaknut::CodeGenerator& code, EmitContext& ctx) {
    if (ctx.conf.UseReturnStack()) {
        code.LDR(Xrsb, SP, offsetof(StackLayout, rsb_base));
    }
}

// One instruction to the next block. Behind the block: the way there while that block does not exist, or when exit is taken.
static void EmitLinkedBranch(oaknut::CodeGenerator& code, EmitContext& ctx, IR::LocationDescriptor next, BlockRelocationType type = BlockRelocationType::Branch, SharedLabel exit = GenSharedLabel()) {
    const std::ptrdiff_t branch_offset = code.xptr<CodePtr>() - ctx.ebi.entry_point;
    // (a block without any instruction would share its address with the next one)
    if (type == BlockRelocationType::Branch && ctx.emitting_usual_way && ctx.block_behind == next && branch_offset != 0) {
        // Always the last thing a block does
        type = BlockRelocationType::FallThrough;
        ctx.falls_through_at = branch_offset;
    } else {
        code.NOP();
    }
    ctx.deferred_emits.emplace_back([&code, &ctx, next, type, exit, branch_offset] {
        EmitBlockLinkRelocation(code, ctx, next, type, branch_offset);
        code.l(*exit);
        EmitStoreLocation(code, ctx, next);
        EmitRelocation(code, ctx, LinkTarget::ReturnToDispatcher);
    });
}

// The instructions of a conditional branch without their target
constexpr u32 branch_if_zero = 0x3400'0000;  // CBZ Wt
static u32 BranchIfCond(IR::Cond cond) {
    return 0x5400'0000 | static_cast<u32>(cond);
}
static u32 InvertBranch(u32 branch) {
    return (branch & 0xFF00'0000) == 0x5400'0000 ? branch ^ 1 : branch ^ 0x0100'0000;
}

// The same for a conditional branch
static void EmitLinkedBranchIf(oaknut::CodeGenerator& code, EmitContext& ctx, u32 branch, IR::LocationDescriptor next) {
    const std::ptrdiff_t branch_offset = code.xptr<CodePtr>() - ctx.ebi.entry_point;
    code.NOP();
    ctx.deferred_emits.emplace_back([&code, &ctx, branch, next, branch_offset] {
        EmitBlockLinkRelocation(code, ctx, next, BlockRelocationType::BranchIf, branch_offset, branch);
        const std::ptrdiff_t far_branch_offset = code.xptr<CodePtr>() - ctx.ebi.entry_point;
        code.NOP();
        EmitBlockLinkRelocation(code, ctx, next, BlockRelocationType::Branch, far_branch_offset);
        EmitStoreLocation(code, ctx, next);
        EmitRelocation(code, ctx, LinkTarget::ReturnToDispatcher);
    });
}

static void PatchBranchIf(EmitContext& ctx, u32 branch, std::ptrdiff_t branch_offset, std::ptrdiff_t target_offset) {
    const u32 instruction = branch | ((static_cast<u32>((target_offset - branch_offset) >> 2) & 0x7FFFF) << 5);
    std::memcpy(const_cast<std::byte*>(ctx.ebi.entry_point) + branch_offset, &instruction, sizeof(instruction));
}

static bool GoesBack(EmitContext& ctx, IR::LocationDescriptor next) {
    return A32::LocationDescriptor{next}.PC() <= A32::LocationDescriptor{ctx.block.Location()}.PC();
}

// Calls leave it to the callee (or to whoever stands in for it) to push the way back, which is in X30 there. That takes LR to have the
// return address, as every call instruction leaves it.
static bool IsCall(EmitContext& ctx) {
    if (!ctx.call_returns_to) {
        return false;
    }
    const A32::LocationDescriptor location{*ctx.call_returns_to};
    const u32 return_address = location.PC() | (location.TFlag() ? 1u : 0u);
    const auto lr = std::find_if(ctx.block.rbegin(), ctx.block.rend(), [](const IR::Inst& inst) { return inst.GetOpcode() == IR::Opcode::A32SetRegister && inst.GetArg(0).GetA32RegRef() == A32::Reg::LR; });
    return lr != ctx.block.rend() && lr->GetArg(1).IsImmediate() && lr->GetArg(1).GetU32() == return_address;
}

// BL to the entry for calls in front of the next block
static void EmitLinkedCall(oaknut::CodeGenerator& code, EmitContext& ctx, IR::LocationDescriptor next, SharedLabel exit) {
    const std::ptrdiff_t call_offset = code.xptr<CodePtr>() - ctx.ebi.entry_point;
    code.NOP();
    ctx.deferred_emits.emplace_back([&code, &ctx, next, exit, call_offset] {
        // For blocks without such an entry, and while there is no block
        EmitBlockLinkRelocation(code, ctx, next, BlockRelocationType::Call, call_offset);
        EmitPushReturn(code);
        const std::ptrdiff_t branch_offset = code.xptr<CodePtr>() - ctx.ebi.entry_point;
        code.NOP();
        EmitBlockLinkRelocation(code, ctx, next, BlockRelocationType::Branch, branch_offset);
        code.l(*exit);
        EmitStoreLocation(code, ctx, next);
        EmitRelocation(code, ctx, LinkTarget::ReturnToDispatcher);
    });
}

void EmitA32Terminal(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Term::LinkBlock terminal, IR::LocationDescriptor initial_location, bool is_single_step) {
    if (!ctx.conf.HasOptimization(OptimizationFlag::BlockLinking) || is_single_step) {
        EmitStoreLocation(code, ctx, terminal.next);
        EmitRelocation(code, ctx, LinkTarget::ReturnToDispatcher);
        return;
    }

    SharedLabel exit = GenSharedLabel();
    if (ctx.conf.enable_cycle_counting) {
        code.CMP(Xticks, 0);
        code.B(LE, *exit);
    } else if (GoesBack(ctx, terminal.next) && !ctx.call_returns_to) {
        // Every endless loop jumps back somewhere (calls alone end when the stack does), so looking for a halt there is enough. It only has to
        // be seen soon: an acquire here would hold back the loads of the next block. The way out of the JIT takes the halt reason with acquire.
        code.LDR(Wscratch0, Xhalt);
        code.CBNZ(Wscratch0, *exit);
    }

    if (LocationMode(ctx, terminal.next) != LocationMode(ctx, initial_location)) {
        EmitForgetReturns(code, ctx);
    } else if (IsCall(ctx)) {
        EmitLinkedCall(code, ctx, terminal.next, exit);
        EmitLinkedBranch(code, ctx, *ctx.call_returns_to);
        return;
    }
    EmitLinkedBranch(code, ctx, terminal.next, BlockRelocationType::Branch, exit);
}

void EmitA32Terminal(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Term::LinkBlockFast terminal, IR::LocationDescriptor, bool is_single_step) {
    if (!ctx.conf.HasOptimization(OptimizationFlag::BlockLinking) || is_single_step) {
        EmitStoreLocation(code, ctx, terminal.next);
        EmitRelocation(code, ctx, LinkTarget::ReturnToDispatcher);
        return;
    }
    EmitLinkedBranch(code, ctx, terminal.next);
}

// A return that the return stack did not foresee: back above the entry that never matches
static void EmitRepairReturnStack(oaknut::CodeGenerator& code) {
    code.LDR(Xscratch0, SP, offsetof(StackLayout, rsb_base));
    // max(Xrsb, base) without the flags
    code.SUB(Xscratch1, Xrsb, Xscratch0);
    code.AND(Xscratch1, Xscratch1, Xscratch1, ASR, 63);
    code.SUB(Xrsb, Xrsb, Xscratch1);
}

void EmitA32Terminal(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Term::PopRSBHint, IR::LocationDescriptor initial_location, bool is_single_step) {
    if (!ctx.conf.UseReturnStack() || is_single_step) {
        EmitRelocation(code, ctx, LinkTarget::ReturnToDispatcher);
        return;
    }

    SharedLabel other = GenSharedLabel();
    if (ctx.call_returns_to) {
        // Something that may change the location but as a rule goes on behind itself (a supervisor call, a write of the FPSCR)
        code.LDUR(Xscratch0, Xstate, state_location_offset);
        code.MOV(Xscratch1, StateLocation(ctx, *ctx.call_returns_to));
        code.SUB(Xscratch0, Xscratch0, Xscratch1);
        code.CBNZ(Xscratch0, *other);
        EmitLinkedBranch(code, ctx, *ctx.call_returns_to);
        ctx.deferred_emits.emplace_back([&code, &ctx, other] {
            code.l(*other);
            EmitForgetReturns(code, ctx);
            // the mode of the FPU may be another one now
            code.LDR(Wscratch0, Xstate, offsetof(A32JitState, upper_location_descriptor));
            code.AND(Wscratch0, Wscratch0, 0xffff0000);
            code.MSR(oaknut::SystemReg::FPCR, Xscratch0);
            EmitRelocation(code, ctx, LinkTarget::ReturnToDispatcher);
        });
        return;
    }

    code.LDUR(Xscratch0, Xstate, state_location_offset);
    code.LSR(Xscratch1, Xscratch0, 32);
    code.BFXIL(Wscratch0, Wscratch1, 0, 1);
    code.LDP(Xscratch1, Xscratch2, Xrsb, PRE_INDEXED, -s32(sizeof(RSBEntry)));
    code.SUB(Xscratch1, Xscratch1, Xscratch0);
    code.CBNZ(Xscratch1, *other);
    code.RET(Xscratch2);
    ctx.deferred_emits.emplace_back([&code, &ctx, other] {
        code.l(*other);
        EmitRepairReturnStack(code);
        EmitRelocation(code, ctx, LinkTarget::ReturnToDispatcher);
    });
}

void EmitA32Terminal(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Term::FastDispatchHint, IR::LocationDescriptor, bool is_single_step) {
    if (!IsCall(ctx) || is_single_step) {
        EmitRelocation(code, ctx, LinkTarget::ReturnToDispatcher);
        return;
    }
    EmitRelocation(code, ctx, LinkTarget::CallDispatcher);
    EmitLinkedBranch(code, ctx, *ctx.call_returns_to);
}

// Which of two blocks goes right behind this one: not the one that a loop jumps back to, and else the one that is there in the guest as well
static bool PrefersThen(const IR::Block& block, IR::LocationDescriptor then_next, IR::LocationDescriptor else_next) {
    const auto pc = [](IR::LocationDescriptor location) { return A32::LocationDescriptor{location}.PC(); };
    const bool then_back = pc(then_next) <= pc(block.Location()), else_back = pc(else_next) <= pc(block.Location());
    return then_back != else_back ? else_back : pc(then_next) == pc(block.EndLocation());
}

// branch: goes to then_ when it is taken
static void EmitTwoWays(oaknut::CodeGenerator& code, EmitContext& ctx, u32 branch, const IR::Term::Terminal& then_, const IR::Term::Terminal& else_, IR::LocationDescriptor initial_location, bool is_single_step) {
    const auto* const then_link = boost::get<IR::Term::LinkBlock>(&then_);
    const auto* const else_link = boost::get<IR::Term::LinkBlock>(&else_);
    const auto simple = [&](const IR::Term::LinkBlock* link) { return link && LocationMode(ctx, link->next) == LocationMode(ctx, initial_location); };

    if (is_single_step || !ctx.conf.HasOptimization(OptimizationFlag::BlockLinking) || ctx.conf.enable_cycle_counting || ctx.call_returns_to || !simple(then_link) || !simple(else_link)) {
        const std::ptrdiff_t branch_offset = code.xptr<CodePtr>() - ctx.ebi.entry_point;
        code.NOP();
        EmitA32Terminal(code, ctx, else_, initial_location, is_single_step);
        ctx.deferred_emits.emplace_back([&code, &ctx, branch, branch_offset, then_, initial_location, is_single_step] {
            PatchBranchIf(ctx, branch, branch_offset, code.xptr<CodePtr>() - ctx.ebi.entry_point);
            EmitA32Terminal(code, ctx, then_, initial_location, is_single_step);
        });
        return;
    }

    if (GoesBack(ctx, then_link->next) || GoesBack(ctx, else_link->next)) {
        // Look for a halt ahead of the branch: one branch is left for the usual way of a loop
        // (not in Wscratch0: the branch may be on it, see CheckBit)
        SharedLabel exit = GenSharedLabel();
        code.LDR(Wscratch1, Xhalt);
        code.CBNZ(Wscratch1, *exit);
        ctx.deferred_emits.emplace_back([&code, &ctx, exit, branch, then_next = then_link->next, else_next = else_link->next] {
            code.l(*exit);
            const std::ptrdiff_t branch_offset = code.xptr<CodePtr>() - ctx.ebi.entry_point;
            code.NOP();
            EmitStoreLocation(code, ctx, else_next);
            EmitRelocation(code, ctx, LinkTarget::ReturnToDispatcher);
            PatchBranchIf(ctx, branch, branch_offset, code.xptr<CodePtr>() - ctx.ebi.entry_point);
            EmitStoreLocation(code, ctx, then_next);
            EmitRelocation(code, ctx, LinkTarget::ReturnToDispatcher);
        });
    }
    const IR::LocationDescriptor self = ctx.block.Location();
    if (const auto waited = then_link->next == self || else_link->next == self ? FindWaitedLoad(ctx) : std::nullopt) {
        const bool then_waits = then_link->next == self;
        const std::ptrdiff_t branch_offset = code.xptr<CodePtr>() - ctx.ebi.entry_point;
        code.NOP();
        ctx.deferred_emits.emplace_back([&code, &ctx, branch = then_waits ? branch : InvertBranch(branch), branch_offset, waited = *waited, self] {
            PatchBranchIf(ctx, branch, branch_offset, code.xptr<CodePtr>() - ctx.ebi.entry_point);
            EmitWaitForChange(code, ctx, waited);
            EmitLinkedBranch(code, ctx, self);
        });
        EmitLinkedBranch(code, ctx, then_waits ? else_link->next : then_link->next);
        return;
    }
    if (PrefersThen(ctx.block, then_link->next, else_link->next)) {
        EmitLinkedBranchIf(code, ctx, InvertBranch(branch), else_link->next);
        EmitLinkedBranch(code, ctx, then_link->next);
    } else {
        EmitLinkedBranchIf(code, ctx, branch, then_link->next);
        EmitLinkedBranch(code, ctx, else_link->next);
    }
}

void EmitA32Terminal(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Term::If terminal, IR::LocationDescriptor initial_location, bool is_single_step) {
    EmitLoadGuestFlags(code, ctx, terminal.if_);
    EmitTwoWays(code, ctx, BranchIfCond(terminal.if_), terminal.then_, terminal.else_, initial_location, is_single_step);
}

void EmitA32Terminal(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Term::CheckBit terminal, IR::LocationDescriptor initial_location, bool is_single_step) {
    if (ctx.check_bit_reg) {
        const u32 if_zero = branch_if_zero | static_cast<u32>(ctx.check_bit_reg->index());
        EmitTwoWays(code, ctx, ctx.check_bit_set_if_zero ? if_zero : InvertBranch(if_zero), terminal.then_, terminal.else_, initial_location, is_single_step);
        return;
    }
    code.LDRB(Wscratch0, SP, offsetof(StackLayout, check_bit));
    EmitTwoWays(code, ctx, InvertBranch(branch_if_zero | static_cast<u32>(Wscratch0.index())), terminal.then_, terminal.else_, initial_location, is_single_step);
}

void EmitA32Terminal(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Term::CheckHalt terminal, IR::LocationDescriptor initial_location, bool is_single_step) {
    SharedLabel halt = GenSharedLabel();
    code.LDR(Wscratch0, Xhalt);
    code.CBNZ(Wscratch0, *halt);
    EmitA32Terminal(code, ctx, terminal.else_, initial_location, is_single_step);
    ctx.deferred_emits.emplace_back([&code, &ctx, halt] {
        code.l(*halt);
        EmitRelocation(code, ctx, LinkTarget::ReturnToDispatcher);
    });
}

void EmitA32Terminal(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Term::Terminal terminal, IR::LocationDescriptor initial_location, bool is_single_step) {
    boost::apply_visitor([&](const auto& t) { EmitA32Terminal(code, ctx, t, initial_location, is_single_step); }, terminal);
}

void EmitA32Terminal(oaknut::CodeGenerator& code, EmitContext& ctx) {
    const A32::LocationDescriptor location{ctx.block.Location()};
    EmitA32Terminal(code, ctx, ctx.block.GetTerminal(), location.SetSingleStepping(false), location.SingleStepping());
}

void EmitA32BlockCondition(oaknut::CodeGenerator& code, EmitContext& ctx) {
    const A32::LocationDescriptor location{ctx.block.Location()};
    const IR::Cond cond = ctx.block.GetCondition();
    const IR::LocationDescriptor failed = ctx.block.ConditionFailedLocation();
    EmitLoadGuestFlags(code, ctx, cond);

    if (ctx.conf.HasOptimization(OptimizationFlag::BlockLinking) && !location.SingleStepping() && !ctx.conf.enable_cycle_counting && !GoesBack(ctx, failed) && LocationMode(ctx, failed) == LocationMode(ctx, location)) {
        EmitLinkedBranchIf(code, ctx, InvertBranch(BranchIfCond(cond)), failed);
        return;
    }
    const std::ptrdiff_t branch_offset = code.xptr<CodePtr>() - ctx.ebi.entry_point;
    code.NOP();
    ctx.deferred_emits.emplace_back([&code, &ctx, cond, failed, location, branch_offset] {
        PatchBranchIf(ctx, InvertBranch(BranchIfCond(cond)), branch_offset, code.xptr<CodePtr>() - ctx.ebi.entry_point);
        if (ctx.conf.enable_cycle_counting && ctx.block.ConditionFailedCycleCount() != 0) {
            code.SUB(Xticks, Xticks, ctx.block.ConditionFailedCycleCount());
        }
        EmitA32Terminal(code, ctx, IR::Term::LinkBlock{failed}, location, location.SingleStepping());
    });
}

// Has to agree with the last branch of the terminals above
std::optional<IR::LocationDescriptor> A32BlockBehind(const IR::Block& block) {
    const A32::LocationDescriptor location{block.Location()};
    if (location.SingleStepping()) {
        return std::nullopt;
    }
    for (const IR::Inst& inst : block) {
        if (inst.GetOpcode() == IR::Opcode::PushRSB) {
            return IR::LocationDescriptor{inst.GetArg(0).GetU64()};
        }
    }
    const IR::Term::Terminal& terminal = block.GetTerminal();
    const auto two_ways = [&](const IR::Term::Terminal& then_, const IR::Term::Terminal& else_) -> std::optional<IR::LocationDescriptor> {
        const auto* const then_link = boost::get<IR::Term::LinkBlock>(&then_);
        const auto* const else_link = boost::get<IR::Term::LinkBlock>(&else_);
        if (!then_link || !else_link) {
            return std::nullopt;
        }
        return PrefersThen(block, then_link->next, else_link->next) ? then_link->next : else_link->next;
    };
    if (const auto* const link = boost::get<IR::Term::LinkBlock>(&terminal)) {
        return link->next;
    }
    if (const auto* const link = boost::get<IR::Term::LinkBlockFast>(&terminal)) {
        return link->next;
    }
    if (const auto* const branch = boost::get<IR::Term::If>(&terminal)) {
        return two_ways(branch->then_, branch->else_);
    }
    if (const auto* const branch = boost::get<IR::Term::CheckBit>(&terminal)) {
        return two_ways(branch->then_, branch->else_);
    }
    return std::nullopt;
}

void EmitA32CheckMemoryAbort(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst, oaknut::Label& end) {
    if (!ctx.conf.check_halt_on_memory_access) {
        return;
    }

    const A32::LocationDescriptor current_location{IR::LocationDescriptor{inst->GetArg(0).GetU64()}};

    code.LDAR(Xscratch0, Xhalt);
    code.TST(Xscratch0, static_cast<u32>(HaltReason::MemoryAbort));
    code.B(EQ, end);
    EmitStoreLocation(code, ctx, current_location);
    EmitRelocation(code, ctx, LinkTarget::ReturnFromRunCode);
}

template<>
void EmitIR<IR::Opcode::A32SetCheckBit>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);

    if (args[0].IsImmediate()) {
        if (args[0].GetImmediateU1()) {
            code.MOV(Wscratch0, 1);
            code.STRB(Wscratch0, SP, offsetof(StackLayout, check_bit));
        } else {
            code.STRB(WZR, SP, offsetof(StackLayout, check_bit));
        }
    } else {
        auto Wbit = ctx.reg_alloc.ReadW(args[0]);
        RegAlloc::Realize(Wbit);
        if (std::next(IR::Block::iterator{inst}) == ctx.block.end()) {
            // The terminal looks at the register (IsZero32 left its operand there)
            ctx.check_bit_reg = *Wbit;
            return;
        }
        code.STRB(Wbit, SP, offsetof(StackLayout, check_bit));
    }
}

template<>
void EmitIR<IR::Opcode::A32GetRegister>(oaknut::CodeGenerator&, EmitContext& ctx, IR::Inst* inst) {
    const A32::Reg reg = inst->GetArg(0).GetA32RegRef();

    ASSERT(reg != A32::Reg::PC);
    ctx.reg_alloc.DefineAsGuestRegister(inst, static_cast<size_t>(reg));
}

template<>
void EmitIR<IR::Opcode::A32GetExtendedRegister32>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    const A32::ExtReg reg = inst->GetArg(0).GetA32ExtRegRef();
    ASSERT(A32::IsSingleExtReg(reg));
    const size_t index = static_cast<size_t>(reg) - static_cast<size_t>(A32::ExtReg::S0);
    const oaknut::QReg Qguest{HostVectorOfGuest(index / 4)};

    if (ctx.OnlyToGuestRegisters(inst)) {
        auto Wresult = ctx.reg_alloc.WriteW(inst);
        RegAlloc::Realize(Wresult);
        code.UMOV(Wresult, Qguest.Selem()[index % 4]);
        return;
    }
    if (index % 4 == 0) {
        ctx.reg_alloc.DefineAsGuestVector(inst, index / 4);
        return;
    }
    auto Sresult = ctx.reg_alloc.WriteS(inst);
    RegAlloc::Realize(Sresult);
    code.DUP(Sresult, Qguest.Selem()[index % 4]);
}

template<>
void EmitIR<IR::Opcode::A32GetVector>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    const A32::ExtReg reg = inst->GetArg(0).GetA32ExtRegRef();
    ASSERT(A32::IsDoubleExtReg(reg) || A32::IsQuadExtReg(reg));

    if (A32::IsQuadExtReg(reg)) {
        ctx.reg_alloc.DefineAsGuestVector(inst, static_cast<size_t>(reg) - static_cast<size_t>(A32::ExtReg::Q0));
        return;
    }
    const size_t index = static_cast<size_t>(reg) - static_cast<size_t>(A32::ExtReg::D0);
    const oaknut::QReg Qguest{HostVectorOfGuest(index / 2)};
    if (index % 2 == 0 && ctx.OnlyLower(inst)) {
        ctx.reg_alloc.DefineAsGuestVector(inst, index / 2);
        return;
    }
    auto Dresult = ctx.reg_alloc.WriteD(inst);
    RegAlloc::Realize(Dresult);
    if (index % 2 == 0) {
        code.FMOV(Dresult, Qguest.toD());
    } else {
        code.DUP(Dresult, Qguest.Delem()[1]);
    }
}

template<>
void EmitIR<IR::Opcode::A32GetExtendedRegister64>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    const A32::ExtReg reg = inst->GetArg(0).GetA32ExtRegRef();
    ASSERT(A32::IsDoubleExtReg(reg));
    const size_t index = static_cast<size_t>(reg) - static_cast<size_t>(A32::ExtReg::D0);

    if (index % 2 == 0) {
        ctx.reg_alloc.DefineAsGuestVector(inst, index / 2);
        return;
    }
    auto Dresult = ctx.reg_alloc.WriteD(inst);
    RegAlloc::Realize(Dresult);
    code.DUP(Dresult, oaknut::QReg{HostVectorOfGuest(index / 2)}.Delem()[1]);
}

// These write the whole upper half of the location themselves
static bool SetsUpperLocationItself(const IR::Block& block) {
    return std::any_of(block.begin(), block.end(), [](const IR::Inst& inst) { return inst.GetOpcode() == IR::Opcode::A32SetFpscr || inst.GetOpcode() == IR::Opcode::A32SetCpsr; });
}

template<>
void EmitIR<IR::Opcode::A32SetRegister>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    const A32::Reg reg = inst->GetArg(0).GetA32RegRef();

    auto args = ctx.reg_alloc.GetArgumentInfo(inst);

    if (reg == A32::Reg::PC && !SetsUpperLocationItself(ctx.block)) {
        const u32 upper = UpperLocation(ctx, ctx.block.EndLocation());
        if (args[1].IsImmediate()) {
            code.MOV(Xscratch0, (u64{upper} << 32) | args[1].GetImmediateU32());
            code.STUR(Xscratch0, Xstate, state_location_offset);
        } else {
            auto Wvalue = ctx.reg_alloc.ReadW(args[1]);
            RegAlloc::Realize(Wvalue);
            code.MOV(Wscratch0, upper);
            code.STP(Wvalue, Wscratch0, Xstate, state_location_offset);
        }
        return;
    }

    if (reg == A32::Reg::PC) {
        auto Wvalue = ctx.reg_alloc.ReadW(args[1]);
        RegAlloc::Realize(Wvalue);
        code.STR(Wvalue, Xstate, offsetof(A32JitState, regs) + sizeof(u32) * 15);
        return;
    }
    ctx.reg_alloc.SetGuestRegister(static_cast<size_t>(reg), args[1]);
}

template<>
void EmitIR<IR::Opcode::A32SetExtendedRegister32>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    const A32::ExtReg reg = inst->GetArg(0).GetA32ExtRegRef();
    ASSERT(A32::IsSingleExtReg(reg));
    const size_t index = static_cast<size_t>(reg) - static_cast<size_t>(A32::ExtReg::S0);

    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ctx.reg_alloc.SetGuestVectorLane(index / 4, 32, index % 4, args[1]);
}

template<>
void EmitIR<IR::Opcode::A32SetExtendedRegister64>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    const A32::ExtReg reg = inst->GetArg(0).GetA32ExtRegRef();
    ASSERT(A32::IsDoubleExtReg(reg));
    const size_t index = static_cast<size_t>(reg) - static_cast<size_t>(A32::ExtReg::D0);

    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ctx.reg_alloc.SetGuestVectorLane(index / 2, 64, index % 2, args[1]);
}

template<>
void EmitIR<IR::Opcode::A32SetLane32>(oaknut::CodeGenerator&, EmitContext& ctx, IR::Inst* inst) {
    const size_t index = A32::RegNumber(inst->GetArg(0).GetA32ExtRegRef());
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ctx.reg_alloc.CopyLaneToGuest(index / 4, 32, index % 4, args[1], args[2].GetImmediateU8());
}

template<>
void EmitIR<IR::Opcode::A32SetLane64>(oaknut::CodeGenerator&, EmitContext& ctx, IR::Inst* inst) {
    const size_t index = A32::RegNumber(inst->GetArg(0).GetA32ExtRegRef());
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ctx.reg_alloc.CopyLaneToGuest(index / 2, 64, index % 2, args[1], args[2].GetImmediateU8());
}

template<>
void EmitIR<IR::Opcode::A32SetVector>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    const A32::ExtReg reg = inst->GetArg(0).GetA32ExtRegRef();
    ASSERT(A32::IsDoubleExtReg(reg) || A32::IsQuadExtReg(reg));

    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    if (A32::IsQuadExtReg(reg)) {
        ctx.reg_alloc.SetGuestVector(static_cast<size_t>(reg) - static_cast<size_t>(A32::ExtReg::Q0), args[1]);
    } else {
        const size_t index = static_cast<size_t>(reg) - static_cast<size_t>(A32::ExtReg::D0);
        ctx.reg_alloc.SetGuestVectorLane(index / 2, 64, index % 2, args[1]);
    }
}

template<>
void EmitIR<IR::Opcode::A32GetCpsr>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto Wcpsr = ctx.reg_alloc.WriteW(inst);
    RegAlloc::Realize(Wcpsr);
    EmitStoreGuestFlags(code, ctx);

    static_assert(offsetof(A32JitState, cpsr_nzcv) + sizeof(u32) == offsetof(A32JitState, cpsr_q));

    code.LDP(Wscratch0, Wscratch1, Xstate, offsetof(A32JitState, cpsr_nzcv));
    code.LDR(Wcpsr, Xstate, offsetof(A32JitState, cpsr_jaifm));
    code.ORR(Wcpsr, Wcpsr, Wscratch0);
    code.ORR(Wcpsr, Wcpsr, Wscratch1);

    code.LDR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_ge));
    code.AND(Wscratch0, Wscratch0, 0x80808080);
    code.MOV(Wscratch1, 0x00204081);
    code.MUL(Wscratch0, Wscratch0, Wscratch1);
    code.AND(Wscratch0, Wscratch0, 0xf0000000);
    code.ORR(Wcpsr, Wcpsr, Wscratch0, LSR, 12);

    const A32::LocationDescriptor location{ctx.block.Location()};
    if (location.TFlag()) {
        code.ORR(Wcpsr, Wcpsr, 1 << 5);
    }
    if ((UpperLocation(ctx, location) & 2) != 0) {
        code.ORR(Wcpsr, Wcpsr, 1 << 9);
    }
}

template<>
void EmitIR<IR::Opcode::A32SetCpsr>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Wcpsr = ctx.reg_alloc.ReadW(args[0]);
    RegAlloc::Realize(Wcpsr);
    ctx.host_flags_valid = 0;
    ctx.flags_in_state = true;

    // NZCV, Q flags
    code.AND(Wscratch0, Wcpsr, 0xF0000000);
    code.AND(Wscratch1, Wcpsr, 1 << 27);

    static_assert(offsetof(A32JitState, cpsr_nzcv) + sizeof(u32) == offsetof(A32JitState, cpsr_q));
    code.STP(Wscratch0, Wscratch1, Xstate, offsetof(A32JitState, cpsr_nzcv));

    // GE flags
    // this does the following:
    // cpsr_ge |= mcl::bit::get_bit<19>(cpsr) ? 0xFF000000 : 0;
    // cpsr_ge |= mcl::bit::get_bit<18>(cpsr) ? 0x00FF0000 : 0;
    // cpsr_ge |= mcl::bit::get_bit<17>(cpsr) ? 0x0000FF00 : 0;
    // cpsr_ge |= mcl::bit::get_bit<16>(cpsr) ? 0x000000FF : 0;
    code.UBFX(Wscratch0, Wcpsr, 16, 4);
    code.MOV(Wscratch1, 0x00204081);
    code.MUL(Wscratch0, Wscratch0, Wscratch1);
    code.AND(Wscratch0, Wscratch0, 0x01010101);
    code.LSL(Wscratch1, Wscratch0, 8);
    code.SUB(Wscratch0, Wscratch1, Wscratch0);

    // Other flags
    code.MOV(Wscratch1, 0x010001DF);
    code.AND(Wscratch1, Wcpsr, Wscratch1);

    static_assert(offsetof(A32JitState, cpsr_jaifm) + sizeof(u32) == offsetof(A32JitState, cpsr_ge));
    code.STP(Wscratch1, Wscratch0, Xstate, offsetof(A32JitState, cpsr_jaifm));

    // IT state
    code.AND(Wscratch0, Wcpsr, 0xFC00);
    code.LSR(Wscratch1, Wcpsr, 17);
    code.AND(Wscratch1, Wscratch1, 0x300);
    code.ORR(Wscratch0, Wscratch0, Wscratch1);

    // E flag, T flag
    code.LSR(Wscratch1, Wcpsr, 8);
    code.AND(Wscratch1, Wscratch1, 0x2);
    code.ORR(Wscratch0, Wscratch0, Wscratch1);
    code.MOV(Wscratch1, UpperLocation(ctx, ctx.block.Location()) & 0xFFFF0000);
    code.BFXIL(Wscratch0, Wcpsr, 5, 1);
    code.ORR(Wscratch0, Wscratch0, Wscratch1);
    code.STR(Wscratch0, Xstate, offsetof(A32JitState, upper_location_descriptor));
}

static void EmitSetGuestFlags(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    const bool in_flags = args[0].IsInFlags();

    if (ctx.conf.FlagsStayInHost()) {
        if (!in_flags) {
            auto Wnzcv = ctx.reg_alloc.ReadW(args[0]);
            RegAlloc::Realize(Wnzcv);
            ctx.reg_alloc.SpillFlags();
            code.MSR(oaknut::SystemReg::NZCV, Wnzcv->toX());
        }
        ctx.host_flags_valid = host_flags_nzcv;
        ctx.flags_in_state = false;
        return;
    }

    auto Wnzcv = ctx.reg_alloc.ReadW(args[0]);
    RegAlloc::Realize(Wnzcv);
    ctx.host_flags_valid = in_flags ? host_flags_nzcv : 0;
    code.STR(Wnzcv, Xstate, offsetof(A32JitState, cpsr_nzcv));
}

template<>
void EmitIR<IR::Opcode::A32SetCpsrNZCV>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    EmitSetGuestFlags(code, ctx, inst);
}

template<>
void EmitIR<IR::Opcode::A32SetCpsrNZCVRaw>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    EmitSetGuestFlags(code, ctx, inst);
}

template<>
void EmitIR<IR::Opcode::A32SetCpsrNZCVQ>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Wnzcv = ctx.reg_alloc.ReadW(args[0]);
    RegAlloc::Realize(Wnzcv);

    static_assert(offsetof(A32JitState, cpsr_nzcv) + sizeof(u32) == offsetof(A32JitState, cpsr_q));

    ctx.host_flags_valid = 0;
    ctx.flags_in_state = true;
    code.AND(Wscratch0, Wnzcv, 0xf000'0000);
    code.AND(Wscratch1, Wnzcv, 0x0800'0000);
    code.STP(Wscratch0, Wscratch1, Xstate, offsetof(A32JitState, cpsr_nzcv));
}

// Some flags get a new value, which put_new ORs into Wscratch0; the kept ones stay
static void EmitChangeGuestFlags(oaknut::CodeGenerator& code, EmitContext& ctx, u32 kept, bool nz_in_flags, auto&& put_new) {
    if (ctx.conf.FlagsStayInHost()) {
        ctx.reg_alloc.SpillFlags();
    }
    code.LDR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_nzcv));
    code.AND(Wscratch0, Wscratch0, kept);
    put_new();
    if (ctx.conf.FlagsStayInHost()) {
        code.MSR(oaknut::SystemReg::NZCV, Xscratch0);
        ctx.host_flags_valid = host_flags_nzcv;
        ctx.flags_in_state = false;
    } else {
        code.STR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_nzcv));
        ctx.host_flags_valid = nz_in_flags ? host_flags_nz : 0;
    }
}

template<>
void EmitIR<IR::Opcode::A32SetCpsrNZ>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    const bool in_flags = args[0].IsInFlags();
    EmitStoreGuestFlags(code, ctx);
    auto Wnz = ctx.reg_alloc.ReadW(args[0]);
    RegAlloc::Realize(Wnz);

    EmitChangeGuestFlags(code, ctx, 0x3000'0000, in_flags, [&] { code.ORR(Wscratch0, Wscratch0, Wnz); });
}

template<>
void EmitIR<IR::Opcode::A32SetCpsrNZC>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    const bool in_flags = args[0].IsInFlags();
    EmitStoreGuestFlags(code, ctx);

    std::optional<RAReg<oaknut::WReg>> Wnz, Wc;
    if (!args[0].IsImmediate()) {
        Wnz.emplace(ctx.reg_alloc.ReadW(args[0]));
        RegAlloc::Realize(*Wnz);
    }
    if (!args[1].IsImmediate()) {
        Wc.emplace(ctx.reg_alloc.ReadW(args[1]));
        RegAlloc::Realize(*Wc);
    }

    EmitChangeGuestFlags(code, ctx, 0x1000'0000, in_flags, [&] {
        if (Wnz) {
            code.ORR(Wscratch0, Wscratch0, *Wnz);
        }
        if (Wc) {
            code.ORR(Wscratch0, Wscratch0, *Wc);
        } else if (args[1].GetImmediateU1()) {
            code.ORR(Wscratch0, Wscratch0, 0x2000'0000);
        }
    });
}

template<>
void EmitIR<IR::Opcode::A32GetCFlag>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    const bool in_host = ctx.host_flags_valid == host_flags_nzcv;
    if (in_host && OnlyCarriesIn(ctx, inst) && ctx.reg_alloc.DefineInFlags(inst)) {
        return;
    }
    auto Wflag = ctx.reg_alloc.WriteW(inst);
    RegAlloc::Realize(Wflag);

    in_host ? code.MRS(Wflag->toX(), oaknut::SystemReg::NZCV) : code.LDR(Wflag, Xstate, offsetof(A32JitState, cpsr_nzcv));
    code.AND(Wflag, Wflag, 1 << 29);
}

void EmitOverflow(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* overflow_inst, oaknut::Cond cond) {
    if (!ctx.OverflowToQ(overflow_inst)) {
        auto Woverflow = ctx.reg_alloc.WriteW(overflow_inst);
        RegAlloc::Realize(Woverflow);
        code.CSET(Woverflow, cond);
        return;
    }
    SharedLabel set = GenSharedLabel(), end = GenSharedLabel();
    code.B(cond, *set);
    code.l(*end);
    ctx.deferred_emits.emplace_back([&code, set, end] {
        code.l(*set);
        code.MOV(Wscratch0, 1u << 27);
        code.STR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_q));
        code.B(*end);
    });
}

template<>
void EmitIR<IR::Opcode::A32OrQFlag>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    if (!inst->GetArg(0).IsImmediate() && ctx.OverflowToQ(inst->GetArg(0).GetInst())) {
        return;
    }

    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Wflag = ctx.reg_alloc.ReadW(args[0]);
    RegAlloc::Realize(Wflag);

    code.LDR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_q));
    code.ORR(Wscratch0, Wscratch0, Wflag, LSL, 27);
    code.STR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_q));
}

template<>
void EmitIR<IR::Opcode::A32GetGEFlags>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto Snzcv = ctx.reg_alloc.WriteS(inst);
    RegAlloc::Realize(Snzcv);

    code.LDR(Snzcv, Xstate, offsetof(A32JitState, cpsr_ge));
}

template<>
void EmitIR<IR::Opcode::A32SetGEFlags>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);

    auto Snzcv = ctx.reg_alloc.ReadS(args[0]);
    RegAlloc::Realize(Snzcv);

    code.STR(Snzcv, Xstate, offsetof(A32JitState, cpsr_ge));
}

template<>
void EmitIR<IR::Opcode::A32SetGEFlagsCompressed>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Wge = ctx.reg_alloc.ReadW(args[0]);
    RegAlloc::Realize(Wge);

    code.LSR(Wscratch0, Wge, 16);
    code.MOV(Wscratch1, 0x00204081);
    code.MUL(Wscratch0, Wscratch0, Wscratch1);
    code.AND(Wscratch0, Wscratch0, 0x01010101);
    code.LSL(Wscratch1, Wscratch0, 8);
    code.SUB(Wscratch0, Wscratch1, Wscratch0);
    code.STR(Wscratch0, Xstate, offsetof(A32JitState, cpsr_ge));
}

static void EmitStoreBXLocation(oaknut::CodeGenerator& code, u32 upper_without_t, oaknut::WReg Wpc) {
    code.ANDS(Wscratch0, Wpc, 1);
    code.MOV(Wscratch1, 3);
    code.CSEL(Wscratch1, Wscratch0, Wscratch1, NE);
    code.BIC(Wscratch1, Wpc, Wscratch1);
    code.MOV(Wscratch0, upper_without_t);
    code.CINC(Wscratch0, Wscratch0, NE);
    code.STP(Wscratch1, Wscratch0, Xstate, state_location_offset);
}

enum class BranchAtTheEnd {
    No,
    Return,
    Jump,  // or call
};

// Whether nothing comes behind the branch, so that it can leave the block itself
static BranchAtTheEnd IsBranchAtTheEnd(EmitContext& ctx, IR::Inst* inst) {
    if (!ctx.conf.UseReturnStack() || A32::LocationDescriptor{ctx.block.Location()}.SingleStepping()) {
        return BranchAtTheEnd::No;
    }
    if (!std::all_of(std::next(IR::Block::iterator{inst}), ctx.block.end(), [](const IR::Inst& i) { return i.GetOpcode() == IR::Opcode::Void; })) {
        return BranchAtTheEnd::No;
    }
    const IR::Term::Terminal& terminal = ctx.block.GetTerminal();
    if (boost::get<IR::Term::PopRSBHint>(&terminal) && !ctx.call_returns_to) {
        return BranchAtTheEnd::Return;
    }
    return boost::get<IR::Term::FastDispatchHint>(&terminal) ? BranchAtTheEnd::Jump : BranchAtTheEnd::No;
}

static void EmitDispatchTo(oaknut::CodeGenerator& code, EmitContext& ctx, u32 upper_without_t, oaknut::WReg Wpc) {
    code.MOV(W0, Wpc);
    LinkTarget call = LinkTarget::CallDispatchTo, jump = LinkTarget::DispatchTo;
    if (ctx.conf.HasOptimization(OptimizationFlag::FastDispatch) && upper_without_t == CodeTable::modes[0]) {
        call = LinkTarget::CallDispatchInMode0;
        jump = LinkTarget::DispatchInMode0;
    } else if (ctx.conf.HasOptimization(OptimizationFlag::FastDispatch) && upper_without_t == CodeTable::modes[1]) {
        call = LinkTarget::CallDispatchInMode1;
        jump = LinkTarget::DispatchInMode1;
    } else {
        code.MOV(W1, upper_without_t);
    }
    if (IsCall(ctx)) {
        EmitRelocation(code, ctx, call);
        EmitLinkedBranch(code, ctx, *ctx.call_returns_to);
    } else {
        EmitRelocation(code, ctx, jump);
    }
}

template<>
void EmitIR<IR::Opcode::A32BXWritePC>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);

    const u32 upper_without_t = UpperLocation(ctx, ctx.block.EndLocation()) & 0xFFFFFFFE;

    if (args[0].IsImmediate()) {
        const u32 new_pc = args[0].GetImmediateU32();
        const u32 mask = mcl::bit::get_bit<0>(new_pc) ? 0xFFFFFFFE : 0xFFFFFFFC;
        const u32 new_upper = upper_without_t | (mcl::bit::get_bit<0>(new_pc) ? 1 : 0);

        code.MOV(Xscratch0, (u64{new_upper} << 32) | (new_pc & mask));
        code.STUR(Xscratch0, Xstate, state_location_offset);
        return;
    }

    auto Wpc = ctx.reg_alloc.ReadW(args[0]);
    RegAlloc::Realize(Wpc);

    const BranchAtTheEnd end = IsBranchAtTheEnd(ctx, inst);
    if (end == BranchAtTheEnd::No) {
        ctx.reg_alloc.SpillFlags();
        EmitStoreBXLocation(code, upper_without_t, Wpc);
        return;
    }

    ctx.fpsr.Load();
    EmitFlagsForNextBlock(code, ctx);
    ctx.terminal_emitted = true;

    if (end == BranchAtTheEnd::Jump) {
        EmitDispatchTo(code, ctx, upper_without_t, Wpc);
        return;
    }

    SharedLabel other = GenSharedLabel();
    code.LDP(Xscratch0, Xscratch1, Xrsb, PRE_INDEXED, -s32(sizeof(RSBEntry)));
    code.SUB(Xscratch0, Xscratch0, Wpc, UXTW);
    code.CBNZ(Xscratch0, *other);
    code.RET(Xscratch1);
    ctx.deferred_emits.emplace_back([&code, &ctx, other, upper_without_t, Wpc = *Wpc] {
        code.l(*other);
        EmitRepairReturnStack(code);
        EmitDispatchTo(code, ctx, upper_without_t, Wpc);
    });
}

template<>
void EmitIR<IR::Opcode::A32UpdateUpperLocationDescriptor>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst*) {
    if (SetsUpperLocationItself(ctx.block)) {
        return;
    }
    for (auto& inst : ctx.block) {
        if (inst.GetOpcode() == IR::Opcode::A32BXWritePC || (inst.GetOpcode() == IR::Opcode::A32SetRegister && inst.GetArg(0).GetA32RegRef() == A32::Reg::PC)) {
            return;
        }
    }
    code.MOV(Wscratch0, UpperLocation(ctx, ctx.block.EndLocation()));
    code.STR(Wscratch0, Xstate, offsetof(A32JitState, upper_location_descriptor));
}

template<>
void EmitIR<IR::Opcode::A32CallSupervisor>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ctx.reg_alloc.PrepareForGuestStateCall();

    if (ctx.conf.enable_cycle_counting) {
        code.LDR(X1, SP, offsetof(StackLayout, cycles_to_run));
        code.SUB(X1, X1, Xticks);
        EmitRelocation(code, ctx, LinkTarget::AddTicks);
    }

    code.MOV(W1, args[0].GetImmediateU32());
    EmitRelocation(code, ctx, LinkTarget::CallSVC);
    // Where the flags end at calls they were not stored for this one. What the state has is as good as anything for code that is not known
    // to read them.
    ctx.flags_in_state = true;

    if (ctx.conf.enable_cycle_counting) {
        EmitRelocation(code, ctx, LinkTarget::GetTicksRemaining);
        code.STR(X0, SP, offsetof(StackLayout, cycles_to_run));
        code.MOV(Xticks, X0);
    }
}

template<>
void EmitIR<IR::Opcode::A32ExceptionRaised>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ctx.reg_alloc.PrepareForGuestStateCall();

    if (ctx.conf.enable_cycle_counting) {
        code.LDR(X1, SP, offsetof(StackLayout, cycles_to_run));
        code.SUB(X1, X1, Xticks);
        EmitRelocation(code, ctx, LinkTarget::AddTicks);
    }

    code.MOV(W1, args[0].GetImmediateU32());
    code.MOV(W2, args[1].GetImmediateU32());
    EmitRelocation(code, ctx, LinkTarget::ExceptionRaised);

    if (ctx.conf.enable_cycle_counting) {
        EmitRelocation(code, ctx, LinkTarget::GetTicksRemaining);
        code.STR(X0, SP, offsetof(StackLayout, cycles_to_run));
        code.MOV(Xticks, X0);
    }
}

template<>
void EmitIR<IR::Opcode::A32DataSynchronizationBarrier>(oaknut::CodeGenerator& code, EmitContext&, IR::Inst*) {
    // For the guest it orders what the threads see of each other, and they are cores of one domain here. To wait until every access of the core
    // is complete, as DSB does, would only cost: an eighth of the time of the game threads in one game.
    code.DMB(oaknut::BarrierOp::ISH);
}

template<>
void EmitIR<IR::Opcode::A32DataMemoryBarrier>(oaknut::CodeGenerator& code, EmitContext&, IR::Inst*) {
    code.DMB(oaknut::BarrierOp::ISH);
}

template<>
void EmitIR<IR::Opcode::A32StoreBarrier>(oaknut::CodeGenerator& code, EmitContext&, IR::Inst*) {
    code.DMB(oaknut::BarrierOp::ISHST);
}

template<>
void EmitIR<IR::Opcode::A32InstructionSynchronizationBarrier>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst*) {
    if (!ctx.conf.hook_isb) {
        return;
    }

    ctx.reg_alloc.PrepareForGuestStateCall();
    EmitRelocation(code, ctx, LinkTarget::InstructionSynchronizationBarrierRaised);
}

template<>
void EmitIR<IR::Opcode::A32GetFpscr>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto Wfpscr = ctx.reg_alloc.WriteW(inst);
    RegAlloc::Realize(Wfpscr);
    ctx.fpsr.Spill();

    static_assert(offsetof(A32JitState, fpsr) + sizeof(u32) == offsetof(A32JitState, fpsr_nzcv));

    code.MOV(Wfpscr, UpperLocation(ctx, ctx.block.Location()) & 0xffff'0000);
    code.LDP(Wscratch0, Wscratch1, Xstate, offsetof(A32JitState, fpsr));
    code.ORR(Wscratch0, Wscratch0, Wscratch1);
    code.ORR(Wfpscr, Wfpscr, Wscratch0);
}

template<>
void EmitIR<IR::Opcode::A32SetFpscr>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Wfpscr = ctx.reg_alloc.ReadW(args[0]);
    RegAlloc::Realize(Wfpscr);
    ctx.fpsr.Overwrite();

    static_assert(offsetof(A32JitState, fpsr) + sizeof(u32) == offsetof(A32JitState, fpsr_nzcv));

    code.MOV(Wscratch1, 0x07f7'0000);
    code.AND(Wscratch1, Wfpscr, Wscratch1);
    code.MOV(Wscratch0, UpperLocation(ctx, ctx.block.EndLocation()) & 0x0000'ffff);
    code.ORR(Wscratch0, Wscratch0, Wscratch1);
    code.STR(Wscratch0, Xstate, offsetof(A32JitState, upper_location_descriptor));

    code.MOV(Wscratch0, 0x0800'009f);
    code.AND(Wscratch0, Wfpscr, Wscratch0);
    code.AND(Wscratch1, Wfpscr, 0xf000'0000);
    code.STP(Wscratch0, Wscratch1, Xstate, offsetof(A32JitState, fpsr));
}

template<>
void EmitIR<IR::Opcode::A32GetFpscrNZCV>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto Wnzcv = ctx.reg_alloc.WriteW(inst);
    RegAlloc::Realize(Wnzcv);

    code.LDR(Wnzcv, Xstate, offsetof(A32JitState, fpsr_nzcv));
}

template<>
void EmitIR<IR::Opcode::A32SetFpscrNZCV>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    auto Wnzcv = ctx.reg_alloc.ReadW(args[0]);
    RegAlloc::Realize(Wnzcv);

    code.STR(Wnzcv, Xstate, offsetof(A32JitState, fpsr_nzcv));
}

}  // namespace Dynarmic::Backend::Arm64
