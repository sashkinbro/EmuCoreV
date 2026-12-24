// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#include "dynarmic/backend/arm64/combine_vector.h"

#include <array>
#include <optional>
#include <utility>

#include "dynarmic/frontend/A32/a32_types.h"
#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/microinstruction.h"
#include "dynarmic/ir/opcodes.h"
#include "dynarmic/ir/value.h"

namespace Dynarmic::Backend::Arm64 {

static IR::Inst* InstOf(const IR::Value& value, IR::Opcode opcode) {
    if (value.IsImmediate()) {
        return nullptr;
    }
    IR::Inst* const inst = value.GetInstRecursive();
    return inst->GetOpcode() == opcode ? inst : nullptr;
}

static bool Same(const IR::Value& a, const IR::Value& b) {
    return !a.IsImmediate() && !b.IsImmediate() && a.GetInstRecursive() == b.GetInstRecursive();
}

// Both halves of a Q register get new values with nothing in between that looks at the register: one write of the whole
static void CombineHalves(IR::Block& block) {
    std::array<std::optional<IR::Block::iterator>, 32> written{};  // the last write of D0-D31, if the register has not been touched since

    for (auto iter = block.begin(); iter != block.end(); ++iter) {
        IR::Inst& inst = *iter;
        const IR::Opcode opcode = inst.GetOpcode();
        switch (opcode) {
        case IR::Opcode::A32GetVector:
        case IR::Opcode::A32GetExtendedRegister32:
        case IR::Opcode::A32GetExtendedRegister64:
        case IR::Opcode::A32SetVector:
        case IR::Opcode::A32SetExtendedRegister32:
        case IR::Opcode::A32SetExtendedRegister64: {
            const A32::ExtReg reg = inst.GetArg(0).GetA32ExtRegRef();
            const size_t number = A32::RegNumber(reg);
            if (!A32::IsDoubleExtReg(reg)) {
                const size_t quad = A32::IsQuadExtReg(reg) ? number : number / 4;
                written[quad * 2] = written[quad * 2 + 1] = std::nullopt;
                break;
            }
            if (opcode == IR::Opcode::A32GetVector || opcode == IR::Opcode::A32GetExtendedRegister64) {
                written[number] = std::nullopt;
                break;
            }
            auto& other = written[number ^ 1];
            if (!other || (*other)->GetOpcode() != opcode) {
                written[number] = iter;
                break;
            }
            const IR::Value low = number % 2 == 0 ? inst.GetArg(1) : (*other)->GetArg(1);
            const IR::Value high = number % 2 == 0 ? (*other)->GetArg(1) : inst.GetArg(1);
            const auto whole = block.PrependNewInst(iter, opcode == IR::Opcode::A32SetVector ? IR::Opcode::VectorInterleaveLower64 : IR::Opcode::VectorFromHalves, {low, high});
            block.PrependNewInst(iter, IR::Opcode::A32SetVector, {IR::Value{static_cast<A32::ExtReg>(static_cast<size_t>(A32::ExtReg::Q0) + number / 2)}, IR::Value{&*whole}});
            (*other)->Invalidate();
            inst.Invalidate();
            other = std::nullopt;
            written[number] = std::nullopt;
            break;
        }
        case IR::Opcode::A32CallSupervisor:
        case IR::Opcode::A32ExceptionRaised:
        case IR::Opcode::A32InstructionSynchronizationBarrier:
        case IR::Opcode::CallHostFunction:
            written = {};
            break;
        default:
            break;
        }
    }
}

// Base (nothing: a constant) and offset of an address
static std::pair<const IR::Inst*, u32> AddressOf(IR::Value address) {
    u32 offset = 0;
    while (!address.IsImmediate()) {
        const IR::Inst* const inst = address.GetInst();
        const bool add = inst->GetOpcode() == IR::Opcode::Add32;
        if ((!add && inst->GetOpcode() != IR::Opcode::Sub32) || !inst->GetArg(1).IsImmediate() || !inst->GetArg(2).IsImmediate() || inst->GetArg(2).GetU1() == add) {
            return {inst, offset};
        }
        offset += add ? inst->GetArg(1).GetU32() : 0 - inst->GetArg(1).GetU32();
        address = inst->GetArg(0);
    }
    return {nullptr, offset + address.GetU32()};
}

static bool IsBehind(const IR::Value& address, const IR::Value& other) {
    const auto [base, offset] = AddressOf(address);
    const auto [other_base, other_offset] = AddressOf(other);
    return base == other_base && offset == other_offset + 8;
}

static bool TouchesQuad(const IR::Inst& inst, size_t quad) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::A32SetVector:
    case IR::Opcode::A32SetExtendedRegister32:
    case IR::Opcode::A32SetExtendedRegister64: {
        const A32::ExtReg reg = inst.GetArg(0).GetA32ExtRegRef();
        return A32::RegNumber(reg) / (A32::IsQuadExtReg(reg) ? 1 : A32::IsDoubleExtReg(reg) ? 2 : 4) == quad;
    }
    default:
        return false;
    }
}

