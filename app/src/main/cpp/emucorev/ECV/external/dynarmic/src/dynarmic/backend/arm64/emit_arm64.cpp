/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include "dynarmic/backend/arm64/emit_arm64.h"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

#include <oaknut/oaknut.hpp>

#include "dynarmic/backend/arm64/abi.h"
#include "dynarmic/backend/arm64/emit_arm64_memory.h"
#include "dynarmic/backend/arm64/emit_context.h"
#include "dynarmic/backend/arm64/fastmem.h"
#include "dynarmic/backend/arm64/fpsr_manager.h"
#include "dynarmic/backend/arm64/guest_flag_use.h"
#include "dynarmic/backend/arm64/guest_registers.h"
#include "dynarmic/backend/arm64/reg_alloc.h"
#include "dynarmic/backend/arm64/verbose_debugging_output.h"
#include "dynarmic/frontend/A32/a32_types.h"
#include "dynarmic/ir/acc_type.h"
#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/host_vector.h"
#include "dynarmic/ir/microinstruction.h"
#include "dynarmic/ir/opcodes.h"

#if ECV_ORACLE
namespace Dynarmic {
std::uint32_t lab_off = 0;
}  // namespace Dynarmic
#endif

namespace Dynarmic::Backend::Arm64 {

using namespace oaknut::util;

template<>
void EmitIR<IR::Opcode::Void>(oaknut::CodeGenerator&, EmitContext&, IR::Inst*) {}

template<>
void EmitIR<IR::Opcode::Identity>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    if (ctx.guest_pointers.IsPointer(inst)) {
        auto Wguest = ctx.reg_alloc.ReadW(args[0]);
        auto Xpointer = ctx.reg_alloc.WriteX(inst);
        RegAlloc::Realize(Wguest, Xpointer);
        code.ADD(Xpointer, Xfastmem, Wguest, UXTW);
        return;
    }

    ctx.reg_alloc.DefineAsExisting(inst, args[0]);
}

template<>
void EmitIR<IR::Opcode::Breakpoint>(oaknut::CodeGenerator& code, EmitContext&, IR::Inst*) {
    code.BRK(0);
}

template<>
void EmitIR<IR::Opcode::CallHostFunction>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);

    ctx.reg_alloc.PrepareForCall(args[1], args[2], args[3]);
    code.MOV(Xscratch0, args[0].GetImmediateU64());
    EmitStoreGuestRegisters(code);
    code.BLR(Xscratch0);
    EmitReloadGuestRegisters(code);
}

template<>
void EmitIR<IR::Opcode::PushRSB>(oaknut::CodeGenerator&, EmitContext& ctx, IR::Inst* inst) {
    if (!ctx.conf.UseReturnStack()) {
        return;
    }

    auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ASSERT(args[0].IsImmediate());
    ctx.call_returns_to = IR::LocationDescriptor{args[0].GetImmediateU64()};
}

template<>
void EmitIR<IR::Opcode::GetCarryFromOp>(oaknut::CodeGenerator&, EmitContext& ctx, IR::Inst* inst) {
    [[maybe_unused]] auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ASSERT(ctx.reg_alloc.WasValueDefined(inst));
}

template<>
void EmitIR<IR::Opcode::GetOverflowFromOp>(oaknut::CodeGenerator&, EmitContext& ctx, IR::Inst* inst) {
    [[maybe_unused]] auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ASSERT(ctx.OverflowToQ(inst) || ctx.reg_alloc.WasValueDefined(inst));
}

template<>
void EmitIR<IR::Opcode::GetGEFromOp>(oaknut::CodeGenerator&, EmitContext& ctx, IR::Inst* inst) {
    [[maybe_unused]] auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ASSERT(ctx.reg_alloc.WasValueDefined(inst));
}

template<>
void EmitIR<IR::Opcode::GetNZCVFromOp>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);

    if (ctx.reg_alloc.WasValueDefined(inst)) {
        return;
    }

    switch (args[0].GetType()) {
    case IR::Type::U32: {
        auto Wvalue = ctx.reg_alloc.ReadW(args[0]);
        auto flags = ctx.reg_alloc.WriteFlags(inst);
        RegAlloc::Realize(Wvalue, flags);

        code.TST(*Wvalue, Wvalue);
        break;
    }
    case IR::Type::U64: {
        auto Xvalue = ctx.reg_alloc.ReadX(args[0]);
        auto flags = ctx.reg_alloc.WriteFlags(inst);
        RegAlloc::Realize(Xvalue, flags);

        code.TST(*Xvalue, Xvalue);
        break;
    }
    default:
        ASSERT_FALSE("Invalid type for GetNZCVFromOp");
        break;
    }
}

