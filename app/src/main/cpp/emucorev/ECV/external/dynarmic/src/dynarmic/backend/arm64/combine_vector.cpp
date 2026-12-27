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
    case IR::Opcode::A32SetExtendedRegister64:
    case IR::Opcode::A32SetLane32:
    case IR::Opcode::A32SetLane64: {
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
    case IR::Opcode::A32StoreBarrier:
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

// (kept & ~mask) | (value << n) with the mask of what the shift fills: VSLI and VSRI
static bool CombineShiftInsert(IR::Block& block, IR::Block::iterator iter) {
    IR::Inst& inst = *iter;
    for (const size_t arg : {size_t{0}, size_t{1}}) {
        IR::Inst* const kept = InstOf(inst.GetArg(arg), IR::Opcode::VectorAndNot);
        if (!kept || kept->UseCount() != 1 || inst.GetArg(1 - arg).IsImmediate() || kept->GetArg(1).IsImmediate()) {
            continue;
        }
        const IR::Inst* const shift = inst.GetArg(1 - arg).GetInstRecursive();
        const IR::Inst* const mask = kept->GetArg(1).GetInstRecursive();
        size_t size;
        bool left;
        switch (shift->GetOpcode()) {
#define SHIFT(bits)                                    \
    case IR::Opcode::VectorLogicalShiftLeft##bits:     \
    case IR::Opcode::VectorLogicalShiftRight##bits:    \
        size = bits;                                   \
        left = shift->GetOpcode() == IR::Opcode::VectorLogicalShiftLeft##bits; \
        break;
            SHIFT(8)
            SHIFT(16)
            SHIFT(32)
            SHIFT(64)
#undef SHIFT
        default:
            continue;
        }
        const IR::Opcode broadcast = size == 8 ? IR::Opcode::VectorBroadcast8 : size == 16 ? IR::Opcode::VectorBroadcast16 : size == 32 ? IR::Opcode::VectorBroadcast32 : IR::Opcode::VectorBroadcast64;
        const u8 amount = shift->GetArg(1).GetU8();
        if (mask->GetOpcode() != broadcast || !mask->GetArg(0).IsImmediate() || amount == 0 || amount >= size) {
            continue;
        }
        const u64 all = ~u64{0} >> (64 - size);
        if (mask->GetArg(0).GetImmediateAsU64() != (left ? all << amount & all : all >> amount)) {
            continue;
        }
        const auto combined = block.PrependNewInst(iter, left ? IR::Opcode::VectorShiftLeftInsert : IR::Opcode::VectorShiftRightInsert, {kept->GetArg(0), shift->GetArg(0), IR::Value{static_cast<u8>(size)}, IR::Value{amount}});
        inst.ReplaceUsesWith(IR::Value{&*combined});
        return true;
    }
    return false;
}

// Sums and products of single registers
static void CombineScalars(IR::Block& block, bool default_nan) {
    const auto only_use = [](const IR::Value& value, IR::Opcode opcode) -> IR::Inst* {
        IR::Inst* const inst = InstOf(value, opcode);
        return inst && inst->UseCount() == 1 ? inst : nullptr;
    };
    // -a + b = b - a, but for the sign of a NaN
    for (auto iter = block.begin(); default_nan && iter != block.end(); ++iter) {
        IR::Inst& inst = *iter;
        const bool single = inst.GetOpcode() == IR::Opcode::FPAdd32;
        if ((!single && inst.GetOpcode() != IR::Opcode::FPAdd64) || inst.GetArg(0).IsImmediate() || inst.GetArg(1).IsImmediate()) {
            continue;
        }
        for (const size_t arg : {size_t{0}, size_t{1}}) {
            IR::Inst* const minus = only_use(inst.GetArg(arg), single ? IR::Opcode::FPNeg32 : IR::Opcode::FPNeg64);
            if (minus && !minus->GetArg(0).IsImmediate()) {
                const auto difference = block.PrependNewInst(iter, single ? IR::Opcode::FPSub32 : IR::Opcode::FPSub64, {inst.GetArg(1 - arg), minus->GetArg(0)});
                inst.ReplaceUsesWith(IR::Value{&*difference});
                minus->Invalidate();
                break;
            }
        }
    }
    // -(a * b): FNMUL turns the sign of a NaN as well. The product has to go: it is never dead by itself, it writes the exception flags
    for (auto iter = block.begin(); iter != block.end(); ++iter) {
        IR::Inst& inst = *iter;
        const bool single = inst.GetOpcode() == IR::Opcode::FPNeg32;
        if (!single && inst.GetOpcode() != IR::Opcode::FPNeg64) {
            continue;
        }
        if (IR::Inst* const product = only_use(inst.GetArg(0), single ? IR::Opcode::FPMul32 : IR::Opcode::FPMul64)) {
            const auto negated = block.PrependNewInst(IR::Block::iterator{*product}, single ? IR::Opcode::FPNegMul32 : IR::Opcode::FPNegMul64, {product->GetArg(0), product->GetArg(1)});
            inst.ReplaceUsesWith(IR::Value{&*negated});
            product->Invalidate();
        }
    }
    // S1-S3 and the odd D registers are lanes: a product reads its second factor from there
    for (auto iter = block.begin(); iter != block.end(); ++iter) {
        IR::Inst& inst = *iter;
        const bool single = inst.GetOpcode() == IR::Opcode::FPMul32;
        if ((!single && inst.GetOpcode() != IR::Opcode::FPMul64) || inst.GetArg(0).IsImmediate() || inst.GetArg(1).IsImmediate()) {
            continue;
        }
        const size_t lanes = single ? 4 : 2;
        const auto lane_in = [&](size_t arg) -> IR::Inst* {
            IR::Inst* const get = only_use(inst.GetArg(arg), single ? IR::Opcode::A32GetExtendedRegister32 : IR::Opcode::A32GetExtendedRegister64);
            return get && A32::RegNumber(get->GetArg(0).GetA32ExtRegRef()) % lanes != 0 ? get : nullptr;
        };
        size_t arg = 1;
        IR::Inst* get = lane_in(1);
        if (!get && default_nan) {
            arg = 0;
            get = lane_in(0);
        }
        if (!get) {
            continue;
        }
        const size_t number = A32::RegNumber(get->GetArg(0).GetA32ExtRegRef());
        const auto whole = block.PrependNewInst(IR::Block::iterator{*get}, IR::Opcode::A32GetVector, {IR::Value{static_cast<A32::ExtReg>(static_cast<size_t>(A32::ExtReg::Q0) + number / lanes)}});
        const auto product = block.PrependNewInst(iter, single ? IR::Opcode::FPMulElement32 : IR::Opcode::FPMulElement64, {inst.GetArg(1 - arg), IR::Value{&*whole}, IR::Value{static_cast<u8>(number % lanes)}});
        inst.ReplaceUsesWith(IR::Value{&*product});
    }
}

static IR::Value QuadRegister(size_t number) {
    return IR::Value{static_cast<A32::ExtReg>(static_cast<size_t>(A32::ExtReg::Q0) + number)};
}

// The whole register, if these are its two halves as they are at one moment
static std::optional<IR::Value> WholeOf(IR::Block& block, const IR::Value& low, const IR::Value& high) {
    IR::Inst* const get_low = InstOf(low, IR::Opcode::A32GetVector);
    IR::Inst* const get_high = InstOf(high, IR::Opcode::A32GetVector);
    if (!get_low || !get_high) {
        return std::nullopt;
    }
    const A32::ExtReg reg_low = get_low->GetArg(0).GetA32ExtRegRef(), reg_high = get_high->GetArg(0).GetA32ExtRegRef();
    if (!A32::IsDoubleExtReg(reg_low) || !A32::IsDoubleExtReg(reg_high) || A32::RegNumber(reg_low) % 2 != 0 || A32::RegNumber(reg_high) != A32::RegNumber(reg_low) + 1) {
        return std::nullopt;
    }
    const size_t quad = A32::RegNumber(reg_low) / 2;
    const auto untouched_until = [&](IR::Inst* from, const IR::Inst* to) {
        for (auto iter = IR::Block::iterator{*from}; iter != block.end() && !TouchesQuad(*iter, quad) && !IsCallOrMemory(*iter, false); ++iter) {
            if (&*iter == to) {
                return true;
            }
        }
        return false;
    };
    IR::Inst* const first = untouched_until(get_low, get_high) ? get_low : untouched_until(get_high, get_low) ? get_high : nullptr;
    if (!first) {
        return std::nullopt;
    }
    return IR::Value{&*block.PrependNewInst(IR::Block::iterator{*first}, IR::Opcode::A32GetVector, {QuadRegister(quad)})};
}

// S1-S3 and the odd D registers are lanes: a move of one goes from lane to lane
static void CombineLaneMoves(IR::Block& block) {
    for (auto iter = block.begin(); iter != block.end(); ++iter) {
        IR::Inst& inst = *iter;
        const bool single = inst.GetOpcode() == IR::Opcode::A32SetExtendedRegister32;
        const bool vector = inst.GetOpcode() == IR::Opcode::A32SetVector && A32::IsDoubleExtReg(inst.GetArg(0).GetA32ExtRegRef());
        if (!single && !vector && inst.GetOpcode() != IR::Opcode::A32SetExtendedRegister64) {
            continue;
        }
        IR::Inst* const get = InstOf(inst.GetArg(1), single ? IR::Opcode::A32GetExtendedRegister32 : vector ? IR::Opcode::A32GetVector : IR::Opcode::A32GetExtendedRegister64);
        if (!get || get->UseCount() != 1 || A32::IsQuadExtReg(get->GetArg(0).GetA32ExtRegRef())) {
            continue;
        }
        const size_t lanes = single ? 4 : 2, number = A32::RegNumber(get->GetArg(0).GetA32ExtRegRef());
        if (number % lanes == 0) {
            continue;
        }
        const auto whole = block.PrependNewInst(IR::Block::iterator{*get}, IR::Opcode::A32GetVector, {QuadRegister(number / lanes)});
        const IR::Value to = inst.GetArg(0);
        block.PrependNewInst(iter, single ? IR::Opcode::A32SetLane32 : IR::Opcode::A32SetLane64, {to, IR::Value{&*whole}, IR::Value{static_cast<u8>(number % lanes)}});
        inst.Invalidate();
    }
}

void CombineVectorOperations(IR::Block& block, bool default_nan) {
    SimplifyShifts(block);
    CombineProducts(block);
    CombineScalars(block, default_nan);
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
            if (CombineShiftInsert(block, iter)) {
                break;
            }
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
        case IR::Opcode::FPVectorPairedAddLower32:
            if (const auto whole = WholeOf(block, inst.GetArg(0), inst.GetArg(1))) {
                const auto combined = block.PrependNewInst(iter, IR::Opcode::FPVectorPairedAddAcross32, {*whole, inst.GetArg(2)});
                inst.ReplaceUsesWith(IR::Value{&*combined});
            }
            break;
        case IR::Opcode::VectorInterleaveLower64:
            if (const auto whole = WholeOf(block, inst.GetArg(0), inst.GetArg(1))) {
                inst.ReplaceUsesWith(*whole);
            }
            break;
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
    CombineLaneMoves(block);
}

}  // namespace Dynarmic::Backend::Arm64
