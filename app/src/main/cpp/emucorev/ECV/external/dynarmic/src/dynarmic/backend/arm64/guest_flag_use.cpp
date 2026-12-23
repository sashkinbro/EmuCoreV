/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "dynarmic/backend/arm64/guest_flag_use.h"

#include <algorithm>

#include <boost/variant/get.hpp>

#include "dynarmic/frontend/A32/a32_location_descriptor.h"
#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/cond.h"
#include "dynarmic/ir/microinstruction.h"
#include "dynarmic/ir/opcodes.h"
#include "dynarmic/ir/terminal.h"

namespace Dynarmic::Backend::Arm64 {

namespace {

constexpr u32 flag_n = 0x8000'0000;
constexpr u32 flag_z = 0x4000'0000;
constexpr u32 flag_c = 0x2000'0000;
constexpr u32 flag_v = 0x1000'0000;
constexpr u32 all_flags = 0xF000'0000;

// How far to look: compilers overwrite the flags within a few instructions, so what is not decided soon is taken for read
constexpr int max_depth = 4;

u32 FlagsOfCond(IR::Cond cond) {
    switch (cond) {
    case IR::Cond::EQ:
    case IR::Cond::NE:
        return flag_z;
    case IR::Cond::CS:
    case IR::Cond::CC:
        return flag_c;
    case IR::Cond::MI:
    case IR::Cond::PL:
        return flag_n;
    case IR::Cond::VS:
    case IR::Cond::VC:
        return flag_v;
    case IR::Cond::HI:
    case IR::Cond::LS:
        return flag_c | flag_z;
    case IR::Cond::GE:
    case IR::Cond::LT:
        return flag_n | flag_v;
    case IR::Cond::GT:
    case IR::Cond::LE:
        return flag_n | flag_z | flag_v;
    default:
        return 0;
    }
}

struct Effect {
    u32 reads = 0, writes = 0;
};

Effect EffectOf(const IR::Inst& inst, bool end_at_calls) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::A32SetCpsrNZCV:
    case IR::Opcode::A32SetCpsrNZCVRaw:
    case IR::Opcode::A32SetCpsrNZCVQ:
    case IR::Opcode::A32SetCpsr:
        return {0, all_flags};
    case IR::Opcode::A32SetCpsrNZ:
        return {0, flag_n | flag_z};
    case IR::Opcode::A32SetCpsrNZC:
        return {0, flag_n | flag_z | flag_c};
    case IR::Opcode::A32GetCFlag:
        return {flag_c, 0};
    case IR::Opcode::ConditionalSelect32:
    case IR::Opcode::ConditionalSelect64:
    case IR::Opcode::ConditionalSelectNZCV:
        return {FlagsOfCond(inst.GetArg(0).GetCond()), 0};
    case IR::Opcode::A32GetCpsr:
        return {all_flags, 0};
    // C++ code runs that may look at anything
    case IR::Opcode::A32CallSupervisor:
        return end_at_calls ? Effect{0, all_flags} : Effect{all_flags, 0};
    case IR::Opcode::A32ExceptionRaised:
    case IR::Opcode::A32InstructionSynchronizationBarrier:
    case IR::Opcode::CallHostFunction:
    case IR::Opcode::Breakpoint:
        return {all_flags, 0};
    default:
        return {};
    }
}

// What the end of a block reads itself and where it goes. False if that is not known. returns: PopRSBHint is the return of a function that
// takes the flags with it.
bool EndOf(const IR::Term::Terminal& terminal, bool returns, u32& reads, std::array<IR::LocationDescriptor, 3>& next, size_t& next_count) {
    if (const auto* const link = boost::get<IR::Term::LinkBlock>(&terminal)) {
        next[next_count++] = link->next;
        return true;
    }
    if (const auto* const link = boost::get<IR::Term::LinkBlockFast>(&terminal)) {
        next[next_count++] = link->next;
        return true;
    }
    if (returns && boost::get<IR::Term::PopRSBHint>(&terminal)) {
        return true;
    }
    if (const auto* const halt = boost::get<IR::Term::CheckHalt>(&terminal); halt && returns) {
        return EndOf(halt->else_, returns, reads, next, next_count);
    }
    const auto plain = [&](const IR::Term::Terminal& t) { return boost::get<IR::Term::LinkBlock>(&t) || boost::get<IR::Term::LinkBlockFast>(&t) || (returns && boost::get<IR::Term::PopRSBHint>(&t)); };
    if (const auto* const branch = boost::get<IR::Term::If>(&terminal)) {
        reads |= FlagsOfCond(branch->if_);
        return plain(branch->then_) && plain(branch->else_) && EndOf(branch->then_, returns, reads, next, next_count) && EndOf(branch->else_, returns, reads, next, next_count);
    }
    if (const auto* const branch = boost::get<IR::Term::CheckBit>(&terminal)) {
        return plain(branch->then_) && plain(branch->else_) && EndOf(branch->then_, returns, reads, next, next_count) && EndOf(branch->else_, returns, reads, next, next_count);
    }
    return false;
}