template<>
void EmitIR<IR::Opcode::GetNZFromOp>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);

    if (ctx.reg_alloc.WasValueDefined(inst)) {
        return;
    }

    switch (args[0].GetType()) {
    case IR::Type::U32: {
        auto Wvalue = ctx.reg_alloc.ReadW(args[0]);
        auto flags = ctx.reg_alloc.WriteFlags(inst);
        RegAlloc::Realize(Wvalue, flags);

        code.TST(*Wvalue, *Wvalue);
        break;
    }
    case IR::Type::U64: {
        auto Xvalue = ctx.reg_alloc.ReadX(args[0]);
        auto flags = ctx.reg_alloc.WriteFlags(inst);
        RegAlloc::Realize(Xvalue, flags);

        code.TST(*Xvalue, *Xvalue);
        break;
    }
    default:
        ASSERT_FALSE("Invalid type for GetNZFromOp");
        break;
    }
}

template<>
void EmitIR<IR::Opcode::GetUpperFromOp>(oaknut::CodeGenerator&, EmitContext& ctx, IR::Inst* inst) {
    [[maybe_unused]] auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ASSERT(ctx.reg_alloc.WasValueDefined(inst));
}

template<>
void EmitIR<IR::Opcode::GetLowerFromOp>(oaknut::CodeGenerator&, EmitContext& ctx, IR::Inst* inst) {
    [[maybe_unused]] auto args = ctx.reg_alloc.GetArgumentInfo(inst);
    ASSERT(ctx.reg_alloc.WasValueDefined(inst));
}

bool OnlyCarriesIn(const EmitContext& ctx, const IR::Inst* value) {
    return std::all_of(std::next(IR::Block::const_iterator{*value}), ctx.block.cend(), [&](const IR::Inst& inst) {
        const bool adds = inst.GetOpcode() == IR::Opcode::Add32 || inst.GetOpcode() == IR::Opcode::Sub32;
        for (size_t i = 0; i < inst.NumArgs(); i++) {
            if (const IR::Value arg = inst.GetArg(i); !arg.IsImmediate() && arg.GetInst() == value && !(adds && i == 2)) {
                return false;
            }
        }
        return true;
    });
}

template<>
void EmitIR<IR::Opcode::GetCFlagFromNZCV>(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);

    if (!args[0].IsImmediate() && OnlyCarriesIn(ctx, inst)) {
        ctx.reg_alloc.DefineAsExisting(inst, args[0]);
        return;
    }

    auto Wc = ctx.reg_alloc.WriteW(inst);
    auto Wnzcv = ctx.reg_alloc.ReadW(args[0]);
    RegAlloc::Realize(Wc, Wnzcv);

    code.AND(Wc, Wnzcv, 1 << 29);
}

template<>
void EmitIR<IR::Opcode::NZCVFromPackedFlags>(oaknut::CodeGenerator&, EmitContext& ctx, IR::Inst* inst) {
    auto args = ctx.reg_alloc.GetArgumentInfo(inst);

    ctx.reg_alloc.DefineAsExisting(inst, args[0]);
}

static void EmitAddCycles(oaknut::CodeGenerator& code, EmitContext& ctx, size_t cycles_to_add) {
    if (!ctx.conf.enable_cycle_counting) {
        return;
    }
    if (cycles_to_add == 0) {
        return;
    }

    if (oaknut::AddSubImm::is_valid(cycles_to_add)) {
        code.SUB(Xticks, Xticks, cycles_to_add);
    } else {
        code.MOV(Xscratch1, cycles_to_add);
        code.SUB(Xticks, Xticks, Xscratch1);
    }
}


// Each lane of the result comes from the same lane of the operands, and there is a form for the lower half
static bool HasLowerForm(IR::Opcode opcode) {
    switch (opcode) {
    case IR::Opcode::FPVectorAbs32:
    case IR::Opcode::FPVectorAdd32:
    case IR::Opcode::FPVectorEqual32:
    case IR::Opcode::FPVectorGreater32:
    case IR::Opcode::FPVectorGreaterEqual32:
    case IR::Opcode::FPVectorMax32:
    case IR::Opcode::FPVectorMin32:
    case IR::Opcode::FPVectorMul32:
    case IR::Opcode::FPVectorNeg32:
    case IR::Opcode::FPVectorRecipEstimate32:
    case IR::Opcode::FPVectorRecipStepFused32:
    case IR::Opcode::FPVectorRSqrtEstimate32:
    case IR::Opcode::FPVectorRSqrtStepFused32:
    case IR::Opcode::FPVectorSub32:
        return true;
    default:
        return false;
    }
}

