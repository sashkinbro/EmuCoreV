/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include <oaknut/oaknut.hpp>

#include "dynarmic/backend/arm64/emit_arm64.h"
#include "dynarmic/backend/arm64/guest_pointers.h"
#include "dynarmic/backend/arm64/reg_alloc.h"
#include "dynarmic/common/fp/fpcr.h"
#include "dynarmic/ir/basic_block.h"

namespace Dynarmic::IR {
class Block;
}  // namespace Dynarmic::IR

namespace Dynarmic::Backend::Arm64 {

struct EmitConfig;
class FastmemManager;
class FpsrManager;

using SharedLabel = std::shared_ptr<oaknut::Label>;

inline SharedLabel GenSharedLabel() {
    return std::make_shared<oaknut::Label>();
}

struct EmitContext {
    IR::Block& block;
    RegAlloc& reg_alloc;
    const EmitConfig& conf;
    EmittedBlockInfo& ebi;
    FpsrManager& fpsr;
    FastmemManager& fastmem;

    std::vector<std::function<void()>> deferred_emits;

    // Where the flags of the guest are right now: the NZCV bits of the host that are the guest's, and whether the state has all of them.
    // Neither means that nobody needs them. The register allocator tells before it lets anybody change the flags of the host.
    u32 host_flags_valid = 0;
    bool flags_in_state = true;
    const IR::Inst* current_inst = nullptr;

    // The check bit is not in the stack frame but follows from this register, for the terminal of the block
    std::optional<oaknut::WReg> check_bit_reg;
    bool check_bit_set_if_zero = false;

    // The block that will be emitted right behind this one, and where the usual way of this one ends if it just goes on there
    std::optional<IR::LocationDescriptor> block_behind;
    std::ptrdiff_t falls_through_at = -1;
    bool emitting_usual_way = true;

    // The block is a guest call that returns here (PushRSB): its terminal calls with BL and has the way back behind it
    std::optional<IR::LocationDescriptor> call_returns_to;
    // The instructions of the block have already emitted its end
    bool terminal_emitted = false;

    GuestPointers guest_pointers;

    // Nobody looks at the upper half, and the instruction has a form for the lower half: that is emitted, and it clears the upper one
    bool EmitsLowerForm(const IR::Inst* inst) const;

    // Values that only go to memory (A32WriteMemory8/16), and those that only go to extended registers and floating point instructions
    std::vector<const IR::Inst*> only_stored, only_to_extended_registers;
    // 32-bit values that only go to R0-R14
    std::vector<const IR::Inst*> only_to_guest_registers;
    bool OnlyToGuestRegisters(const IR::Inst* inst) const { return std::find(only_to_guest_registers.begin(), only_to_guest_registers.end(), inst) != only_to_guest_registers.end(); }
    // Vectors nobody looks at the upper half of
    std::vector<const IR::Inst*> only_lower;
    bool OnlyLower(const IR::Inst* inst) const { return std::find(only_lower.begin(), only_lower.end(), inst) != only_lower.end(); }
    // Bytes and halfwords from memory that are only wanted with their sign: LDRSB and LDRSH extend them
    std::vector<const IR::Inst*> signed_reads;
    bool SignedRead(const IR::Inst* inst) const { return std::find(signed_reads.begin(), signed_reads.end(), inst) != signed_reads.end(); }
    // Overflows that only make the Q flag sticky
    std::vector<const IR::Inst*> overflows_to_q;
    bool OverflowToQ(const IR::Inst* inst) const { return std::find(overflows_to_q.begin(), overflows_to_q.end(), inst) != overflows_to_q.end(); }
    bool OnlyStored(const IR::Inst* inst) const { return std::find(only_stored.begin(), only_stored.end(), inst) != only_stored.end(); }
    bool OnlyToExtendedRegisters(const IR::Inst* inst) const { return std::find(only_to_extended_registers.begin(), only_to_extended_registers.end(), inst) != only_to_extended_registers.end(); }

    // The mode the FPU is in, if it is not that of the guest. Most NEON instructions want the standard one whatever the guest has set, and
    // a switch costs more than the instruction: it stays until something needs the other mode. Blocks begin and end with the guest's.
    std::optional<u32> other_fpcr;

    FP::FPCR FPCR(bool fpcr_controlled = true) const {
        const FP::FPCR fpcr = conf.descriptor_to_fpcr(block.Location());
        return fpcr_controlled ? fpcr : fpcr.ASIMDStandardValue();
    }
};

// Puts the FPU into this mode, if it is not in it
void EmitUseFPCR(oaknut::CodeGenerator& code, EmitContext& ctx, FP::FPCR fpcr);
// The flags of the guest into the state, if they are not there
void EmitStoreGuestFlags(oaknut::CodeGenerator& code, EmitContext& ctx, std::optional<oaknut::WReg> Wnzcv = std::nullopt);
// The flags of the guest that the condition reads into the flags of the host, if they are not there. No value may be in the flags then.
bool HostFlagsAreGood(const EmitContext& ctx, IR::Cond cond);
void EmitLoadGuestFlags(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Cond cond);
// The condition says whether the instruction has overflowed: to the register of the overflow, or, if it only goes to the Q flag, there.
// That happens rarely: only the branch is on the way.
void EmitOverflow(oaknut::CodeGenerator& code, EmitContext& ctx, IR::Inst* overflow_inst, oaknut::Cond cond);
// All that anybody does with this carry flag is to add it (which looks at nothing but the C flag of a NZCV)
bool OnlyCarriesIn(const EmitContext& ctx, const IR::Inst* value);
// What the next block expects
void EmitFlagsForNextBlock(oaknut::CodeGenerator& code, EmitContext& ctx);

}  // namespace Dynarmic::Backend::Arm64
