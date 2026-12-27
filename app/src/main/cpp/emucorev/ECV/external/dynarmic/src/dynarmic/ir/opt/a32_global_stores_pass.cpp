/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <mcl/stdint.hpp>

#include "dynarmic/ir/acc_type.h"
#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/opcodes.h"
#include "dynarmic/ir/opt/passes.h"

namespace Dynarmic::Optimization {

namespace {

// Programs lie between these; offsets of fields stay far below, and a step back (minus 4 as an addition) far above
bool IsAddress(const IR::Value value) {
    return value.IsImmediate() && value.GetU32() >= 0x80000000 && value.GetU32() < 0xF0000000;
}

// The address of a variable of the program itself: a constant, or an entry of a table at a constant address
bool IsGlobal(const IR::Value address, const int additions = 3) {
    if (address.IsImmediate()) {
        return IsAddress(address);
    }
    const IR::Inst* const inst = address.GetInst();
    if (additions == 0) {
        return false;
    }
    if (inst->GetOpcode() == IR::Opcode::Identity) {
        return IsGlobal(inst->GetArg(0), additions - 1);
    }
    return inst->GetOpcode() == IR::Opcode::Add32 && (IsGlobal(inst->GetArg(0), additions - 1) || IsGlobal(inst->GetArg(1), additions - 1));
}

bool IsPlainStore(const IR::Inst& inst) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::A32WriteMemory8:
    case IR::Opcode::A32WriteMemory16:
    case IR::Opcode::A32WriteMemory32:
    case IR::Opcode::A32WriteMemory64: {
        const IR::AccType acc_type = inst.GetArg(3).GetAccType();
        return acc_type != IR::AccType::ORDERED && acc_type != IR::AccType::ORDEREDRW && acc_type != IR::AccType::LIMITEDORDERED;
    }
    default:
        return false;
    }
}

}  // namespace

// The console shows the stores of one core to the others in the order of the program, and games lean on it: they fill in a message and then set
// "it is there" without a barrier. Our cores may show the second store first; the loading of Jak 1 lost a message that way and never ended.
void A32OrderGlobalStores(IR::Block& block) {
    const IR::Inst* behind_barrier = nullptr;
    for (auto iter = block.begin(); iter != block.end(); ++iter) {
        if (!IsPlainStore(*iter) || !IsGlobal(iter->GetArg(1))) {
            continue;
        }
        // The words of one instruction (STM, STRD) have no order among themselves
        if (!behind_barrier || behind_barrier->GetArg(0).GetImmediateAsU64() != iter->GetArg(0).GetImmediateAsU64()) {
            block.PrependNewInst(iter, IR::Opcode::A32StoreBarrier, {});
        }
        behind_barrier = &*iter;
    }
}

}  // namespace Dynarmic::Optimization