// The same without that form. What the upper lanes of the operands are changes nothing but the upper lanes of the result.
static bool WorksLaneByLane(IR::Opcode opcode) {
    switch (opcode) {
    case IR::Opcode::VectorAdd8:
    case IR::Opcode::VectorAdd16:
    case IR::Opcode::VectorAdd32:
    case IR::Opcode::VectorAdd64:
    case IR::Opcode::VectorSub8:
    case IR::Opcode::VectorSub16:
    case IR::Opcode::VectorSub32:
    case IR::Opcode::VectorSub64:
    case IR::Opcode::VectorMultiply8:
    case IR::Opcode::VectorMultiply16:
    case IR::Opcode::VectorMultiply32:
    case IR::Opcode::VectorAnd:
    case IR::Opcode::VectorAndNot:
    case IR::Opcode::VectorOr:
    case IR::Opcode::VectorEor:
    case IR::Opcode::VectorNot:
    case IR::Opcode::VectorBitSelect:
    case IR::Opcode::VectorShiftLeftInsert:
    case IR::Opcode::VectorShiftRightInsert:
    case IR::Opcode::VectorEqual8:
    case IR::Opcode::VectorEqual16:
    case IR::Opcode::VectorEqual32:
    case IR::Opcode::VectorGreaterS8:
    case IR::Opcode::VectorGreaterS16:
    case IR::Opcode::VectorGreaterS32:
    case IR::Opcode::VectorLogicalShiftLeft8:
    case IR::Opcode::VectorLogicalShiftLeft16:
    case IR::Opcode::VectorLogicalShiftLeft32:
    case IR::Opcode::VectorLogicalShiftLeft64:
    case IR::Opcode::VectorLogicalShiftRight8:
    case IR::Opcode::VectorLogicalShiftRight16:
    case IR::Opcode::VectorLogicalShiftRight32:
    case IR::Opcode::VectorLogicalShiftRight64:
        return true;
    default:
        return HasLowerForm(opcode);
    }
}

bool EmitContext::EmitsLowerForm(const IR::Inst* inst) const {
    const IR::Opcode opcode = inst->GetOpcode();
    return (HasLowerForm(opcode) || opcode == IR::Opcode::FPVectorMulElement32 || opcode == IR::Opcode::VectorBroadcastElement32 || opcode == IR::Opcode::VectorBroadcast32) && OnlyLower(inst);
}

static void FindOnlyLower(EmitContext& ctx) {
    std::vector<std::pair<const IR::Inst*, size_t>> lower_uses;
    for (auto iter = ctx.block.rbegin(); iter != ctx.block.rend(); ++iter) {
        const IR::Inst& inst = *iter;
        const IR::Opcode opcode = inst.GetOpcode();
        const bool by_lane = WorksLaneByLane(opcode);
        // everything that uses it comes behind it
        const auto uses = std::find_if(lower_uses.begin(), lower_uses.end(), [&](const auto& entry) { return entry.first == &inst; });
        const bool only_lower = uses != lower_uses.end() && uses->second == inst.UseCount();
        if (only_lower) {
            ctx.only_lower.push_back(&inst);
        }
        for (size_t i = 0; i < inst.NumArgs(); i++) {
            const IR::Value arg = inst.GetArg(i);
            if (arg.IsImmediate() || arg.GetType() != IR::Type::U128) {
                continue;
            }
            const bool reads_lower = [&] {
                switch (opcode) {
                case IR::Opcode::VectorZeroUpper:
                case IR::Opcode::VectorGetElement8:
                case IR::Opcode::VectorGetElement16:
                case IR::Opcode::VectorGetElement64:
                    return opcode == IR::Opcode::VectorZeroUpper || inst.GetArg(1).GetU8() < (opcode == IR::Opcode::VectorGetElement8 ? 8 : opcode == IR::Opcode::VectorGetElement16 ? 4 : 1);
                case IR::Opcode::VectorInterleaveLower64:
                case IR::Opcode::FPVectorPairedAddLower32:
                case IR::Opcode::VectorExtractLower:
                    return true;
                case IR::Opcode::A32SetVector:
                    return A32::IsDoubleExtReg(inst.GetArg(0).GetA32ExtRegRef());
                case IR::Opcode::HostVector1:
                case IR::Opcode::HostVector2:
                case IR::Opcode::HostVector3:
                    return (inst.GetArg(inst.NumArgs() - 1).GetU64() & IR::HostVector::ReadsLower(i)) != 0;
                case IR::Opcode::FPMulElement32:
                    return inst.GetArg(2).GetU8() < 2;
                case IR::Opcode::FPVectorMulElement32:
                    return i == 0 ? only_lower : inst.GetArg(2).GetU8() < 2;
                case IR::Opcode::VectorBroadcastElement32:
                case IR::Opcode::VectorGetElement32:
                    return inst.GetArg(1).GetU8() < 2;
                default:
                    return by_lane && only_lower;
                }
            }();
            if (!reads_lower) {
                continue;
            }
            const auto entry = std::find_if(lower_uses.begin(), lower_uses.end(), [&](const auto& e) { return e.first == arg.GetInst(); });
            if (entry == lower_uses.end()) {
                lower_uses.emplace_back(arg.GetInst(), 1);
            } else {
                entry->second++;
            }
        }
    }
}