static bool IsCallOrMemory(const IR::Inst& inst, bool reads_as_well) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::A32CallSupervisor:
    case IR::Opcode::A32ExceptionRaised:
    case IR::Opcode::A32InstructionSynchronizationBarrier:
    case IR::Opcode::A32DataMemoryBarrier:
    case IR::Opcode::A32DataSynchronizationBarrier:
    case IR::Opcode::A32ClearExclusive:
    case IR::Opcode::CallHostFunction:
        return true;
    default:
        return inst.IsMemoryWrite() || inst.IsExclusiveMemoryRead() || inst.IsCoprocessorInstruction() || (reads_as_well && inst.IsMemoryRead());
    }
}

static void CombineHalvesInMemory(IR::Block& block) {
    for (auto iter = block.begin(); iter != block.end(); ++iter) {
        IR::Inst& inst = *iter;
        if (inst.GetOpcode() == IR::Opcode::VectorFromHalves) {
            if (inst.GetArg(0).IsImmediate() || inst.GetArg(1).IsImmediate()) {
                continue;
            }
            IR::Inst *const low = inst.GetArg(0).GetInst(), *const high = inst.GetArg(1).GetInst();
            if (low == high || low->GetOpcode() != IR::Opcode::A32ReadMemory64 || high->GetOpcode() != IR::Opcode::A32ReadMemory64 || low->UseCount() != 1 || high->UseCount() != 1 || !IsBehind(high->GetArg(1), low->GetArg(1))) {
                continue;
            }
            const IR::Block::iterator from{*low}, to{*high};
            auto between = std::next(from);
            while (between != iter && between != to && !IsCallOrMemory(*between, false)) {
                ++between;
            }
            if (between != to) {
                continue;  // the upper half was read first, or something may have changed it
            }
            const auto whole = block.PrependNewInst(from, IR::Opcode::A32ReadMemory128, {low->GetArg(0), low->GetArg(1), low->GetArg(2)});
            inst.ReplaceUsesWith(IR::Value{&*whole});
            low->Invalidate();
            high->Invalidate();
        } else if (inst.GetOpcode() == IR::Opcode::A32WriteMemory64) {
            // The next access is to the other half
            auto next = std::next(iter);
            while (next != block.end() && !IsCallOrMemory(*next, true)) {
                ++next;
            }
            if (next == block.end() || next->GetOpcode() != IR::Opcode::A32WriteMemory64 || inst.GetArg(2).IsImmediate() || next->GetArg(2).IsImmediate()) {
                continue;
            }
            const bool ascending = IsBehind(next->GetArg(1), inst.GetArg(1));
            if (!ascending && !IsBehind(inst.GetArg(1), next->GetArg(1))) {
                continue;
            }
            IR::Inst& low = ascending ? inst : *next;
            IR::Inst& high = ascending ? *next : inst;
            IR::Inst *const low_value = low.GetArg(2).GetInst(), *const high_value = high.GetArg(2).GetInst();
            if (low_value->GetOpcode() != IR::Opcode::A32GetExtendedRegister64 || high_value->GetOpcode() != IR::Opcode::A32GetExtendedRegister64) {
                continue;
            }
            const size_t number = A32::RegNumber(low_value->GetArg(0).GetA32ExtRegRef());
            if (number % 2 != 0 || A32::RegNumber(high_value->GetArg(0).GetA32ExtRegRef()) != number + 1) {
                continue;
            }
            // Both have to be the register as it is where the second access is
            bool seen_low = false, seen_high = false, changed = false;
            for (auto before = next; before != block.begin() && !(seen_low && seen_high) && !changed;) {
                --before;
                seen_low |= &*before == low_value;
                seen_high |= &*before == high_value;
                changed = TouchesQuad(*before, number / 2) || (before->GetOpcode() != IR::Opcode::A32WriteMemory64 && IsCallOrMemory(*before, false));
            }
            if (changed) {
                continue;
            }
            const auto value = block.PrependNewInst(next, IR::Opcode::A32GetVector, {IR::Value{static_cast<A32::ExtReg>(static_cast<size_t>(A32::ExtReg::Q0) + number / 2)}});
            block.PrependNewInst(next, IR::Opcode::A32WriteMemory128, {low.GetArg(0), low.GetArg(1), IR::Value{&*value}, low.GetArg(3)});
            next->Invalidate();
            inst.Invalidate();
        }
    }
}

