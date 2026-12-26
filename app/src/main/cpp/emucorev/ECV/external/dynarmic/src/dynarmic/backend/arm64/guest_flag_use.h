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

#include <boost/icl/interval_set.hpp>
#include <mcl/stdint.hpp>
#include <tsl/robin_map.h>

#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/location_descriptor.h"

namespace Dynarmic::Backend::Arm64 {

// Which of the NZCV flags (as the mask they have in the CPSR), and whether the flags VCMP leaves in the FPSCR, the code of the guest may still read. Compilers set flags with nearly every
// Thumb instruction and look at few of them, so a block looks ahead into the blocks behind it and does not produce what nobody reads.
class GuestFlagUse {
public:
    // First and one past the last guest address of the code an answer depends on
    using LookedAt = std::vector<std::pair<u32, u32>>;

    // translate: nothing if there is no code to read
    explicit GuestFlagUse(std::function<const IR::Block*(IR::LocationDescriptor)> translate)
            : translate(std::move(translate)) {}

    // The flags somebody may read once the block is over
    u32 LiveBehind(const IR::Block& block, LookedAt& looked_at);

    // Whether functions end the life of the flags (UserConfig::flags_end_with_functions)
    void SetEndWithFunctions(bool value) {
        end_with_functions = value;
        Clear();
    }
    bool EndWithFunctions() const { return end_with_functions; }

    // Code behind a call that reads flags it has not set: the callee returns something in them. That is rare enough to be a mistake most of the
    // time: behind a call that never returns there is no code but data. So only the callee pays for it.
    enum class ReadsBehind {
        Nothing,
        SupervisorCall,  // the flags of before the call
        Callee,          // the function the block ends with a call of
        SomeCallee,      // of an address that is not known
    };
    ReadsBehind ReadsFlagsBehindCall(const IR::Block& block, LookedAt& looked_at);

    // The function the block calls at its end returns flags: the returns in it keep them from now on. The code that this changes; empty if
    // it is known already.
    boost::icl::interval_set<u32> KeepFlagsOf(const IR::Block& call);

    void Clear() { now++; }

    // The block is there anyway: nobody will have to translate it to look at it
    void Remember(const IR::Block& block) {
        if (!Find(block.Location())) {
            Summarize(block);
        }
    }

private:
    struct Summary {
        u32 reads;   // before the block writes them
        u32 writes;  // always written
        u32 begin, end;
        size_t next_count;
        std::optional<IR::LocationDescriptor> behind_call;
        u32 unknown;  // of the reads: only because it is not known who comes next
        std::array<IR::LocationDescriptor, 3> next{IR::LocationDescriptor{0}, IR::LocationDescriptor{0}, IR::LocationDescriptor{0}};
        std::vector<std::pair<u32, u32>> other_code;
    };

    // What was seen last. The program may be large, but the blocks that are looked at are near those translated just before, and to look again
    // only takes time. So it never grows, and to forget all of it (memory of the guest comes and goes all the time) is nothing.
    struct Seen {
        u64 when = 0;  // it counts only if this is `now`
        IR::LocationDescriptor location{0};
        Summary summary{};
    };
    static constexpr int seen_bits = 15;
    Seen& SeenAt(IR::LocationDescriptor location) {
        return seen[static_cast<size_t>((location.Value() * 0x9E37'79B9'7F4A'7C15) >> (64 - seen_bits))];
    }
    const Summary* Find(IR::LocationDescriptor location) {
        const Seen& entry = SeenAt(location);
        return entry.when == now && entry.location == location ? &entry.summary : nullptr;
    }

    Summary Get(IR::LocationDescriptor location);
    const Summary& Summarize(const IR::Block& block);
    // unknown: the flags to report where it is not known who comes next
    u32 LiveAt(IR::LocationDescriptor location, int depth, LookedAt& looked_at, u32 unknown = 0xFC00'0000);
    bool EndOfFunction(const IR::Block& block) const;
    // A call of an address that is not known. No function gets something in the flags: they are undefined at the start of one (AAPCS).
    bool CallsSomebody(const IR::Block& block) const;
    // The return of a function that returns flags
    bool ReturnsFlags(const IR::Block& block) const;

    std::function<const IR::Block*(IR::LocationDescriptor)> translate;
    std::vector<Seen> seen = std::vector<Seen>(size_t{1} << seen_bits);
    u64 now = 1;
    bool end_with_functions = false;
    boost::icl::interval_set<u32> keep_flags;  // code of functions that return flags
};

// Removes the flag writes of a block that nobody reads. live_behind: LiveBehind of the block.
void RemoveUnusedFlagWrites(IR::Block& block, u32 live_behind);

// Whether anybody reads the flags as they are in front of this instruction
bool FlagsNeededFrom(const IR::Block& block, const IR::Inst* inst);

}  // namespace Dynarmic::Backend::Arm64
