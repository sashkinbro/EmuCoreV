/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include "dynarmic/backend/arm64/address_space.h"
#include "dynarmic/backend/arm64/guest_flag_use.h"
#include "dynarmic/backend/block_range_information.h"
#include "dynarmic/interface/A32/config.h"

namespace Dynarmic::Backend::Arm64 {

struct EmittedBlockInfo;

class A32AddressSpace final : public AddressSpace {
public:
    explicit A32AddressSpace(const A32::UserConfig& conf);

    IR::Block GenerateIR(IR::LocationDescriptor) override;

    // Also said when all code may have changed
    void ClearCache() override;

    void InvalidateCacheRanges(const boost::icl::interval_set<u32>& ranges);

protected:
    friend class A32Core;

    void EmitPrelude();
    IR::Block Translate(IR::LocationDescriptor descriptor) const;
    // Translated, up to where the flags matter that the blocks behind it read
    IR::Block Prepare(IR::LocationDescriptor descriptor);
    std::vector<u32> CodeOf(const IR::Block& block) const;
    std::optional<IR::LocationDescriptor> BlockBehind(const IR::Block& block) const override;
    EmitConfig GetEmitConfig() override;
    void RegisterNewBasicBlock(const IR::Block& block, const EmittedBlockInfo& block_info) override;
    void RemoveWrongCode() override;

    const A32::UserConfig conf;
    BlockRangeInformation<u32> block_ranges;
    GuestFlagUse flag_use;
    // Blocks that were only looked at are mostly the next to be needed
    struct PreparedBlock {
        IR::Block block;
        std::vector<u32> code;  // code may appear without any word about it, as long as it never ran
    };
    std::vector<PreparedBlock> prepared;
    size_t next_prepared = 0;
    boost::icl::interval_set<u32> wrong_code;  // see start_over; empty: all of it
};

}  // namespace Dynarmic::Backend::Arm64
