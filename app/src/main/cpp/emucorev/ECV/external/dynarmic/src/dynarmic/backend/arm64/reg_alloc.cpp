/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include "dynarmic/backend/arm64/reg_alloc.h"

#include <algorithm>
#include <array>
#include <iterator>

#include <mcl/assert.hpp>
#include <mcl/bit/bit_field.hpp>
#include <mcl/bit_cast.hpp>
#include <mcl/mp/metavalue/lift_value.hpp>
#include <mcl/stdint.hpp>

#include "dynarmic/backend/arm64/abi.h"
#include "dynarmic/backend/arm64/emit_context.h"
#include "dynarmic/backend/arm64/fpsr_manager.h"
#include "dynarmic/backend/arm64/guest_registers.h"
#include "dynarmic/backend/arm64/verbose_debugging_output.h"
#include "dynarmic/common/always_false.h"

namespace Dynarmic::Backend::Arm64 {

using namespace oaknut::util;

constexpr size_t spill_offset = offsetof(StackLayout, spill);
constexpr size_t spill_slot_size = sizeof(decltype(StackLayout::spill)::value_type);

static bool IsValuelessType(IR::Type type) {
    switch (type) {
    case IR::Type::Table:
        return true;
    default:
        return false;
    }
}

IR::Type Argument::GetType() const {
    return value.GetType();
}

bool Argument::IsImmediate() const {
    return value.IsImmediate();
}

bool Argument::GetImmediateU1() const {
    return value.GetU1();
}

u8 Argument::GetImmediateU8() const {
    const u64 imm = value.GetImmediateAsU64();
    ASSERT(imm < 0x100);
    return u8(imm);
}

u16 Argument::GetImmediateU16() const {
    const u64 imm = value.GetImmediateAsU64();
    ASSERT(imm < 0x10000);
    return u16(imm);
}

u32 Argument::GetImmediateU32() const {
    const u64 imm = value.GetImmediateAsU64();
    ASSERT(imm < 0x100000000);
    return u32(imm);
}

u64 Argument::GetImmediateU64() const {
    return value.GetImmediateAsU64();
}

IR::Cond Argument::GetImmediateCond() const {
    ASSERT(IsImmediate() && GetType() == IR::Type::Cond);
    return value.GetCond();
}

IR::AccType Argument::GetImmediateAccType() const {
    ASSERT(IsImmediate() && GetType() == IR::Type::AccType);
    return value.GetAccType();
}

HostLoc::Kind Argument::CurrentLocationKind() const {
    return reg_alloc.ValueLocation(value.GetInst())->kind;
}

bool HostLocInfo::Contains(const IR::Inst* value) const {
    return std::find(values.begin(), values.end(), value) != values.end();
}

void HostLocInfo::SetupScratchLocation() {
    ASSERT(IsCompletelyEmpty());
    realized = true;
}

void HostLocInfo::SetupLocation(const IR::Inst* value) {
    ASSERT(IsCompletelyEmpty());
    values.clear();
    values.push_back(value);
    realized = true;
    uses_this_inst = 0;
    accumulated_uses = 0;
    expected_uses = value->UseCount();
}

bool HostLocInfo::IsCompletelyEmpty() const {
    return values.empty() && !locked && !realized && !accumulated_uses && !expected_uses && !uses_this_inst;
}

bool HostLocInfo::MaybeAllocatable() const {
    return !locked && !realized;
}

bool HostLocInfo::IsOneRemainingUse() const {
    return accumulated_uses + 1 == expected_uses && uses_this_inst == 1;
}

void HostLocInfo::UpdateUses() {
    if (values.empty()) {
        return;
    }
    accumulated_uses += uses_this_inst;
    uses_this_inst = 0;

    if (accumulated_uses == expected_uses) {
        values.clear();
        accumulated_uses = 0;
        expected_uses = 0;
    }
}

RegAlloc::ArgumentInfo RegAlloc::GetArgumentInfo(IR::Inst* inst) {
    ArgumentInfo ret = {Argument{*this}, Argument{*this}, Argument{*this}, Argument{*this}};
    for (size_t i = 0; i < inst->NumArgs(); i++) {
        const IR::Value arg = inst->GetArg(i);
        ret[i].value = arg;
        if (!arg.IsImmediate() && !IsValuelessType(arg.GetType())) {
            ASSERT_MSG(ValueLocation(arg.GetInst()), "argument must already been defined");
            ValueInfo(arg.GetInst()).uses_this_inst++;
        }
    }
    return ret;
}

bool RegAlloc::WasValueDefined(IR::Inst* inst) const {
    return inst->IsDefined();
}

void RegAlloc::DefineAsGuestRegister(IR::Inst* inst, size_t guest_reg) {
    ASSERT(!IsSomewhere(inst));
    inst->SetDefined();

    auto& info = gprs[HostRegisterOfGuest(guest_reg)];
    info.values.push_back(inst);
    info.expected_uses += inst->UseCount();
}

void RegAlloc::GuestRegisterChanges(int index) {
    sp_written |= index == host_stack_pointer;
    copy_of[index] = -1;
    constant_in[index] = std::nullopt;
    std::replace(copy_of.begin(), copy_of.end(), index, -1);
}

// One instruction instead of two where a guest register holds a constant nearby (addresses mostly do)
void RegAlloc::EmitConstant(int host_reg, u64 value) {
    const u32 low = value & 0xFFFF, high = static_cast<u32>(value >> 16);
    if (value <= 0xFFFF'FFFF && low != 0 && high != 0 && low != 0xFFFF && high != 0xFFFF) {
        for (int i = 0; i < 32; i++) {
            if (!constant_in[i]) {
                continue;
            }
            const s64 distance = static_cast<s64>(value) - *constant_in[i];
            if (distance > -0x1000 && distance < 0x1000) {
                const oaknut::WReg Wfrom{i}, Wto{host_reg};
                distance < 0 ? code.SUB(Wto, Wfrom, static_cast<u32>(-distance)) : code.ADD(Wto, Wfrom, static_cast<u32>(distance));
                return;
            }
        }
    }
    code.MOV(oaknut::XReg{host_reg}, value);
}

// The register gets a new value; what somebody still needs of the old one moves away.
void RegAlloc::VacateGuestRegister(int index) {
    ASSERT(!gprs[index].locked && !gprs[index].realized);
    if (gprs[index].values.empty()) {
        return;
    }
    // Maybe another guest register has it as well
    const auto copy = std::find(copy_of.begin(), copy_of.end(), index);
    if (const int same = copy != copy_of.end() ? static_cast<int>(copy - copy_of.begin()) : copy_of[index]; same >= 0 && !gprs[same].locked && !gprs[same].realized) {
        HostLocInfo& info = gprs[same];
        const HostLocInfo old = std::exchange(gprs[index], {});
        info.values.append(old.values);
        info.uses_this_inst += old.uses_this_inst;
        info.accumulated_uses += old.accumulated_uses;
        info.expected_uses += old.expected_uses;
        return;
    }
    const auto empty = std::find_if(gpr_order.begin(), gpr_order.end(), [&](int i) { return gprs[i].IsCompletelyEmpty(); });
    if (empty == gpr_order.end()) {
        SpillGpr(index);
        return;
    }
    code.MOV(oaknut::XReg{*empty}, oaknut::XReg{index});
    gprs[*empty] = std::exchange(gprs[index], {});
}

void RegAlloc::SetGuestRegister(size_t guest_reg, Argument& arg) {
    const int index = HostRegisterOfGuest(guest_reg);
    const oaknut::WReg Wguest{index};

    if (arg.IsImmediate()) {
        VacateGuestRegister(index);
        GuestRegisterChanges(index);
        EmitConstant(index, arg.GetImmediateU32());
        if (index != host_stack_pointer) {
            constant_in[index] = arg.GetImmediateU32();
        }
        return;
    }

    if (gprs[index].Contains(arg.value.GetInst())) {
        return;
    }
    VacateGuestRegister(index);
    GuestRegisterChanges(index);

    const HostLoc from = *ValueLocation(arg.value.GetInst());
    switch (from.kind) {
    case HostLoc::Kind::Gpr:
        code.MOV(Wguest, oaknut::WReg{from.index});
        if (HoldsGuestRegister(from.index)) {
            copy_of[index] = from.index;
            return;
        }
        break;
    case HostLoc::Kind::Fpr:
        code.FMOV(Wguest, oaknut::SReg{from.index});
        return;
    case HostLoc::Kind::Spill:
        code.LDR(Wguest, SP, spill_offset + from.index * spill_slot_size);
        break;
    case HostLoc::Kind::Flags:
        code.MRS(oaknut::XReg{index}, oaknut::SystemReg::NZCV);
        return;
    }
    gprs[index] = std::exchange(ValueInfo(from), {});
}

size_t RegAlloc::LowBits(const IR::Inst* value) const {
    switch (value->GetType()) {
    case IR::Type::U128:
        return only_lower_half && only_lower_half(value) ? 64 : 128;
    case IR::Type::U64:
        return 64;
    default:
        return 32;
    }
}

void RegAlloc::DefineAsGuestVector(IR::Inst* inst, size_t guest_q) {
    ASSERT(!IsSomewhere(inst));
    inst->SetDefined();

    auto& info = fprs[HostVectorOfGuest(guest_q)];
    info.values.push_back(inst);
    info.expected_uses += inst->UseCount();
}

void RegAlloc::GuestVectorChanges(int index) {
    vector_copy_of[index] = -1;
    std::replace(vector_copy_of.begin(), vector_copy_of.end(), index, -1);
}

// The register changes from this bit on; what somebody still needs of the old contents moves away.
void RegAlloc::VacateGuestVector(int index, size_t first_bit) {
    ASSERT(!fprs[index].locked && !fprs[index].realized);
    const auto& values = fprs[index].values;
    if (std::none_of(values.begin(), values.end(), [&](const IR::Inst* value) { return LowBits(value) > first_bit; })) {
        return;
    }
    const auto copy = std::find(vector_copy_of.begin(), vector_copy_of.end(), index);
    if (const int same = copy != vector_copy_of.end() ? static_cast<int>(copy - vector_copy_of.begin()) : vector_copy_of[index]; same >= 0 && !fprs[same].locked && !fprs[same].realized) {
        HostLocInfo& info = fprs[same];
        const HostLocInfo old = std::exchange(fprs[index], {});
        info.values.append(old.values);
        info.uses_this_inst += old.uses_this_inst;
        info.accumulated_uses += old.accumulated_uses;
        info.expected_uses += old.expected_uses;
        return;
    }
    const auto empty = std::find_if(fpr_order.begin(), fpr_order.end(), [&](int i) { return fprs[i].IsCompletelyEmpty(); });
    if (empty == fpr_order.end()) {
        SpillFpr(index);
        return;
    }
    code.MOV(oaknut::QReg{*empty}.B16(), oaknut::QReg{index}.B16());
    fprs[*empty] = std::exchange(fprs[index], {});
}

void RegAlloc::SetGuestVector(size_t guest_q, Argument& arg) {
    const int index = HostVectorOfGuest(guest_q);
    const oaknut::QReg Qguest{index};

    ASSERT(!arg.IsImmediate());
    if (fprs[index].Contains(arg.value.GetInst())) {
        return;
    }
    VacateGuestVector(index, 0);
    GuestVectorChanges(index);

    const HostLoc from = *ValueLocation(arg.value.GetInst());
    switch (from.kind) {
    case HostLoc::Kind::Fpr:
        code.MOV(Qguest.B16(), oaknut::QReg{from.index}.B16());
        if (HoldsGuestVector(from.index)) {
            vector_copy_of[index] = from.index;
            return;
        }
        break;
    case HostLoc::Kind::Spill:
        code.LDR(Qguest, SP, spill_offset + from.index * spill_slot_size);
        break;
    default:
        ASSERT_FALSE("A vector is in a wrong place");
    }
    fprs[index] = std::exchange(ValueInfo(from), {});
}

void RegAlloc::SetGuestVectorLane(size_t guest_q, size_t lane_bits, size_t lane, Argument& arg) {
    const int index = HostVectorOfGuest(guest_q);
    const oaknut::QReg Qguest{index};
    const u32 i = static_cast<u32>(lane);
    ASSERT(lane_bits == 32 || lane_bits == 64);

    if (!arg.IsImmediate() && lane == 0 && fprs[index].Contains(arg.value.GetInst())) {
        return;
    }
    VacateGuestVector(index, lane * lane_bits);
    GuestVectorChanges(index);

    const auto from_general = [&](int gpr) {
        lane_bits == 64 ? code.INS(Qguest.Delem()[i], oaknut::XReg{gpr}) : code.INS(Qguest.Selem()[i], oaknut::WReg{gpr});
    };
    const auto from_vector = [&](oaknut::QReg Qfrom) {
        lane_bits == 64 ? code.INS(Qguest.Delem()[i], Qfrom.Delem()[0]) : code.INS(Qguest.Selem()[i], Qfrom.Selem()[0]);
    };

    if (arg.IsImmediate()) {
        const u64 value = arg.value.GetImmediateAsU64();
        const auto known = lane_bits == 32 ? std::find(constant_in.begin(), constant_in.end(), std::optional<u32>{static_cast<u32>(value)}) : constant_in.end();
        if (value == 0) {
            from_general(31);
        } else if (known != constant_in.end()) {
            from_general(static_cast<int>(known - constant_in.begin()));
        } else {
            code.MOV(Xscratch0, value);
            from_general(Xscratch0.index());
        }
        return;
    }
    const HostLoc from = *ValueLocation(arg.value.GetInst());
    switch (from.kind) {
    case HostLoc::Kind::Gpr:
        from_general(from.index);
        break;
    case HostLoc::Kind::Fpr:
        from_vector(oaknut::QReg{from.index});
        break;
    case HostLoc::Kind::Spill:
        code.LDR(D0, SP, spill_offset + from.index * spill_slot_size);
        from_vector(Q0);
        break;
    case HostLoc::Kind::Flags:
        code.MRS(Xscratch0, oaknut::SystemReg::NZCV);
        from_general(Xscratch0.index());
        break;
    }
}

void RegAlloc::CopyLaneToGuest(size_t guest_q, size_t lane_bits, size_t lane, Argument& vector, size_t from_lane) {
    const int index = HostVectorOfGuest(guest_q);
    const auto copy = [&](oaknut::QReg Qfrom) {
        const oaknut::QReg Qguest{index};
        const u32 to = static_cast<u32>(lane), from = static_cast<u32>(from_lane);
        lane_bits == 64 ? code.INS(Qguest.Delem()[to], Qfrom.Delem()[from]) : code.INS(Qguest.Selem()[to], Qfrom.Selem()[from]);
    };
    // Within one register, and nobody needs its old contents after this
    if (const auto& info = fprs[index]; info.Contains(vector.value.GetInst()) && info.accumulated_uses + info.uses_this_inst == info.expected_uses) {
        GuestVectorChanges(index);
        copy(oaknut::QReg{index});
        return;
    }
    VacateGuestVector(index, lane * lane_bits);
    GuestVectorChanges(index);

    const HostLoc from = *ValueLocation(vector.value.GetInst());
    if (from.kind == HostLoc::Kind::Spill) {
        code.LDR(Q0, SP, spill_offset + from.index * spill_slot_size);
        copy(Q0);
        return;
    }
    ASSERT(from.kind == HostLoc::Kind::Fpr);
    copy(oaknut::QReg{from.index});
}

int RegAlloc::AllocateResultFpr(const IR::Inst* value) {
    for (const Hint& vector_hint : vector_hints) {
        if (vector_hint.inst != value) {
            continue;
        }
        auto& info = fprs[vector_hint.reg];
        if (info.IsCompletelyEmpty()) {
            GuestVectorChanges(vector_hint.reg);
            info.SetupLocation(value);
            return vector_hint.reg;
        }
        if (vector_hint.may_reuse_operand && !info.realized && info.accumulated_uses + info.uses_this_inst == info.expected_uses) {
            // The operands that live here end with this instruction
            GuestVectorChanges(vector_hint.reg);
            info.values.push_back(value);
            info.expected_uses += value->UseCount();
            info.realized = true;
            return vector_hint.reg;
        }
    }

    const int new_location_index = AllocateRegister(fprs, fpr_order);
    SpillFpr(new_location_index);
    fprs[new_location_index].SetupLocation(value);
    return new_location_index;
}

void RegAlloc::PrepareForGuestStateCall() {
    PrepareForCall();
    vector_copy_of.fill(-1);
    for (int i = 0; i < 32; i++) {
        if (HoldsGuestVector(i)) {
            SpillFpr(i);
        }
    }
    copy_of.fill(-1);
    constant_in.fill(std::nullopt);
    for (int i = 0; i < 32; i++) {
        if (HoldsGuestRegister(i)) {
            SpillGpr(i);
        }
    }
}

void RegAlloc::PrepareForCall(std::optional<Argument::copyable_reference> arg0, std::optional<Argument::copyable_reference> arg1, std::optional<Argument::copyable_reference> arg2, std::optional<Argument::copyable_reference> arg3) {
    fpsr_manager.Spill();
    SpillFlags();

    // TODO: Spill into callee-save registers

    for (int i = 0; i < 32; i++) {
        if (mcl::bit::get_bit(i, static_cast<u32>(ABI_CALLER_SAVE)) && !HoldsGuestRegister(i)) {
            SpillGpr(i);
        }
    }

    for (int i = 0; i < 32; i++) {
        if (mcl::bit::get_bit(i, static_cast<u32>(ABI_CALLER_SAVE >> 32)) && !HoldsGuestVector(i)) {
            SpillFpr(i);
        }
    }

    const std::array<std::optional<Argument::copyable_reference>, 4> args{arg0, arg1, arg2, arg3};

    // AAPCS64 Next General-purpose Register Number
    int ngrn = 0;
    // AAPCS64 Next SIMD and Floating-point Register Number
    int nsrn = 0;

    for (int i = 0; i < 4; i++) {
        if (args[i]) {
            if (args[i]->get().GetType() == IR::Type::U128) {
                ASSERT(fprs[nsrn].IsCompletelyEmpty());
                LoadCopyInto(args[i]->get().value, oaknut::QReg{nsrn});
                nsrn++;
            } else {
                ASSERT(gprs[ngrn].IsCompletelyEmpty());
                LoadCopyInto(args[i]->get().value, oaknut::XReg{ngrn});
                ngrn++;
            }
        } else {
            // Gaps are assumed to be in general-purpose registers
            // TODO: should there be a separate list passed for FPRs instead?
            ngrn++;
        }
    }
}

bool RegAlloc::IsLastUse(const Argument& arg) {
    return !arg.value.IsImmediate() && ValueInfo(arg.value.GetInst()).IsOneRemainingUse();
}

void RegAlloc::DefineAsExisting(IR::Inst* inst, Argument& arg) {
    ASSERT(!IsSomewhere(inst));
    inst->SetDefined();

    if (arg.value.IsImmediate()) {
        inst->ReplaceUsesWith(arg.value);
        return;
    }

    auto& info = ValueInfo(arg.value.GetInst());
    info.values.push_back(inst);
    info.expected_uses += inst->UseCount();
}

void RegAlloc::DefineAsRegister(IR::Inst* inst, oaknut::Reg reg) {
    ASSERT(!IsSomewhere(inst));
    inst->SetDefined();

    auto& info = reg.is_vector() ? fprs[reg.index()] : gprs[reg.index()];
    ASSERT(info.IsCompletelyEmpty());
    info.values.push_back(inst);
    info.expected_uses += inst->UseCount();
}

void RegAlloc::UpdateAllUses() {
    for (auto& gpr : gprs) {
        gpr.UpdateUses();
    }
    for (auto& fpr : fprs) {
        fpr.UpdateUses();
    }
    flags.UpdateUses();
    std::for_each(spills.begin(), SpillsEnd(), [](HostLocInfo& spill) { spill.UpdateUses(); });
}

void RegAlloc::AssertAllUnlocked() const {
    const auto is_unlocked = [](const auto& i) { return !i.locked && !i.realized; };
    ASSERT(std::all_of(gprs.begin(), gprs.end(), is_unlocked));
    ASSERT(std::all_of(fprs.begin(), fprs.end(), is_unlocked));
    ASSERT(is_unlocked(flags));
    ASSERT(std::all_of(spills.begin(), SpillsEnd(), is_unlocked));
}

void RegAlloc::AssertNoMoreUses() const {
    const auto is_empty = [](const auto& i) { return i.IsCompletelyEmpty(); };
    ASSERT(std::all_of(gprs.begin(), gprs.end(), is_empty));
    ASSERT(std::all_of(fprs.begin(), fprs.end(), is_empty));
    ASSERT(is_empty(flags));
    ASSERT(std::all_of(spills.begin(), SpillsEnd(), is_empty));
}

void RegAlloc::EmitVerboseDebuggingOutput() {
    const auto do_location = [&](HostLocInfo& info, HostLocType type, size_t index) {
        using namespace oaknut::util;
        for (const IR::Inst* value : info.values) {
            code.MOV(X0, SP);
            code.MOV(X1, static_cast<u64>(type));
            code.MOV(X2, index);
            code.MOV(X3, value->GetName());
            code.MOV(X4, static_cast<u64>(value->GetType()));
            code.MOV(Xscratch0, mcl::bit_cast<u64>(&PrintVerboseDebuggingOutputLine));
            code.BLR(Xscratch0);
        }
    };

    for (size_t i = 0; i < gprs.size(); i++) {
        do_location(gprs[i], HostLocType::X, i);
    }
    for (size_t i = 0; i < fprs.size(); i++) {
        do_location(fprs[i], HostLocType::Q, i);
    }
    do_location(flags, HostLocType::Nzcv, 0);
    for (size_t i = 0; i < spills.size(); i++) {
        do_location(spills[i], HostLocType::Spill, i);
    }
}

// The constant of FMOV that gives these bits: abcdefgh -> aBbbbbcd efgh0000 0..0
static std::optional<oaknut::FImm8> FloatConstant(u32 bits) {
    const u32 exponent = (bits >> 25) & 0x3F;
    if ((bits & 0x7'FFFF) != 0 || (exponent != 0x1F && exponent != 0x20)) {
        return std::nullopt;
    }
    return oaknut::FImm8{static_cast<u8>((bits >> 24 & 0x80) | (exponent == 0x1F ? 0x40 : 0) | (bits >> 19 & 0x3F))};
}

void RegAlloc::EmitVectorConstant(int index, u64 value) {
    if (value == 0) {
        code.MOVI(oaknut::DReg{index}, oaknut::RepImm{0});
        return;
    }
    if (value <= 0xFFFF'FFFF) {
        if (const auto constant = FloatConstant(static_cast<u32>(value))) {
            code.FMOV(oaknut::SReg{index}, *constant);
            return;
        }
        for (int i = 0; i < 32; i++) {
            if (constant_in[i] && *constant_in[i] == value) {
                code.FMOV(oaknut::SReg{index}, oaknut::WReg{i});
                return;
            }
        }
    }
    code.MOV(Xscratch0, value);
    code.FMOV(oaknut::DReg{index}, Xscratch0);
}

template<HostLoc::Kind kind>
int RegAlloc::GenerateImmediate(const IR::Value& value) {
    ASSERT(value.GetType() != IR::Type::U1);
    if constexpr (kind == HostLoc::Kind::Gpr) {
        const u64 constant = value.GetImmediateAsU64();
        if (zero_register_allowed && constant == 0) {
            return 31;
        }
        for (int i = 0; i < 32; i++) {
            if (constant_in[i] && *constant_in[i] == constant && !gprs[i].locked && !gprs[i].realized) {
                gprs[i].realized = true;
                return i;
            }
        }

        const int new_location_index = AllocateRegister(gprs, gpr_order);
        SpillGpr(new_location_index);
        gprs[new_location_index].SetupScratchLocation();

        EmitConstant(new_location_index, constant);

        return new_location_index;
    } else if constexpr (kind == HostLoc::Kind::Fpr) {
        const int new_location_index = AllocateRegister(fprs, fpr_order);
        SpillFpr(new_location_index);
        fprs[new_location_index].SetupScratchLocation();

        EmitVectorConstant(new_location_index, value.GetImmediateAsU64());

        return new_location_index;
    } else if constexpr (kind == HostLoc::Kind::Flags) {
        SpillFlags();
        flags.SetupScratchLocation();

        code.MOV(Xscratch0, value.GetImmediateAsU64());
        code.MSR(oaknut::SystemReg::NZCV, Xscratch0);

        return 0;
    } else {
        static_assert(Common::always_false_v<mcl::mp::lift_value<kind>>);
    }
}

template<HostLoc::Kind required_kind>
int RegAlloc::RealizeReadImpl(const IR::Value& value) {
    if (value.IsImmediate()) {
        return GenerateImmediate<required_kind>(value);
    }

    const auto current_location = ValueLocation(value.GetInst());
    ASSERT(current_location);

    if (current_location->kind == required_kind) {
        ValueInfo(*current_location).realized = true;
        return current_location->index;
    }

    if constexpr (required_kind == HostLoc::Kind::Gpr) {
        // Other values live in the same vector: it stays where it is
        if (current_location->kind == HostLoc::Kind::Fpr && (HoldsGuestVector(current_location->index) || ValueInfo(*current_location).values.size() > 1)) {
            const int copy = AllocateRegister(gprs, gpr_order);
            SpillGpr(copy);
            gprs[copy].SetupScratchLocation();
            LoadCopyInto(value, oaknut::XReg{copy});
            return copy;
        }
    }

    ASSERT(!ValueInfo(*current_location).realized);
    ASSERT(ValueInfo(*current_location).locked);

    if constexpr (required_kind == HostLoc::Kind::Gpr) {
        const int new_location_index = AllocateRegister(gprs, gpr_order);
        SpillGpr(new_location_index);

        switch (current_location->kind) {
        case HostLoc::Kind::Gpr:
            ASSERT_FALSE("Logic error");
            break;
        case HostLoc::Kind::Fpr:
            if (value.GetType() == IR::Type::U64) {
                code.FMOV(oaknut::XReg{new_location_index}, oaknut::DReg{current_location->index});
            } else {
                // there may be other values above it
                code.FMOV(oaknut::WReg{new_location_index}, oaknut::SReg{current_location->index});
            }
            break;
        case HostLoc::Kind::Spill:
            code.LDR(oaknut::XReg{new_location_index}, SP, spill_offset + current_location->index * spill_slot_size);
            break;
        case HostLoc::Kind::Flags:
            code.MRS(oaknut::XReg{new_location_index}, oaknut::SystemReg::NZCV);
            break;
        }

        gprs[new_location_index] = std::exchange(ValueInfo(*current_location), {});
        gprs[new_location_index].realized = true;
        return new_location_index;
    } else if constexpr (required_kind == HostLoc::Kind::Fpr) {
        const int new_location_index = AllocateRegister(fprs, fpr_order);
        SpillFpr(new_location_index);

        switch (current_location->kind) {
        case HostLoc::Kind::Gpr:
            code.FMOV(oaknut::DReg{new_location_index}, oaknut::XReg{current_location->index});
            break;
        case HostLoc::Kind::Fpr:
            ASSERT_FALSE("Logic error");
            break;
        case HostLoc::Kind::Spill:
            code.LDR(oaknut::QReg{new_location_index}, SP, spill_offset + current_location->index * spill_slot_size);
            break;
        case HostLoc::Kind::Flags:
            ASSERT_FALSE("Moving from flags into fprs is not currently supported");
            break;
        }

        fprs[new_location_index] = std::exchange(ValueInfo(*current_location), {});
        fprs[new_location_index].realized = true;
        return new_location_index;
    } else if constexpr (required_kind == HostLoc::Kind::Flags) {
        ASSERT_FALSE("A simple read from flags is likely a logic error.");
    } else {
        static_assert(Common::always_false_v<mcl::mp::lift_value<required_kind>>);
    }
}

template<HostLoc::Kind kind>
int RegAlloc::RealizeWriteImpl(const IR::Inst* value) {
    ASSERT(!IsSomewhere(value));
    value->SetDefined();

    if constexpr (kind == HostLoc::Kind::Gpr) {
        return AllocateResultGpr(value);
    } else if constexpr (kind == HostLoc::Kind::Fpr) {
        return AllocateResultFpr(value);
    } else if constexpr (kind == HostLoc::Kind::Flags) {
        SpillFlags();
        flags.SetupLocation(value);
        return 0;
    } else {
        static_assert(Common::always_false_v<mcl::mp::lift_value<kind>>);
    }
}

bool RegAlloc::IsNextInGuestVector(const IR::Inst* value, int index) const {
    return vector_hints[0].inst == value && vector_hints[0].reg == index;
}

bool RegAlloc::BecomesResult(const Argument& arg, const IR::Inst* result) const {
    const auto from = arg.IsImmediate() ? std::nullopt : ValueLocation(arg.value.GetInst());
    if (!from || from->kind != HostLoc::Kind::Fpr || !IsNextInGuestVector(result, from->index)) {
        return false;
    }
    const HostLocInfo& info = fprs[from->index];
    return info.IsOneRemainingUse() && info.locked == 0 && !info.realized;
}

template<HostLoc::Kind kind>
int RegAlloc::RealizeReadWriteImpl(const IR::Value& read_value, const IR::Inst* write_value) {
    write_value->SetDefined();

    if constexpr (kind == HostLoc::Kind::Fpr) {
        // The operand ends here: its register becomes the result. That of a guest register only if that is what comes next into it.
        if (const auto from = read_value.IsImmediate() ? std::nullopt : ValueLocation(read_value.GetInst()); from && from->kind == kind) {
            HostLocInfo& info = fprs[from->index];
            const bool allowed = !HoldsGuestVector(from->index) || IsNextInGuestVector(write_value, from->index);
            if (allowed && info.IsOneRemainingUse() && info.locked == 1 && !info.realized) {
                if (HoldsGuestVector(from->index)) {
                    GuestVectorChanges(from->index);
                }
                info.values.push_back(write_value);
                info.expected_uses += write_value->UseCount();
                info.realized = true;
                return from->index;
            }
        }
    }

    const int write_loc = RealizeWriteImpl<kind>(write_value);

    if constexpr (kind == HostLoc::Kind::Gpr) {
        LoadCopyInto(read_value, oaknut::XReg{write_loc});
        return write_loc;
    } else if constexpr (kind == HostLoc::Kind::Fpr) {
        LoadCopyInto(read_value, oaknut::QReg{write_loc});
        return write_loc;
    } else if constexpr (kind == HostLoc::Kind::Flags) {
        ASSERT_FALSE("Incorrect function for ReadWrite of flags");
    } else {
        static_assert(Common::always_false_v<mcl::mp::lift_value<kind>>);
    }
}

template int RegAlloc::RealizeReadImpl<HostLoc::Kind::Gpr>(const IR::Value& value);
template int RegAlloc::RealizeReadImpl<HostLoc::Kind::Fpr>(const IR::Value& value);
template int RegAlloc::RealizeReadImpl<HostLoc::Kind::Flags>(const IR::Value& value);
template int RegAlloc::RealizeWriteImpl<HostLoc::Kind::Gpr>(const IR::Inst* value);
template int RegAlloc::RealizeWriteImpl<HostLoc::Kind::Fpr>(const IR::Inst* value);
template int RegAlloc::RealizeWriteImpl<HostLoc::Kind::Flags>(const IR::Inst* value);
template int RegAlloc::RealizeReadWriteImpl<HostLoc::Kind::Gpr>(const IR::Value&, const IR::Inst*);
template int RegAlloc::RealizeReadWriteImpl<HostLoc::Kind::Fpr>(const IR::Value&, const IR::Inst*);
template int RegAlloc::RealizeReadWriteImpl<HostLoc::Kind::Flags>(const IR::Value&, const IR::Inst*);

int RegAlloc::AllocateRegister(const std::array<HostLocInfo, 32>& regs, std::span<const int> order) const {
    const auto empty = std::find_if(order.begin(), order.end(), [&](int i) { return regs[i].IsCompletelyEmpty(); });
    if (empty != order.end()) {
        return *empty;
    }

    for (size_t i = 0; i < order.size(); i++) {
        const int candidate = order[next_victim++ % order.size()];
        if (regs[candidate].MaybeAllocatable()) {
            return candidate;
        }
    }
    ASSERT_FALSE("All registers are in use by one instruction");
}

int RegAlloc::AllocateResultGpr(const IR::Inst* value) {
    for (const auto& [hint_inst, hint_reg, hint_may_reuse_operand] : hints) {
        if (value != hint_inst) {
            continue;
        }
        auto& info = gprs[hint_reg];
        if (info.IsCompletelyEmpty()) {
            GuestRegisterChanges(hint_reg);
            info.SetupLocation(value);
            return hint_reg;
        }
        if (hint_may_reuse_operand && !info.realized && info.accumulated_uses + info.uses_this_inst == info.expected_uses) {
            // The operands that live here end with this instruction
            GuestRegisterChanges(hint_reg);
            info.values.push_back(value);
            info.expected_uses += value->UseCount();
            info.realized = true;
            return hint_reg;
        }
    }

    const int new_location_index = AllocateRegister(gprs, gpr_order);
    SpillGpr(new_location_index);
    gprs[new_location_index].SetupLocation(value);
    return new_location_index;
}

void RegAlloc::SpillGpr(int index) {
    ASSERT(!gprs[index].locked && !gprs[index].realized);
    if (gprs[index].values.empty()) {
        return;
    }
    const int new_location_index = FindFreeSpill();
    code.STR(oaknut::XReg{index}, SP, spill_offset + new_location_index * spill_slot_size);
    spills_used = std::max<size_t>(spills_used, new_location_index + 1);
    spills[new_location_index] = std::exchange(gprs[index], {});
}

void RegAlloc::SpillFpr(int index) {
    ASSERT(!fprs[index].locked && !fprs[index].realized);
    if (fprs[index].values.empty()) {
        return;
    }
    const int new_location_index = FindFreeSpill();
    code.STR(oaknut::QReg{index}, SP, spill_offset + new_location_index * spill_slot_size);
    spills_used = std::max<size_t>(spills_used, new_location_index + 1);
    spills[new_location_index] = std::exchange(fprs[index], {});
}

void RegAlloc::ReadWriteFlags(Argument& read, IR::Inst* write) {
    if (write) {
        write->SetDefined();
    }

    before_flags_change(std::nullopt);

    const auto current_location = ValueLocation(read.value.GetInst());
    ASSERT(current_location);

    if (current_location->kind == HostLoc::Kind::Flags) {
        if (!flags.IsOneRemainingUse()) {
            SpillFlags();
        } else if (write) {
            // the new value takes its place
            flags = {};
        }
    } else if (current_location->kind == HostLoc::Kind::Gpr) {
        if (!flags.values.empty()) {
            SpillFlags();
        }
        code.MSR(oaknut::SystemReg::NZCV, oaknut::XReg{current_location->index});
    } else if (current_location->kind == HostLoc::Kind::Spill) {
        if (!flags.values.empty()) {
            SpillFlags();
        }
        code.LDR(Wscratch0, SP, spill_offset + current_location->index * spill_slot_size);
        code.MSR(oaknut::SystemReg::NZCV, Xscratch0);
    } else {
        ASSERT_FALSE("Invalid current location for flags");
    }

    if (write) {
        flags.SetupLocation(write);
        flags.realized = false;
    }
}

void RegAlloc::SpillFlags() {
    ASSERT(!flags.locked && !flags.realized);
    if (flags.values.empty()) {
        before_flags_change(std::nullopt);
        return;
    }
    const int new_location_index = AllocateRegister(gprs, gpr_order);
    SpillGpr(new_location_index);
    code.MRS(oaknut::XReg{new_location_index}, oaknut::SystemReg::NZCV);
    gprs[new_location_index] = std::exchange(flags, {});
    before_flags_change(oaknut::WReg{new_location_index});
}

bool RegAlloc::DefineInFlags(IR::Inst* inst) {
    if (!flags.values.empty()) {
        return false;
    }
    inst->SetDefined();
    flags.SetupLocation(inst);
    flags.realized = false;
    return true;
}

int RegAlloc::FindFreeSpill() const {
    const auto iter = std::find_if(spills.begin(), spills.end(), [](const HostLocInfo& info) { return info.values.empty(); });
    ASSERT_MSG(iter != spills.end(), "All spill locations are full");
    return static_cast<int>(iter - spills.begin());
}

void RegAlloc::LoadCopyInto(const IR::Value& value, oaknut::XReg reg) {
    if (value.IsImmediate()) {
        code.MOV(reg, value.GetImmediateAsU64());
        return;
    }

    const auto current_location = ValueLocation(value.GetInst());
    ASSERT(current_location);
    switch (current_location->kind) {
    case HostLoc::Kind::Gpr:
        if (current_location->index != reg.index()) {
            code.MOV(reg, oaknut::XReg{current_location->index});
        }
        break;
    case HostLoc::Kind::Fpr:
        if (value.GetType() == IR::Type::U64) {
            code.FMOV(reg, oaknut::DReg{current_location->index});
        } else {
            code.FMOV(reg.toW(), oaknut::SReg{current_location->index});
        }
        break;
    case HostLoc::Kind::Spill:
        code.LDR(reg, SP, spill_offset + current_location->index * spill_slot_size);
        break;
    case HostLoc::Kind::Flags:
        code.MRS(reg, oaknut::SystemReg::NZCV);
        break;
    }
}

void RegAlloc::LoadCopyInto(const IR::Value& value, oaknut::QReg reg) {
    if (value.IsImmediate()) {
        code.MOV(Xscratch0, value.GetImmediateAsU64());
        code.FMOV(reg.toD(), Xscratch0);
        return;
    }

    const auto current_location = ValueLocation(value.GetInst());
    ASSERT(current_location);
    switch (current_location->kind) {
    case HostLoc::Kind::Gpr:
        code.FMOV(reg.toD(), oaknut::XReg{current_location->index});
        break;
    case HostLoc::Kind::Fpr:
        code.MOV(reg.B16(), oaknut::QReg{current_location->index}.B16());
        break;
    case HostLoc::Kind::Spill:
        // TODO: Minimize move size to max value width
        code.LDR(reg, SP, spill_offset + current_location->index * spill_slot_size);
        break;
    case HostLoc::Kind::Flags:
        ASSERT_FALSE("Moving from flags into fprs is not currently supported");
        break;
    }
}

// A value is in one place at a time. All of them as one number: the registers, the vectors, the flags, the spill slots.
const HostLocInfo& RegAlloc::InfoAt(size_t place) const {
    if (place < 32) {
        return gprs[place];
    }
    if (place < 64) {
        return fprs[place - 32];
    }
    return place == 64 ? flags : spills[place - 65];
}

std::optional<size_t> RegAlloc::PlaceOf(const IR::Inst* value) const {
    static_assert(65 + SpillCount <= 256);
    if (InfoAt(value->Place()).Contains(value)) {
        return value->Place();
    }
    for (size_t place = 0; place < 65 + spills_used; place++) {
        if (InfoAt(place).Contains(value)) {
            value->SetPlace(static_cast<unsigned char>(place));
            return place;
        }
    }
    return std::nullopt;
}

// To look for a value that is nowhere takes longest, and every new one is asked about: nothing gets a place before it is defined
bool RegAlloc::IsSomewhere(const IR::Inst* value) const {
    return value->IsDefined() && PlaceOf(value).has_value();
}

std::optional<HostLoc> RegAlloc::ValueLocation(const IR::Inst* value) const {
    const auto found = PlaceOf(value);
    if (!found) {
        return std::nullopt;
    }
    const int place = static_cast<int>(*found);
    if (place < 32) {
        return HostLoc{HostLoc::Kind::Gpr, place};
    }
    if (place < 64) {
        return HostLoc{HostLoc::Kind::Fpr, place - 32};
    }
    return place == 64 ? HostLoc{HostLoc::Kind::Flags, 0} : HostLoc{HostLoc::Kind::Spill, place - 65};
}

HostLocInfo& RegAlloc::ValueInfo(HostLoc host_loc) {
    switch (host_loc.kind) {
    case HostLoc::Kind::Gpr:
        return gprs[static_cast<size_t>(host_loc.index)];
    case HostLoc::Kind::Fpr:
        return fprs[static_cast<size_t>(host_loc.index)];
    case HostLoc::Kind::Flags:
        return flags;
    case HostLoc::Kind::Spill:
        return spills[static_cast<size_t>(host_loc.index)];
    }
    ASSERT_FALSE("RegAlloc::ValueInfo: Invalid HostLoc::Kind");
}

HostLocInfo& RegAlloc::ValueInfo(const IR::Inst* value) {
    const auto place = PlaceOf(value);
    ASSERT_MSG(place, "RegAlloc::ValueInfo: Value not found");
    return const_cast<HostLocInfo&>(InfoAt(*place));
}

}  // namespace Dynarmic::Backend::Arm64
