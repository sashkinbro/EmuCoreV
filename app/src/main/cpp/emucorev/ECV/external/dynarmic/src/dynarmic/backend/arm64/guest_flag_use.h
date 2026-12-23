/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include <mcl/stdint.hpp>
#include <tsl/robin_map.h>

#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/location_descriptor.h"

namespace Dynarmic::Backend::Arm64 {

// Which of the NZCV flags (as the mask they have in the CPSR) the code of the guest may still read. Compilers set flags with nearly every
// Thumb instruction and look at few of them, so a block looks ahead into the blocks behind it and does not produce what nobody reads.
class GuestFlagUse {
public:
    // First and one past the last guest address of the code an answer depends on
    using LookedAt = std::vector<std::pair<u32, u32>>;

    // translate: nothing if there is no code to read
    explicit GuestFlagUse(std::function<std::optional<IR::Block>(IR::LocationDescriptor)> translate)
            : translate(std::move(translate)) {}

    // The flags somebody may read once the block is over
    u32 LiveBehind(const IR::Block& block, LookedAt& looked_at);

    // Whether functions end the life of the flags (UserConfig::flags_end_with_functions)
    void SetEndWithFunctions(bool value) {
        end_with_functions = value;
        Clear();
    }
    bool EndWithFunctions() const { return end_with_functions; }
    // The block calls something, and the code behind that surely reads flags it has not set
    bool ReadsFlagsOfCallee(const IR::Block& block, LookedAt& looked_at);

    void Clear() { blocks.clear(); }

private:
    struct Summary {
        u32 reads;   // before the block writes them
        u32 writes;  // always written
        u32 begin, end;
        size_t next_count;
        u32 unknown;  // of the reads: only because it is not known who comes next
        std::array<IR::LocationDescriptor, 3> next;
        std::vector<std::pair<u32, u32>> other_code;
    };

    Summary Get(IR::LocationDescriptor location);
    // unknown: the flags to report where it is not known who comes next
    u32 LiveAt(IR::LocationDescriptor location, int depth, LookedAt& looked_at, u32 unknown = 0xF000'0000);
    bool EndOfFunction(const IR::Block& block) const;

    std::function<std::optional<IR::Block>(IR::LocationDescriptor)> translate;
    tsl::robin_map<IR::LocationDescriptor, Summary> blocks;
    bool end_with_functions = false;
};

// Removes the flag writes of a block that nobody reads. live_behind: LiveBehind of the block.
void RemoveUnusedFlagWrites(IR::Block& block, u32 live_behind);

// Whether anybody reads the flags as they are in front of this instruction
bool FlagsNeededFrom(const IR::Block& block, const IR::Inst* inst);

}  // namespace Dynarmic::Backend::Arm64