static void FindStoredValues(EmitContext& ctx) {
    std::vector<std::pair<const IR::Inst*, size_t>> stored, to_extended, to_guest, to_memory;
    const auto is_fp = [](const IR::Inst& inst) { return IR::GetNameOf(inst.GetOpcode()).starts_with("FP"); };
    const auto count = [](auto& list, const IR::Value& value) {
        if (value.IsImmediate()) {
            return;
        }
        const IR::Inst* const inst = value.GetInst();
        const auto iter = std::find_if(list.begin(), list.end(), [&](const auto& entry) { return entry.first == inst; });
        if (iter == list.end()) {
            list.emplace_back(inst, 1);
        } else {
            iter->second++;
        }
    };
    for (const IR::Inst& inst : ctx.block) {
        switch (inst.GetOpcode()) {
        case IR::Opcode::A32WriteMemory8:
        case IR::Opcode::A32WriteMemory16:
            count(stored, inst.GetArg(2));
            break;
        case IR::Opcode::A32SetExtendedRegister32:
        case IR::Opcode::A32SetExtendedRegister64:
            count(to_extended, inst.GetArg(1));
            break;
        case IR::Opcode::A32WriteMemory32:
        case IR::Opcode::A32WriteMemory64:
            count(to_memory, inst.GetArg(2));
            break;
        case IR::Opcode::ZeroExtendLongToQuad:
        case IR::Opcode::VectorBroadcast32:
        case IR::Opcode::VectorBroadcast64:
        case IR::Opcode::VectorBroadcastLower32:
            count(to_extended, inst.GetArg(0));
            break;
        case IR::Opcode::VectorSetElement32:
        case IR::Opcode::VectorSetElement64:
            count(to_extended, inst.GetArg(2));
            break;
        case IR::Opcode::VectorFromHalves:
            count(to_extended, inst.GetArg(0));
            count(to_extended, inst.GetArg(1));
            break;
        case IR::Opcode::A32SetRegister:
            count(to_guest, inst.GetArg(1));
            break;
        default:
            if (is_fp(inst)) {
                for (size_t i = 0; i < inst.NumArgs(); i++) {
                    if (const IR::Value arg = inst.GetArg(i); arg.GetType() == IR::Type::U32 || arg.GetType() == IR::Type::U64) {
                        count(to_extended, arg);
                    }
                }
            }
            break;
        }
    }
    for (const auto& [inst, uses] : stored) {
        if (uses == inst->UseCount()) {
            ctx.only_stored.push_back(inst);
        }
    }
    for (const auto& [inst, uses] : to_guest) {
        if (uses == inst->UseCount()) {
            ctx.only_to_guest_registers.push_back(inst);
        }
    }
    for (const auto& [inst, uses] : to_extended) {
        const auto also_stored = std::find_if(to_memory.begin(), to_memory.end(), [inst = inst](const auto& entry) { return entry.first == inst; });
        if (uses + (also_stored == to_memory.end() ? 0 : also_stored->second) == inst->UseCount()) {
            ctx.only_to_extended_registers.push_back(inst);
        }
    }
}

static void FindSignedReadsAndStickyOverflows(EmitContext& ctx) {
    for (const IR::Inst& inst : ctx.block) {
        const IR::Opcode opcode = inst.GetOpcode();
        if (opcode == IR::Opcode::A32OrQFlag && !inst.GetArg(0).IsImmediate()) {
            const IR::Inst* const overflow = inst.GetArg(0).GetInst();
            if (overflow->GetOpcode() == IR::Opcode::GetOverflowFromOp && overflow->UseCount() == 1) {
                ctx.overflows_to_q.push_back(overflow);
            }
            continue;
        }
        const bool byte = opcode == IR::Opcode::SignExtendByteToWord;
        if ((!byte && opcode != IR::Opcode::SignExtendHalfToWord) || inst.GetArg(0).IsImmediate() || !ctx.conf.PlainFastmem() || !ctx.fastmem.SupportsFastmem()) {
            continue;
        }
        const IR::Inst* const read = inst.GetArg(0).GetInst();
        if (read->GetOpcode() == (byte ? IR::Opcode::A32ReadMemory8 : IR::Opcode::A32ReadMemory16) && read->UseCount() == 1 && read->GetArg(2).GetAccType() == IR::AccType::NORMAL
            && ctx.fastmem.ShouldFastmem(std::make_tuple(ctx.block.Location(), read->GetName()))) {
            ctx.signed_reads.push_back(read);
        }
    }
}

