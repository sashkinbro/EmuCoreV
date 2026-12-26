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
constexpr u32 cpsr_flags = 0xF000'0000;
// The flags of VCMP in the FPSCR, all four together: as VMRS APSR_nzcv wants them, and as a reader of the whole register sees them. (These bits are
// others in the CPSR, but nobody asks here for those.)
constexpr u32 flag_compared = 0x0800'0000;
constexpr u32 flag_fpscr = 0x0400'0000;
constexpr u32 fpscr_flags = flag_compared | flag_fpscr;
constexpr u32 all_flags = cpsr_flags | fpscr_flags;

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
    u32 may_write = 0;  // besides `writes`: the old value may stay
};

// Instructions like ANDS r0, r1, #4 leave the carry as it is, and so does a shift by a register that holds zero. The translation says that by
// reading it and writing it back. That is no use of its value: it matters only if somebody reads the carry afterwards.
bool IsShiftWithCarry(const IR::Inst& inst) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::LogicalShiftLeft32:
    case IR::Opcode::LogicalShiftRight32:
    case IR::Opcode::ArithmeticShiftRight32:
    case IR::Opcode::RotateRight32:
        return true;
    default:
        return false;
    }
}

bool MayBeOldCarry(const IR::Value& carry) {
    if (carry.IsImmediate()) {
        return false;
    }
    const IR::Inst& inst = *carry.GetInstRecursive();
    if (inst.GetOpcode() == IR::Opcode::GetCarryFromOp && !inst.GetArg(0).IsImmediate()) {
        const IR::Inst& shift = *inst.GetArg(0).GetInstRecursive();
        return IsShiftWithCarry(shift) && MayBeOldCarry(shift.GetArg(2));
    }
    return inst.GetOpcode() == IR::Opcode::A32GetCFlag;
}

// The value goes nowhere but back into the carry
bool IsOnlyCarry(const IR::Inst& value) {
    size_t uses = value.UseCount();
    for (auto iter = IR::Block::const_iterator{value}; uses != 0;) {
        ++iter;
        for (size_t i = 0; i < iter->NumArgs(); i++) {
            const IR::Value arg = iter->GetArg(i);
            if (arg.IsImmediate() || arg.GetInst() != &value) {
                continue;
            }
            uses--;
            if (iter->GetOpcode() == IR::Opcode::A32SetCpsrNZC && i == 1) {
                continue;
            }
            if (iter->GetOpcode() == IR::Opcode::Identity) {
                if (!IsOnlyCarry(*iter)) {
                    return false;
                }
                continue;
            }
            if (!IsShiftWithCarry(*iter) || i != 2) {
                return false;
            }
            const IR::Inst* const carry_out = const_cast<IR::Inst&>(*iter).GetAssociatedPseudoOperation(IR::Opcode::GetCarryFromOp);
            if (carry_out && !IsOnlyCarry(*carry_out)) {
                return false;
            }
        }
    }
    return true;
}

Effect EffectOf(const IR::Inst& inst, bool end_at_calls) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::A32SetCpsrNZCV:
    case IR::Opcode::A32SetCpsrNZCVRaw:
    case IR::Opcode::A32SetCpsrNZCVQ:
    case IR::Opcode::A32SetCpsr:
        return {0, cpsr_flags};
    case IR::Opcode::A32SetFpscrNZCV:
    case IR::Opcode::A32SetFpscr:
        return {0, fpscr_flags};
    case IR::Opcode::A32GetFpscrNZCV:
        return {flag_compared, 0};
    case IR::Opcode::A32GetFpscr:
        return {flag_fpscr, 0};
    case IR::Opcode::A32SetCpsrNZ:
        return {0, flag_n | flag_z};
    case IR::Opcode::A32SetCpsrNZC:
        return MayBeOldCarry(inst.GetArg(1)) ? Effect{0, flag_n | flag_z, flag_c} : Effect{0, flag_n | flag_z | flag_c};
    case IR::Opcode::A32GetCFlag:
        return {IsOnlyCarry(inst) ? 0 : flag_c, 0};
    case IR::Opcode::ConditionalSelect32:
    case IR::Opcode::ConditionalSelect64:
    case IR::Opcode::ConditionalSelectNZCV:
        return {FlagsOfCond(inst.GetArg(0).GetCond()), 0};
    case IR::Opcode::A32GetCpsr:
        return {cpsr_flags, 0};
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

