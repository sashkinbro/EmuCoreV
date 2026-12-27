/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <boost/variant/get.hpp>
#include <mcl/iterator/reverse.hpp>

#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/opcodes.h"
#include "dynarmic/ir/opt/passes.h"
#include "dynarmic/ir/terminal.h"

namespace Dynarmic::Optimization {

// A port of a game keeps "while (register of the old console & busy)" with a constant for the register (Jak 3): there is only one way to go
void KnownBranch(IR::Block& block) {
    const IR::Term::Terminal terminal = block.GetTerminal();
    const auto* const branch = boost::get<IR::Term::CheckBit>(&terminal);
    if (!branch) {
        return;
    }
    for (IR::Inst& inst : mcl::iterator::reverse(block)) {
        if (inst.GetOpcode() != IR::Opcode::A32SetCheckBit) {
            continue;
        }
        if (inst.GetArg(0).IsImmediate()) {
            const bool taken = inst.GetArg(0).GetU1();
            inst.Invalidate();
            block.ReplaceTerminal(taken ? branch->then_ : branch->else_);
        }
        return;
    }
}

}  // namespace Dynarmic::Optimization