// The code of these reads all operands before it writes the result
static bool MayReuseOperand(const IR::Inst* inst, bool has_carry, bool imm_shift) {
    switch (inst->GetOpcode()) {
    case IR::Opcode::LeastSignificantWord:
    case IR::Opcode::LeastSignificantHalf:
    case IR::Opcode::LeastSignificantByte:
    case IR::Opcode::MostSignificantBit:
    case IR::Opcode::IsZero32:
    case IR::Opcode::ConditionalSelect32:
    case IR::Opcode::LogicalShiftLeftMasked32:
    case IR::Opcode::LogicalShiftRightMasked32:
    case IR::Opcode::ArithmeticShiftRightMasked32:
    case IR::Opcode::RotateRightMasked32:
    case IR::Opcode::Add32:
    case IR::Opcode::Sub32:
    case IR::Opcode::Mul32:
    case IR::Opcode::MultiplyAdd32:
    case IR::Opcode::MultiplySubtract32:
    case IR::Opcode::SignedSaturation:
    case IR::Opcode::UnsignedSaturation:
    case IR::Opcode::UnsignedDiv32:
    case IR::Opcode::SignedDiv32:
    case IR::Opcode::And32:
    case IR::Opcode::AndNot32:
    case IR::Opcode::Eor32:
    case IR::Opcode::Or32:
    case IR::Opcode::Not32:
    case IR::Opcode::SignExtendByteToWord:
    case IR::Opcode::SignExtendHalfToWord:
    case IR::Opcode::ByteReverseWord:
    case IR::Opcode::ByteReverseHalf:
    case IR::Opcode::CountLeadingZeros32:
    case IR::Opcode::ExtractRegister32:
    case IR::Opcode::ReplicateBit32:
    case IR::Opcode::MaxSigned32:
    case IR::Opcode::MaxUnsigned32:
    case IR::Opcode::MinSigned32:
    case IR::Opcode::MinUnsigned32:
    case IR::Opcode::A32ReadMemory8:
    case IR::Opcode::A32ReadMemory16:
    case IR::Opcode::A32ReadMemory32:
        return true;
    case IR::Opcode::LogicalShiftLeft32:
    case IR::Opcode::LogicalShiftRight32:
    case IR::Opcode::ArithmeticShiftRight32:
        return !has_carry || imm_shift;
    case IR::Opcode::MostSignificantWord:
    case IR::Opcode::RotateRight32:
    case IR::Opcode::RotateRightExtended:
        return !has_carry;
    default:
        return false;
    }
}

struct ResultHint {
    const IR::Inst* inst;
    int host_reg;
};

// Which results can be computed right in the host register of the guest register they go to. Last instruction of the block first.
static std::vector<ResultHint> FindResultHints(const EmitContext& ctx) {
    IR::Block& block = ctx.block;
    std::vector<ResultHint> hints;
    std::array<const IR::Inst*, guest_register_count> next_value{};  // what the next instruction to touch the register puts there

    for (auto iter = block.rbegin(); iter != block.rend(); ++iter) {
        const IR::Inst& inst = *iter;
        const auto defines = std::find(next_value.begin(), next_value.end(), &inst);

        switch (inst.GetOpcode()) {
        case IR::Opcode::SignExtendByteToWord:
        case IR::Opcode::SignExtendHalfToWord:
            if (inst.GetArg(0).IsImmediate() || !ctx.SignedRead(inst.GetArg(0).GetInst())) {
                break;
            }
            [[fallthrough]];
        case IR::Opcode::Identity:
        case IR::Opcode::ZeroExtendByteToWord:
        case IR::Opcode::ZeroExtendHalfToWord:
            // the same host register serves argument and result
            if (defines != next_value.end() && !inst.GetArg(0).IsImmediate()) {
                *defines = inst.GetArg(0).GetInst();
            }
            continue;
        case IR::Opcode::A32GetRegister:
            next_value[static_cast<size_t>(inst.GetArg(0).GetA32RegRef())] = nullptr;
            continue;
        case IR::Opcode::A32SetRegister:
            if (const auto reg = static_cast<size_t>(inst.GetArg(0).GetA32RegRef()); reg < guest_register_count) {
                next_value[reg] = inst.GetArg(1).IsImmediate() ? nullptr : inst.GetArg(1).GetInst();
            }
            continue;
        case IR::Opcode::A32CallSupervisor:
        case IR::Opcode::A32ExceptionRaised:
        case IR::Opcode::A32InstructionSynchronizationBarrier:
        case IR::Opcode::CallHostFunction:
            next_value.fill(nullptr);
            continue;
        default:
            break;
        }
        if (defines != next_value.end()) {
            hints.push_back({&inst, HostRegisterOfGuest(defines - next_value.begin())});
        }
    }
    return hints;
}