const IR::LocationDescriptor nowhere{0};

}  // namespace

// PopRSBHint stands for a return if the block has not just called something itself
bool GuestFlagUse::EndOfFunction(const IR::Block& block) const {
    return end_with_functions && std::none_of(block.begin(), block.end(), [](const IR::Inst& inst) { return inst.GetOpcode() == IR::Opcode::PushRSB; });
}

GuestFlagUse::Summary GuestFlagUse::Get(IR::LocationDescriptor location) {
    if (const auto iter = blocks.find(location); iter != blocks.end()) {
        return iter->second;
    }

    const std::optional<IR::Block> translated = translate(location);
    if (!translated) {
        // Not remembered: code may appear there without any invalidation
        const u32 pc = A32::LocationDescriptor{location}.PC();
        return {all_flags, 0, pc, pc, 0, all_flags, {nowhere, nowhere, nowhere}};
    }
    const IR::Block& block = *translated;
    Summary summary{0, 0, A32::LocationDescriptor{location}.PC(), A32::LocationDescriptor{block.EndLocation()}.PC(), 0, 0, {nowhere, nowhere, nowhere}, block.OtherCode()};
    for (const IR::Inst& inst : block) {
        const Effect effect = EffectOf(inst, end_with_functions);
        summary.reads |= effect.reads & ~summary.writes;
        summary.writes |= effect.writes;
    }
    u32 end_reads = 0;
    const bool known = EndOf(block.GetTerminal(), EndOfFunction(block), end_reads, summary.next, summary.next_count);
    if (!known) {
        summary.unknown = all_flags & ~end_reads & ~summary.reads & ~summary.writes;
        end_reads = all_flags;
        summary.next_count = 0;
    }
    summary.reads |= end_reads & ~summary.writes;
    if (block.GetCondition() != IR::Cond::AL) {
        summary.reads |= FlagsOfCond(block.GetCondition());
        summary.writes = 0;
        if (known) {
            summary.next[summary.next_count++] = block.ConditionFailedLocation();
        }
    }
    return blocks.insert({location, summary}).first->second;
}

u32 GuestFlagUse::LiveAt(IR::LocationDescriptor location, int depth, LookedAt& looked_at, u32 unknown) {
    Summary summary = Get(location);
    summary.reads &= ~(summary.unknown & ~unknown);
    const u32 undecided_here = summary.unknown & ~unknown;
    looked_at.emplace_back(summary.begin, summary.end);
    looked_at.insert(looked_at.end(), summary.other_code.begin(), summary.other_code.end());

    const u32 undecided = all_flags & ~summary.reads & ~summary.writes & ~undecided_here;
    if (undecided == 0) {
        return summary.reads;
    }
    if (depth == 0) {
        return summary.reads | (undecided & unknown);
    }
    // (nobody comes next: a function returns)
    u32 live = summary.reads;
    for (size_t i = 0; i < summary.next_count && (live & undecided) != undecided; i++) {
        live |= LiveAt(summary.next[i], depth - 1, looked_at, unknown) & undecided;
    }
    return live;
}

u32 GuestFlagUse::LiveBehind(const IR::Block& block, LookedAt& looked_at) {
    if (A32::LocationDescriptor{block.Location()}.SingleStepping()) {
        return all_flags;
    }
    u32 end_reads = 0;
    size_t next_count = 0;
    std::array<IR::LocationDescriptor, 3> next{nowhere, nowhere, nowhere};
    if (!EndOf(block.GetTerminal(), EndOfFunction(block), end_reads, next, next_count)) {
        return all_flags;
    }
    u32 live = 0;
    for (size_t i = 0; i < next_count && live != all_flags; i++) {
        live |= LiveAt(next[i], max_depth, looked_at);
    }
    return live;
}

bool GuestFlagUse::ReadsFlagsOfCallee(const IR::Block& block, LookedAt& looked_at) {
    const IR::Term::Terminal terminal = block.GetTerminal();
    // (writes of the FPSCR push the way back as well, and are no calls)
    const bool calls = boost::get<IR::Term::LinkBlock>(&terminal) || boost::get<IR::Term::FastDispatchHint>(&terminal);
    // Supervisor calls inside of the block
    u32 written = all_flags;
    for (const IR::Inst& inst : block) {
        if (inst.GetOpcode() == IR::Opcode::A32CallSupervisor) {
            written = 0;
            continue;
        }
        const Effect effect = EffectOf(inst, true);
        if ((effect.reads & ~written) != 0) {
            return true;
        }
        written |= effect.writes;
        if (calls && inst.GetOpcode() == IR::Opcode::PushRSB && LiveAt(IR::LocationDescriptor{inst.GetArg(0).GetU64()}, max_depth, looked_at, 0) != 0) {
            return true;
        }
    }
    if (written == all_flags) {
        return false;
    }
    u32 end_reads = 0;
    size_t next_count = 0;
    std::array<IR::LocationDescriptor, 3> next{nowhere, nowhere, nowhere};
    EndOf(block.GetTerminal(), true, end_reads, next, next_count);
    for (size_t i = 0; i < next_count; i++) {
        end_reads |= LiveAt(next[i], max_depth, looked_at, 0);
    }
    return (end_reads & ~written) != 0;
}