static std::optional<IR::LocationDescriptor> BehindCall(const IR::Block& block) {
    for (const IR::Inst& inst : block) {
        if (inst.GetOpcode() == IR::Opcode::PushRSB) {
            return IR::LocationDescriptor{inst.GetArg(0).GetU64()};
        }
    }
    return std::nullopt;
}

// PopRSBHint stands for a return if the block has not just called something itself
bool GuestFlagUse::EndOfFunction(const IR::Block& block) const {
    return end_with_functions && !BehindCall(block) && !boost::icl::contains(keep_flags, A32::LocationDescriptor{block.EndLocation()}.PC() - 1);
}

bool GuestFlagUse::CallsSomebody(const IR::Block& block) const {
    const IR::Term::Terminal& terminal = block.GetTerminal();
    return end_with_functions && boost::get<IR::Term::FastDispatchHint>(&terminal) && BehindCall(block);
}

bool GuestFlagUse::ReturnsFlags(const IR::Block& block) const {
    if (!end_with_functions || BehindCall(block) || EndOfFunction(block)) {
        return false;
    }
    IR::Term::Terminal terminal = block.GetTerminal();
    if (const auto* const halt = boost::get<IR::Term::CheckHalt>(&terminal)) {
        terminal = IR::Term::Terminal{halt->else_};
    }
    return boost::get<IR::Term::PopRSBHint>(&terminal) != nullptr;
}

GuestFlagUse::Summary GuestFlagUse::Get(IR::LocationDescriptor location) {
    if (const Summary* const found = Find(location)) {
        return *found;
    }

    const IR::Block* const translated = translate(location);
    if (!translated) {
        // Not remembered: code may appear there without any invalidation
        const u32 pc = A32::LocationDescriptor{location}.PC();
        return {all_flags, 0, pc, pc, 0, std::nullopt, all_flags, {nowhere, nowhere, nowhere}, {}};
    }
    return Summarize(*translated);
}

const GuestFlagUse::Summary& GuestFlagUse::Summarize(const IR::Block& block) {
    const IR::LocationDescriptor location = block.Location();
    Summary summary{0, 0, A32::LocationDescriptor{location}.PC(), A32::LocationDescriptor{block.EndLocation()}.PC(), 0, BehindCall(block), 0, {nowhere, nowhere, nowhere}, block.OtherCode()};
    for (const IR::Inst& inst : block) {
        const Effect effect = EffectOf(inst, end_with_functions);
        if (inst.GetOpcode() == IR::Opcode::A32ExceptionRaised || inst.GetOpcode() == IR::Opcode::Breakpoint) {
            // An exception handler might look at them, but that nobody asks for them on purpose is as sure
            summary.unknown |= effect.reads & ~summary.writes & ~summary.reads;
        }
        summary.reads |= effect.reads & ~summary.writes;
        summary.writes |= effect.writes;
    }
    u32 end_reads = 0;
    const bool known = CallsSomebody(block) || EndOf(block.GetTerminal(), EndOfFunction(block), end_reads, summary.next, summary.next_count);
    if (!known) {
        summary.unknown |= ReturnsFlags(block) ? 0 : all_flags & ~end_reads & ~summary.reads & ~summary.writes;
        end_reads = all_flags;
        summary.next_count = 0;
    }
    summary.reads |= end_reads & ~summary.writes;
    if (block.GetCondition() != IR::Cond::AL) {
        summary.reads |= FlagsOfCond(block.GetCondition());
        summary.writes = 0;
        const auto end = summary.next.begin() + summary.next_count;
        if (known && std::find(summary.next.begin(), end, block.ConditionFailedLocation()) == end) {
            summary.next[summary.next_count++] = block.ConditionFailedLocation();
        }
    }
    Seen& entry = SeenAt(location);
    entry.when = now;
    entry.location = location;
    entry.summary = std::move(summary);
    return entry.summary;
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
    if (!CallsSomebody(block) && !EndOf(block.GetTerminal(), EndOfFunction(block), end_reads, next, next_count)) {
        return all_flags;
    }
    u32 live = 0;
    for (size_t i = 0; i < next_count && live != all_flags; i++) {
        live |= LiveAt(next[i], max_depth, looked_at);
    }
    return live;
}

