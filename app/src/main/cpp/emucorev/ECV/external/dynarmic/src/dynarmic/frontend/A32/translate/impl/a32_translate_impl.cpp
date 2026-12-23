/* This file is part of the dynarmic project.
 * Copyright (c) 2016 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include "dynarmic/frontend/A32/translate/impl/a32_translate_impl.h"

#include <utility>

#include <mcl/assert.hpp>

#include "dynarmic/interface/A32/config.h"

namespace Dynarmic::A32 {

bool TranslatorVisitor::ArmConditionPassed(Cond cond) {
    return IsConditionPassed(*this, cond);
}

bool TranslatorVisitor::ThumbConditionPassed() {
    const Cond cond = ir.current_location.IT().Cond();
    return IsConditionPassed(*this, cond);
}

bool TranslatorVisitor::VFPConditionPassed(Cond cond) {
    if (ir.current_location.TFlag()) {
        ASSERT(cond == Cond::AL);
        return true;
    }
    return ArmConditionPassed(cond);
}

bool TranslatorVisitor::InterpretThisInstruction() {
    // There is no interpreter behind the ARM64 backend
    return UndefinedInstruction();
}

bool TranslatorVisitor::EmitCall(u32 target, std::optional<LocationDescriptor> next, bool& ends_block) {
    ends_block = false;
    if (!callbacks || ir.current_location.SingleStepping()) {
        return false;
    }
    const auto call = callbacks->EmitCall(target, ir);
    if (call.begin == call.end) {
        return false;
    }
    if (next) {
        ir.block.AddOtherCode(call.begin, call.end);
        if (call.svc) {
            ir.BranchWritePC(ir.Imm32(next->PC()));
            ir.CallSupervisor(ir.Imm32(*call.svc));
            ir.SetTerm(IR::Term::CheckHalt{IR::Term::LinkBlock{*next}});
            ends_block = true;
        }
    } else {
        ir.BXWritePC(ir.GetRegister(Reg::LR));
        if (call.svc) {
            ir.CallSupervisor(ir.Imm32(*call.svc));
            ir.SetTerm(IR::Term::CheckHalt{IR::Term::PopRSBHint{}});
        } else {
            ir.SetTerm(IR::Term::PopRSBHint{});
        }
        ends_block = true;
    }
    return true;
}

bool TranslatorVisitor::UnpredictableInstruction() {
    return RaiseException(Exception::UnpredictableInstruction);
}

bool TranslatorVisitor::UndefinedInstruction() {
    return RaiseException(Exception::UndefinedInstruction);
}

bool TranslatorVisitor::DecodeError() {
    return RaiseException(Exception::DecodeError);
}

bool TranslatorVisitor::RaiseException(Exception exception) {
    ir.UpdateUpperLocationDescriptor();
    ir.BranchWritePC(ir.Imm32(ir.current_location.PC() + static_cast<u32>(current_instruction_size)));
    ir.ExceptionRaised(exception);
    ir.SetTerm(IR::Term::CheckHalt{IR::Term::ReturnToDispatch{}});
    return false;
}

IR::UAny TranslatorVisitor::I(size_t bitsize, u64 value) {
    switch (bitsize) {
    case 8:
        return ir.Imm8(static_cast<u8>(value));
    case 16:
        return ir.Imm16(static_cast<u16>(value));
    case 32:
        return ir.Imm32(static_cast<u32>(value));
    case 64:
        return ir.Imm64(value);
    default:
        ASSERT_FALSE("Imm - get: Invalid bitsize");
    }
}

IR::ResultAndCarry<IR::U32> TranslatorVisitor::EmitImmShift(IR::U32 value, ShiftType type, Imm<3> imm3, Imm<2> imm2, IR::U1 carry_in) {
    return EmitImmShift(value, type, concatenate(imm3, imm2), carry_in);
}

IR::ResultAndCarry<IR::U32> TranslatorVisitor::EmitImmShift(IR::U32 value, ShiftType type, Imm<5> imm5, IR::U1 carry_in) {
    u8 imm5_value = imm5.ZeroExtend<u8>();
    switch (type) {
    case ShiftType::LSL:
        if (imm5_value == 0) {
            return {value, carry_in};
        }
        return ir.LogicalShiftLeft(value, ir.Imm8(imm5_value), carry_in);
    case ShiftType::LSR:
        imm5_value = imm5_value ? imm5_value : 32;
        return ir.LogicalShiftRight(value, ir.Imm8(imm5_value), carry_in);
    case ShiftType::ASR:
        imm5_value = imm5_value ? imm5_value : 32;
        return ir.ArithmeticShiftRight(value, ir.Imm8(imm5_value), carry_in);
    case ShiftType::ROR:
        if (imm5_value) {
            return ir.RotateRight(value, ir.Imm8(imm5_value), carry_in);
        } else {
            return ir.RotateRightExtended(value, carry_in);
        }
    }
    UNREACHABLE();
}

IR::ResultAndCarry<IR::U32> TranslatorVisitor::EmitRegShift(IR::U32 value, ShiftType type, IR::U8 amount, IR::U1 carry_in) {
    switch (type) {
    case ShiftType::LSL:
        return ir.LogicalShiftLeft(value, amount, carry_in);
    case ShiftType::LSR:
        return ir.LogicalShiftRight(value, amount, carry_in);
    case ShiftType::ASR:
        return ir.ArithmeticShiftRight(value, amount, carry_in);
    case ShiftType::ROR:
        return ir.RotateRight(value, amount, carry_in);
    }
    UNREACHABLE();
}

void TranslatorVisitor::LoadExtRegs(size_t first_word, size_t words, IR::U32 address) {
    const bool whole = options.vector_memory && !ir.current_location.EFlag();
    const auto next = [&](u32 bytes) { address = ir.Add(address, ir.Imm32(bytes)); };
    for (const size_t end = first_word + words; first_word < end;) {
        const size_t left = end - first_word;
        if (whole && first_word % 4 == 0 && left >= 4) {
            ir.SetVector(ExtReg::Q0 + first_word / 4, ir.ReadMemory128(address, IR::AccType::ATOMIC));
            first_word += 4;
            next(16);
        } else if (first_word % 2 == 0 && left >= 2 && (whole || first_word >= 32 || words % 2 == 0)) {
            const ExtReg reg = ExtReg::D0 + first_word / 2;
            if (whole) {
                ir.SetExtendedRegister(reg, ir.ReadMemory64(address, IR::AccType::ATOMIC));
                next(8);
            } else {
                auto lo = ir.ReadMemory32(address, IR::AccType::ATOMIC);
                next(4);
                auto hi = ir.ReadMemory32(address, IR::AccType::ATOMIC);
                next(4);
                if (ir.current_location.EFlag()) {
                    std::swap(lo, hi);
                }
                ir.SetExtendedRegister(reg, ir.Pack2x32To1x64(lo, hi));
            }
            first_word += 2;
        } else {
            ir.SetExtendedRegister(ExtReg::S0 + first_word, ir.ReadMemory32(address, IR::AccType::ATOMIC));
            first_word++;
            next(4);
        }
    }
}

void TranslatorVisitor::StoreExtRegs(size_t first_word, size_t words, IR::U32 address) {
    const bool whole = options.vector_memory && !ir.current_location.EFlag();
    const auto next = [&](u32 bytes) { address = ir.Add(address, ir.Imm32(bytes)); };
    for (const size_t end = first_word + words; first_word < end;) {
        const size_t left = end - first_word;
        if (whole && first_word % 4 == 0 && left >= 4) {
            ir.WriteMemory128(address, ir.GetVector(ExtReg::Q0 + first_word / 4), IR::AccType::ATOMIC);
            first_word += 4;
            next(16);
        } else if (first_word % 2 == 0 && left >= 2 && (whole || first_word >= 32 || words % 2 == 0)) {
            const IR::U64 value = ir.GetExtendedRegister(ExtReg::D0 + first_word / 2);
            if (whole) {
                ir.WriteMemory64(address, value, IR::AccType::ATOMIC);
                next(8);
            } else {
                auto lo = ir.LeastSignificantWord(value);
                auto hi = ir.MostSignificantWord(value).result;
                if (ir.current_location.EFlag()) {
                    std::swap(lo, hi);
                }
                ir.WriteMemory32(address, lo, IR::AccType::ATOMIC);
                next(4);
                ir.WriteMemory32(address, hi, IR::AccType::ATOMIC);
                next(4);
            }
            first_word += 2;
        } else {
            ir.WriteMemory32(address, ir.GetExtendedRegister(ExtReg::S0 + first_word), IR::AccType::ATOMIC);
            first_word++;
            next(4);
        }
    }
}

}  // namespace Dynarmic::A32