// The same for the vectors: which results go as a whole to Q0-Q15
static std::vector<ResultHint> FindVectorHints(IR::Block& block) {
    std::vector<ResultHint> hints;
    std::array<const IR::Inst*, guest_vector_count> next_value{};
    const auto quad = [](const IR::Inst& inst) {
        const A32::ExtReg reg = inst.GetArg(0).GetA32ExtRegRef();
        return A32::RegNumber(reg) / (A32::IsQuadExtReg(reg) ? 1 : A32::IsDoubleExtReg(reg) ? 2 : 4);
    };

    for (auto iter = block.rbegin(); iter != block.rend(); ++iter) {
        const IR::Inst& inst = *iter;
        switch (inst.GetOpcode()) {
        case IR::Opcode::A32SetVector:
            next_value[quad(inst)] = A32::IsQuadExtReg(inst.GetArg(0).GetA32ExtRegRef()) ? inst.GetArg(1).GetInst() : nullptr;
            continue;
        case IR::Opcode::A32GetVector:
        case IR::Opcode::A32GetExtendedRegister32:
        case IR::Opcode::A32GetExtendedRegister64:
        case IR::Opcode::A32SetExtendedRegister32:
        case IR::Opcode::A32SetExtendedRegister64:
        case IR::Opcode::A32SetLane32:
        case IR::Opcode::A32SetLane64:
            next_value[quad(inst)] = nullptr;
            continue;
        case IR::Opcode::A32CallSupervisor:
        case IR::Opcode::A32ExceptionRaised:
        case IR::Opcode::A32InstructionSynchronizationBarrier:
        case IR::Opcode::CallHostFunction:
            next_value.fill(nullptr);
            continue;
        default:
            break;
        }
        if (const auto defines = std::find(next_value.begin(), next_value.end(), &inst); defines != next_value.end()) {
            hints.push_back({&inst, HostVectorOfGuest(defines - next_value.begin())});
        }
    }
    return hints;
}

// The code of these is one instruction
static bool MayReuseVectorOperand(const IR::Inst& inst) {
    const IR::Opcode opcode = inst.GetOpcode();
    switch (opcode) {
    case IR::Opcode::HostVector2:
        return !IR::HostVector::IsAccumulatingShift(inst.GetArg(2).GetU64());
    case IR::Opcode::VectorBitSelect:
    case IR::Opcode::VectorShiftLeftInsert:
    case IR::Opcode::VectorShiftRightInsert:
    case IR::Opcode::VectorMultiply8:
    case IR::Opcode::VectorMultiply16:
    case IR::Opcode::VectorMultiply32:
        return opcode != IR::Opcode::VectorBitSelect && opcode != IR::Opcode::VectorShiftLeftInsert && opcode != IR::Opcode::VectorShiftRightInsert;
    case IR::Opcode::VectorLogicalShiftLeft8:
    case IR::Opcode::VectorLogicalShiftLeft16:
    case IR::Opcode::VectorLogicalShiftLeft32:
    case IR::Opcode::VectorLogicalShiftLeft64:
    case IR::Opcode::VectorLogicalShiftRight8:
    case IR::Opcode::VectorLogicalShiftRight16:
    case IR::Opcode::VectorLogicalShiftRight32:
    case IR::Opcode::VectorLogicalShiftRight64:
        return false;
    case IR::Opcode::FPVectorMulElement32:
    case IR::Opcode::VectorBroadcastElement32:
    case IR::Opcode::VectorInterleaveLower64:
    case IR::Opcode::VectorInterleaveUpper64:
    case IR::Opcode::VectorExtract:
    case IR::Opcode::VectorFromHalves:
    case IR::Opcode::HostVector1:
        return true;
    default:
        return WorksLaneByLane(opcode);
    }
}

namespace {
struct BlockEmission {
    BlockEmission(oaknut::CodeGenerator& code, IR::Block& block, const EmitConfig& conf, FastmemManager& fastmem_manager)
            : fpsr_manager{code, conf.state_fpsr_offset}
            , reg_alloc{code, fpsr_manager, {GPR_ORDER.begin(), GPR_ORDER.size()}, {FPR_ORDER.begin(), FPR_ORDER.size()}}
            , ctx{block, reg_alloc, conf, ebi, fpsr_manager, fastmem_manager, {}} {}

    EmittedBlockInfo ebi;
    FpsrManager fpsr_manager;
    RegAlloc reg_alloc;
    EmitContext ctx;
};
}  // namespace

void EmitUseFPCR(oaknut::CodeGenerator& code, EmitContext& ctx, FP::FPCR fpcr) {
    const u32 guest = ctx.FPCR().Value();
    if (ctx.other_fpcr.value_or(guest) == fpcr.Value()) {
        return;
    }
    // Nothing keeps a value in this register from one instruction to the next (FpsrManager::Load)
    code.MOV(Wscratch1, fpcr.Value());
    code.MSR(oaknut::SystemReg::FPCR, Xscratch1);
    ctx.other_fpcr = fpcr.Value() == guest ? std::nullopt : std::optional<u32>{fpcr.Value()};
}

