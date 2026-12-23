/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <utility>
#include <vector>

#include <mcl/stdint.hpp>

namespace Dynarmic::IR {
class Block;
class Inst;
}  // namespace Dynarmic::IR

namespace Dynarmic::Backend::Arm64 {

// ARM code reads and writes at [register, #offset] nearly everywhere. The host can do that in one instruction as well if it has a host
// pointer for the register. So where a block makes several accesses around one guest address, it computes the pointer once and the additions
// for the single addresses disappear. The offsets may lead out of the 4 GiB of the guest: this needs memory around them that always faults
// (UserConfig::fastmem_has_guards); the way behind a fault computes the address like the guest does.
struct GuestPointers {
    std::vector<const IR::Inst*> pointers;                  // Identity instructions whose result is the host pointer for their operand
    std::vector<std::pair<const IR::Inst*, s32>> accesses;  // accesses whose address operand is a pointer or SP, with the offset to add

    std::vector<std::pair<const IR::Inst*, IR::Inst*>> pairs;  // neighbours in memory and in the block: one LDP or STP does both

    IR::Inst* SecondOfPair(const IR::Inst* first) const;
    bool IsPointer(const IR::Inst* inst) const;
    const s32* OffsetOf(const IR::Inst* access) const;
};

// How far the offsets of accesses may go beyond the memory of the guest
constexpr size_t guest_pointer_reach = 0x8000;

// STRD, LDRD and their like as two words: these find their neighbours, and nothing has to be put together or taken apart
void SplitDoublewords(IR::Block& block);

// sp_is_pointer: see guest_registers.h. may_access: whether the memory instruction may take a pointer.
template<typename MayAccess>
GuestPointers UseGuestPointers(IR::Block& block, bool sp_is_pointer, MayAccess may_access);

namespace detail {
struct PointerAccess {
    IR::Inst* inst;
    int size;  // in bytes
};
GuestPointers UseGuestPointers(IR::Block& block, bool sp_is_pointer, std::vector<PointerAccess> accesses);
int PointerAccessSize(const IR::Inst& inst);  // 0: no plain access
std::vector<IR::Inst*> InstructionsOf(IR::Block& block);
}  // namespace detail

template<typename MayAccess>
GuestPointers UseGuestPointers(IR::Block& block, bool sp_is_pointer, MayAccess may_access) {
    std::vector<detail::PointerAccess> accesses;
    for (IR::Inst* const inst : detail::InstructionsOf(block)) {
        if (const int size = detail::PointerAccessSize(*inst); size != 0 && may_access(inst)) {
            accesses.push_back({inst, size});
        }
    }
    return accesses.empty() ? GuestPointers{} : detail::UseGuestPointers(block, sp_is_pointer, std::move(accesses));
}

}  // namespace Dynarmic::Backend::Arm64
