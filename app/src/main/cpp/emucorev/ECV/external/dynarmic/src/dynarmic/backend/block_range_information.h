/* This file is part of the dynarmic project.
 * Copyright (c) 2018 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include <unordered_map>
#include <vector>

#include <boost/icl/discrete_interval.hpp>
#include <boost/icl/interval_set.hpp>
#include <tsl/robin_set.h>

#include "dynarmic/ir/location_descriptor.h"

namespace Dynarmic::Backend {

template<typename ProgramCounterType>
class BlockRangeInformation {
public:
    void AddRange(boost::icl::discrete_interval<ProgramCounterType> range, IR::LocationDescriptor location);
    void ClearCache();
    tsl::robin_set<IR::LocationDescriptor> InvalidateRanges(const boost::icl::interval_set<ProgramCounterType>& ranges);

private:
    static constexpr size_t page_bits = 12;
    struct Range {
        ProgramCounterType first, last;
        IR::LocationDescriptor location;
    };
    // By page; a range over more than one page is in each of them. New blocks come all the time, code goes away hardly ever.
    std::unordered_map<ProgramCounterType, std::vector<Range>> pages;
};

}  // namespace Dynarmic::Backend