// Vector floating point instructions choose their mode themselves
static bool NeedsGuestFPCR(IR::Opcode opcode) {
    if (opcode >= IR::Opcode::FPAbs16 && opcode < IR::Opcode::FPVectorAbs16) {
        return true;
    }
    switch (opcode) {
    // These may leave the block, or enter code that may
    case IR::Opcode::CallHostFunction:
    case IR::Opcode::A32SetCpsr:
    case IR::Opcode::A32BXWritePC:
    case IR::Opcode::A32UpdateUpperLocationDescriptor:
    case IR::Opcode::A32CallSupervisor:
    case IR::Opcode::A32ExceptionRaised:
    case IR::Opcode::A32DataSynchronizationBarrier:
    case IR::Opcode::A32DataMemoryBarrier:
    case IR::Opcode::A32InstructionSynchronizationBarrier:
    case IR::Opcode::A32SetFpscr:
    case IR::Opcode::A32CoprocInternalOperation:
    case IR::Opcode::A32CoprocSendOneWord:
    case IR::Opcode::A32CoprocSendTwoWords:
    case IR::Opcode::A32CoprocGetOneWord:
    case IR::Opcode::A32CoprocGetTwoWords:
    case IR::Opcode::A32CoprocLoadWords:
    case IR::Opcode::A32CoprocStoreWords:
        return true;
    default:
        return false;
    }
}

static void EmitUsualWay(oaknut::CodeGenerator& code, BlockEmission& emission) {
    EmitContext& ctx = emission.ctx;
    IR::Block& block = ctx.block;
    const EmitConfig& conf = ctx.conf;
    EmittedBlockInfo& ebi = emission.ebi;
    FpsrManager& fpsr_manager = emission.fpsr_manager;
    RegAlloc& reg_alloc = emission.reg_alloc;

    if (conf.very_verbose_debugging_output) {
        std::puts(IR::DumpBlock(block).c_str());
    }

    ebi.entry_point = code.xptr<CodePtr>();
    if (conf.StackPointerIsPointer()) {
        reg_alloc.SetStackPointerIsPointer();
    }
    if (conf.UseGuestPointers() && ctx.fastmem.SupportsFastmem() && !ECV_LAB_OFF(lab_guest_pointers)) {
        ctx.guest_pointers = UseGuestPointers(block, conf.StackPointerIsPointer(), [&](const IR::Inst* inst) {
            return ctx.fastmem.ShouldFastmem(std::make_tuple(block.Location(), inst->GetName()));
        });
    }
    if (!ECV_LAB_OFF(lab_stored_values)) {
        FindStoredValues(ctx);
    }
    if (!ECV_LAB_OFF(lab_only_lower)) {
        FindOnlyLower(ctx);
    }
    FindSignedReadsAndStickyOverflows(ctx);
    reg_alloc.only_lower_half = [&ctx](const IR::Inst* inst) { return ctx.OnlyLower(inst); };

    if (conf.FlagsStayInHost()) {
        ctx.host_flags_valid = 0xF000'0000;
        ctx.flags_in_state = false;
    }
    reg_alloc.before_flags_change = [&code, &ctx](std::optional<oaknut::WReg> Wnzcv) {
        if (!ctx.flags_in_state && FlagsNeededFrom(ctx.block, ctx.current_inst)) {
            EmitStoreGuestFlags(code, ctx, Wnzcv);
        }
        ctx.host_flags_valid = 0;
    };

    if (block.GetCondition() == IR::Cond::AL) {
        ASSERT(!block.HasConditionFailedLocation());
    } else {
        ASSERT(block.HasConditionFailedLocation());
        conf.emit_block_condition(code, ctx);
    }

    // A guest that wants to know the state at every access must not see results early
    std::vector<ResultHint> hints = conf.check_halt_on_memory_access || ECV_LAB_OFF(lab_result_hints) ? std::vector<ResultHint>{} : FindResultHints(ctx);

    std::vector<ResultHint> vector_hints = conf.check_halt_on_memory_access || ECV_LAB_OFF(lab_vector_hints) ? std::vector<ResultHint>{} : FindVectorHints(block);

    for (auto iter = block.begin(); iter != block.end(); ++iter) {
        IR::Inst* inst = &*iter;
        ctx.current_inst = inst;

        if (!vector_hints.empty() && vector_hints.back().inst == inst) {
            reg_alloc.SetVectorResultHint(inst, vector_hints.back().host_reg, MayReuseVectorOperand(*inst));
            vector_hints.pop_back();
        }

        if (ctx.other_fpcr && NeedsGuestFPCR(inst->GetOpcode())) {
            EmitUseFPCR(code, ctx, ctx.FPCR());
        }

        if (!hints.empty() && hints.back().inst == inst) {
            const bool has_carry = inst->GetAssociatedPseudoOperation(IR::Opcode::GetCarryFromOp) != nullptr;
            const bool imm_shift = inst->NumArgs() > 1 && inst->GetArg(1).IsImmediate();
            reg_alloc.SetResultHint(inst, hints.back().host_reg, MayReuseOperand(inst, has_carry, imm_shift));
            hints.pop_back();
        }

        if (IR::Inst* const second = ctx.guest_pointers.SecondOfPair(inst)) {
            reg_alloc.MayNotReuseOperand();
            if (!hints.empty() && hints.back().inst == second) {
                reg_alloc.SetSecondResultHint(second, hints.back().host_reg);
            }
            const bool vector_hint = !vector_hints.empty() && vector_hints.back().inst == second;
            if (vector_hint) {
                reg_alloc.SetSecondVectorResultHint(second, vector_hints.back().host_reg);
            }
            if (EmitMemoryPair(code, ctx, inst, second)) {
                if (vector_hint) {
                    vector_hints.pop_back();
                }
                if (!hints.empty() && hints.back().inst == second) {
                    hints.pop_back();
                }
                ++iter;
                reg_alloc.FinishInstruction();
                reg_alloc.UpdateAllUses();
#if DYNARMIC_CHECKS
                reg_alloc.AssertAllUnlocked();
#endif
                continue;
            }
        }

        switch (inst->GetOpcode()) {
#define OPCODE(name, type, ...)                    \
    case IR::Opcode::name:                         \
        EmitIR<IR::Opcode::name>(code, ctx, inst); \
        break;
#define A32OPC(name, type, ...)                         \
    case IR::Opcode::A32##name:                         \
        EmitIR<IR::Opcode::A32##name>(code, ctx, inst); \
        break;
#define A64OPC(name, type, ...)
#include "dynarmic/ir/opcodes.inc"
#undef OPCODE
#undef A32OPC
#undef A64OPC
        default:
            ASSERT_FALSE("Invalid opcode: {}", inst->GetOpcode());
            break;
        }

        reg_alloc.FinishInstruction();

        reg_alloc.UpdateAllUses();
#if DYNARMIC_CHECKS
        reg_alloc.AssertAllUnlocked();
#endif

        if (conf.very_verbose_debugging_output) {
            EmitVerboseDebuggingOutput(code, ctx);
        }
    }

    reg_alloc.AssertNoMoreUses();

    if (!ctx.terminal_emitted) {
        EmitUseFPCR(code, ctx, ctx.FPCR());
        fpsr_manager.Load();
        EmitFlagsForNextBlock(code, ctx);
        EmitAddCycles(code, ctx, block.CycleCount());
        conf.emit_terminal(code, ctx);
    }

    ebi.size = code.xptr<CodePtr>() - ebi.entry_point;
    ASSERT(ctx.falls_through_at < 0 || static_cast<size_t>(ctx.falls_through_at) == ebi.size);
    ctx.emitting_usual_way = false;
}