// AND with 31 and shift: the host instruction does both
static void SimplifyShifts(IR::Block& block) {
    for (auto iter = block.begin(); iter != block.end(); ++iter) {
        IR::Inst& inst = *iter;
        IR::Opcode masked;
        switch (inst.GetOpcode()) {
        case IR::Opcode::LogicalShiftLeft32:
            masked = IR::Opcode::LogicalShiftLeftMasked32;
            break;
        case IR::Opcode::LogicalShiftRight32:
            masked = IR::Opcode::LogicalShiftRightMasked32;
            break;
        case IR::Opcode::ArithmeticShiftRight32:
            masked = IR::Opcode::ArithmeticShiftRightMasked32;
            break;
        default:
            continue;
        }
        if (inst.HasAssociatedPseudoOperation() || inst.GetArg(1).IsImmediate()) {
            continue;
        }
        const IR::Inst* const byte = inst.GetArg(1).GetInst();
        if (byte->GetOpcode() != IR::Opcode::LeastSignificantByte || byte->GetArg(0).IsImmediate()) {
            continue;
        }
        const IR::Inst* const amount = byte->GetArg(0).GetInst();
        if (amount->GetOpcode() != IR::Opcode::And32 || !amount->GetArg(1).IsImmediate() || amount->GetArg(1).GetU32() > 31) {
            continue;
        }
        const IR::Value by = amount->GetArg(1).GetU32() == 31 ? amount->GetArg(0) : byte->GetArg(0);
        const auto result = block.PrependNewInst(iter, masked, {inst.GetArg(0), by});
        inst.ReplaceUsesWith(IR::Value{&*result});
    }
}

// A product that only goes into one sum or difference: MADD and MSUB
static void CombineProducts(IR::Block& block) {
    for (auto iter = block.begin(); iter != block.end(); ++iter) {
        IR::Inst& inst = *iter;
        const bool add = inst.GetOpcode() == IR::Opcode::Add32;
        if ((!add && inst.GetOpcode() != IR::Opcode::Sub32) || inst.HasAssociatedPseudoOperation() || !inst.GetArg(2).IsImmediate() || inst.GetArg(2).GetU1() == add) {
            continue;
        }
        const auto product_in = [&](size_t arg) -> const IR::Inst* {
            const IR::Inst* const product = InstOf(inst.GetArg(arg), IR::Opcode::Mul32);
            return product && product->UseCount() == 1 && !inst.GetArg(1 - arg).IsImmediate() ? product : nullptr;
        };
        size_t arg = 1;
        const IR::Inst* product = product_in(1);
        if (!product && add) {
            arg = 0;
            product = product_in(0);
        }
        if (!product) {
            continue;
        }
        const auto result = block.PrependNewInst(iter, add ? IR::Opcode::MultiplyAdd32 : IR::Opcode::MultiplySubtract32, {product->GetArg(0), product->GetArg(1), inst.GetArg(1 - arg)});
        inst.ReplaceUsesWith(IR::Value{&*result});
    }
}

void CombineVectorOperations(IR::Block& block) {
    SimplifyShifts(block);
    CombineProducts(block);
    CombineHalves(block);
    CombineHalvesInMemory(block);
    for (auto iter = block.begin(); iter != block.end(); ++iter) {
        IR::Inst& inst = *iter;
        switch (inst.GetOpcode()) {
        case IR::Opcode::FPVectorMul32: {
            IR::Value a = inst.GetArg(0), b = inst.GetArg(1);
            const IR::Value fpcr_controlled = inst.GetArg(2);
            IR::Inst* element = InstOf(b, IR::Opcode::VectorBroadcastElement32);
            if (!element && !fpcr_controlled.GetU1()) {
                // which of two NaNs is the result does not matter: the standard mode has only one
                std::swap(a, b);
                element = InstOf(b, IR::Opcode::VectorBroadcastElement32);
            }
            if (element) {
                const auto combined = block.PrependNewInst(iter, IR::Opcode::FPVectorMulElement32, {a, element->GetArg(0), element->GetArg(1), fpcr_controlled});
                inst.ReplaceUsesWith(IR::Value{&*combined});
            }
            break;
        }
        case IR::Opcode::VectorOr: {
            // (a & mask) | (b & ~mask)
            IR::Inst* with = InstOf(inst.GetArg(0), IR::Opcode::VectorAnd);
            IR::Inst* without = InstOf(inst.GetArg(1), IR::Opcode::VectorAndNot);
            if (!with || !without) {
                with = InstOf(inst.GetArg(1), IR::Opcode::VectorAnd);
                without = InstOf(inst.GetArg(0), IR::Opcode::VectorAndNot);
            }
            if (!with || !without || with->UseCount() != 1 || without->UseCount() != 1) {
                break;
            }
            const IR::Value mask = without->GetArg(1);
            const size_t mask_index = Same(with->GetArg(1), mask) ? 1 : 0;
            if (Same(with->GetArg(mask_index), mask)) {
                const auto combined = block.PrependNewInst(iter, IR::Opcode::VectorBitSelect, {mask, with->GetArg(1 - mask_index), without->GetArg(0)});
                inst.ReplaceUsesWith(IR::Value{&*combined});
            }
            break;
        }
        case IR::Opcode::VectorZeroUpper:
            if (IR::Inst* const upper = InstOf(inst.GetArg(0), IR::Opcode::VectorInterleaveUpper64); upper && Same(upper->GetArg(0), upper->GetArg(1))) {
                const auto combined = block.PrependNewInst(iter, IR::Opcode::VectorHighHalf, {upper->GetArg(0)});
                inst.ReplaceUsesWith(IR::Value{&*combined});
            }
            break;
        default:
            break;
        }
    }
}

}  // namespace Dynarmic::Backend::Arm64