static u32 LiveAtTerminal(const IR::Block& block) {
    const auto terminal = block.GetTerminal();
    const auto* const branch = boost::get<IR::Term::If>(&terminal);
    return block.FlagsLiveBehind() | (branch ? FlagsOfCond(branch->if_) : 0);
}

bool FlagsNeededFrom(const IR::Block& block, const IR::Inst* inst) {
    u32 undecided = all_flags;
    for (auto iter = IR::Block::const_iterator{*inst}; iter != block.end(); ++iter) {
        const Effect effect = EffectOf(*iter, block.FlagsEndAtCalls());
        if ((effect.reads & undecided) != 0) {
            return true;
        }
        undecided &= ~effect.writes;
        if (undecided == 0) {
            return false;
        }
    }
    return (LiveAtTerminal(block) & undecided) != 0;
}

// The branch at the end asks for Z, and nobody else for what its last writer does: CBZ or CBNZ on the value
static void BranchOnValue(IR::Block& block, u32 live_behind) {
    const IR::Term::Terminal terminal = block.GetTerminal();
    const auto* const branch = boost::get<IR::Term::If>(&terminal);
    if (!branch || (branch->if_ != IR::Cond::EQ && branch->if_ != IR::Cond::NE)) {
        return;
    }
    for (auto iter = block.end(); iter != block.begin();) {
        --iter;
        IR::Inst& inst = *iter;
        const Effect effect = EffectOf(inst, block.FlagsEndAtCalls());
        if (inst.GetOpcode() == IR::Opcode::A32SetCheckBit || effect.reads != 0) {
            return;
        }
        if ((effect.writes & flag_z) == 0) {
            if (effect.writes != 0) {
                return;
            }
            continue;
        }
        if ((inst.GetOpcode() != IR::Opcode::A32SetCpsrNZ && inst.GetOpcode() != IR::Opcode::A32SetCpsrNZCV) || (live_behind & effect.writes) != 0 || inst.GetArg(0).IsImmediate()) {
            return;
        }
        const IR::Inst* const flags = inst.GetArg(0).GetInstRecursive();
        IR::Value value;
        if (flags->GetOpcode() == IR::Opcode::GetNZFromOp && flags->GetArg(0).GetType() == IR::Type::U32) {
            value = flags->GetArg(0);
        } else if (flags->GetOpcode() == IR::Opcode::GetNZCVFromOp && !flags->GetArg(0).IsImmediate()) {
            // CMP Rn, #0
            const IR::Inst* const compare = flags->GetArg(0).GetInstRecursive();
            if (compare->GetOpcode() != IR::Opcode::Sub32 || !compare->GetArg(1).IsZero() || !compare->GetArg(2).IsImmediate() || !compare->GetArg(2).GetU1()) {
                return;
            }
            value = compare->GetArg(0);
        }
        if (value.IsEmpty() || value.IsImmediate()) {
            return;
        }
        inst.Invalidate();
        const auto is_zero = block.PrependNewInst(block.end(), IR::Opcode::IsZero32, {value});
        block.PrependNewInst(block.end(), IR::Opcode::A32SetCheckBit, {IR::Value{&*is_zero}});
        block.ReplaceTerminal(branch->if_ == IR::Cond::EQ ? IR::Term::CheckBit{branch->then_, branch->else_} : IR::Term::CheckBit{branch->else_, branch->then_});
        return;
    }
}

void RemoveUnusedFlagWrites(IR::Block& block, u32 live_behind) {
    block.SetFlagsLiveBehind(live_behind);
    u32 live = LiveAtTerminal(block);

    for (auto iter = block.end(); iter != block.begin();) {
        --iter;
        IR::Inst& inst = *iter;
        const Effect effect = EffectOf(inst, block.FlagsEndAtCalls());
        switch (inst.GetOpcode()) {
        case IR::Opcode::A32SetCpsrNZCV:
        case IR::Opcode::A32SetCpsrNZCVRaw:
            if (live == 0) {
                inst.Invalidate();
            }
            break;
        case IR::Opcode::A32SetCpsrNZ:
        case IR::Opcode::A32SetCpsrNZC:
            if ((live & effect.writes) == 0) {
                inst.Invalidate();
            } else if ((live & ~(flag_n | flag_z)) == 0 && !inst.GetArg(0).IsImmediate()) {
                // No need to keep the others
                const IR::Value nz = inst.GetArg(0);
                block.PrependNewInst(iter, IR::Opcode::A32SetCpsrNZCV, {nz});
                inst.Invalidate();
                --iter;
            }
            break;
        default:
            break;
        }
        live = (live & ~effect.writes) | effect.reads;
    }
    if (!A32::LocationDescriptor{block.Location()}.SingleStepping()) {
        BranchOnValue(block, live_behind);
    }
}

}  // namespace Dynarmic::Backend::Arm64