std::vector<EmittedBlockInfo> EmitArm64(oaknut::CodeGenerator& code, std::vector<IR::Block>& blocks, const EmitConfig& conf, FastmemManager& fastmem_manager) {
    std::vector<std::unique_ptr<BlockEmission>> emissions;
    if (conf.UseReturnStack()) {
        // Calls enter here
        EmitPushReturn(code);
    }
    for (size_t i = 0; i < blocks.size(); i++) {
        emissions.push_back(std::make_unique<BlockEmission>(code, blocks[i], conf, fastmem_manager));
        if (i + 1 < blocks.size()) {
            emissions.back()->ctx.block_behind = blocks[i + 1].Location();
        }
        EmitUsualWay(code, *emissions.back());
    }
    code.BRK(0);

    std::vector<EmittedBlockInfo> result;
    for (const auto& emission : emissions) {
        EmitContext& ctx = emission->ctx;
        // a deferred piece may defer more
        for (size_t i = 0; i < ctx.deferred_emits.size(); i++) {
            const auto deferred_emit = std::move(ctx.deferred_emits[i]);
            deferred_emit();
        }
        result.push_back(std::move(emission->ebi));
    }
    return result;
}

void EmitRelocation(oaknut::CodeGenerator& code, EmitContext& ctx, LinkTarget link_target) {
    ctx.ebi.relocations.emplace_back(Relocation{code.xptr<CodePtr>() - ctx.ebi.entry_point, link_target});
    code.NOP();
}

// The branch at branch_offset goes to the block of the descriptor; as long as there is none, to the code that is emitted next.
void EmitBlockLinkRelocation(oaknut::CodeGenerator& code, EmitContext& ctx, const IR::LocationDescriptor& descriptor, BlockRelocationType type, std::ptrdiff_t branch_offset, u32 condition) {
    ctx.ebi.block_relocations.push_back({descriptor, branch_offset, type, code.xptr<CodePtr>() - ctx.ebi.entry_point, condition});
}

}  // namespace Dynarmic::Backend::Arm64