GuestFlagUse::ReadsBehind GuestFlagUse::ReadsFlagsBehindCall(const IR::Block& block, LookedAt& looked_at) {
    const IR::Term::Terminal& terminal = block.GetTerminal();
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
        if ((effect.reads & ~written & ~flag_fpscr) != 0) {
            return ReadsBehind::SupervisorCall;
        }
        written |= effect.writes;
        if (calls && inst.GetOpcode() == IR::Opcode::PushRSB && (LiveAt(IR::LocationDescriptor{inst.GetArg(0).GetU64()}, max_depth, looked_at, 0) & ~flag_fpscr) != 0) {
            return boost::get<IR::Term::LinkBlock>(&terminal) ? ReadsBehind::Callee : ReadsBehind::SomeCallee;
        }
    }
    if (written == all_flags) {
        return ReadsBehind::Nothing;
    }
    u32 end_reads = 0;
    size_t next_count = 0;
    std::array<IR::LocationDescriptor, 3> next{nowhere, nowhere, nowhere};
    EndOf(block.GetTerminal(), EndOfFunction(block), end_reads, next, next_count);
    if (ReturnsFlags(block)) {
        end_reads = all_flags;
    }
    for (size_t i = 0; i < next_count; i++) {
        end_reads |= LiveAt(next[i], max_depth, looked_at, 0);
    }
    // (whoever reads the whole FPSCR wants the mode or the exceptions)
    return (end_reads & ~written & ~flag_fpscr) != 0 ? ReadsBehind::SupervisorCall : ReadsBehind::Nothing;
}

boost::icl::interval_set<u32> GuestFlagUse::KeepFlagsOf(const IR::Block& call) {
    // More than functions have as a rule. Where the way through one is lost (a jump table) the code right behind its start counts as part of it.
    constexpr size_t max_blocks = 256;
    constexpr u32 size_if_unknown = 4096;

    const IR::Term::Terminal& terminal = call.GetTerminal();
    const IR::LocationDescriptor function = boost::get<IR::Term::LinkBlock>(terminal).next;
    boost::icl::interval_set<u32> code;
    const auto add = [&](u32 begin, u32 end) {
        if (begin < end) {
            code += boost::icl::discrete_interval<u32>::right_open(begin, end);
        }
    };

    std::vector<IR::LocationDescriptor> found{function};
    bool lost = false;
    for (size_t i = 0; i < found.size() && i < max_blocks; i++) {
        const Summary summary = Get(found[i]);
        add(summary.begin, summary.end);
        for (const auto& [begin, end] : summary.other_code) {
            add(begin, end);
        }
        const auto go_to = [&](IR::LocationDescriptor next) {
            if (std::find(found.begin(), found.end(), next) == found.end()) {
                found.push_back(next);
            }
        };
        if (summary.behind_call) {
            go_to(*summary.behind_call);
            continue;
        }
        for (size_t k = 0; k < summary.next_count; k++) {
            go_to(summary.next[k]);
        }
        lost |= summary.next_count == 0 && summary.unknown != 0;
    }
    if (lost || found.size() > max_blocks) {
        const u32 begin = A32::LocationDescriptor{function}.PC();
        add(begin, begin + size_if_unknown);
    }

    code -= keep_flags;
    keep_flags += code;
    return code;
}

static u32 LiveAtTerminal(const IR::Block& block) {
    const auto& terminal = block.GetTerminal();
    const auto* const branch = boost::get<IR::Term::If>(&terminal);
    return block.FlagsLiveBehind() | (branch ? FlagsOfCond(branch->if_) : 0);
}

bool FlagsNeededFrom(const IR::Block& block, const IR::Inst* inst) {
    u32 undecided = cpsr_flags;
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
        if (inst.GetOpcode() == IR::Opcode::A32SetCheckBit || (effect.reads & cpsr_flags) != 0) {
            return;
        }
        if ((effect.writes & flag_z) == 0) {
            if ((effect.writes & cpsr_flags) != 0) {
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
        case IR::Opcode::A32SetFpscrNZCV:
            if ((live & effect.writes) == 0) {
                inst.Invalidate();
            }
            break;
        case IR::Opcode::A32SetCpsrNZ:
        case IR::Opcode::A32SetCpsrNZC:
            if ((live & (effect.writes | effect.may_write)) == 0) {
                inst.Invalidate();
            } else if ((live & cpsr_flags & ~(flag_n | flag_z)) == 0 && !inst.GetArg(0).IsImmediate()) {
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
