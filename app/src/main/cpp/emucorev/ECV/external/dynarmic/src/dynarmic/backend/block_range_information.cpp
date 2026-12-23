/* This file is part of the dynarmic project.
 * Copyright (c) 2018 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include "dynarmic/backend/block_range_information.h"

#include <algorithm>

#include <boost/icl/interval_set.hpp>
#include <mcl/stdint.hpp>
#include <tsl/robin_set.h>

namespace Dynarmic::Backend {

template<typename ProgramCounterType>
void BlockRangeInformation<ProgramCounterType>::AddRange(boost::icl::discrete_interval<ProgramCounterType> range, IR::LocationDescriptor location) {
    if (boost::icl::is_empty(range)) {
        return;
    }
    const ProgramCounterType first = boost::icl::first(range), last = boost::icl::last(range);
    for (ProgramCounterType page = first >> page_bits;; page++) {
        pages[page].push_back({first, last, location});
        if (page == last >> page_bits) {
            break;
        }
    }
}

template<typename ProgramCounterType>
void BlockRangeInformation<ProgramCounterType>::ClearCache() {
    pages.clear();
}

template<typename ProgramCounterType>
tsl::robin_set<IR::LocationDescriptor> BlockRangeInformation<ProgramCounterType>::InvalidateRanges(const boost::icl::interval_set<ProgramCounterType>& ranges) {
    tsl::robin_set<IR::LocationDescriptor> erase_locations;
    for (const auto& invalidate_interval : ranges) {
        const ProgramCounterType first = boost::icl::first(invalidate_interval), last = boost::icl::last(invalidate_interval);
        // The caller removes these blocks, so their ranges here are done with. What the same block has in other pages stays; the worst that
        // comes of it is one more removal.
        const auto look_through = [&](std::vector<Range>& in_page) {
            std::erase_if(in_page, [&](const Range& range) {
                if (range.first > last || range.last < first) {
                    return false;
                }
                erase_locations.insert(range.location);
                return true;
            });
        };
        const ProgramCounterType first_page = first >> page_bits, last_page = last >> page_bits;
        if (last_page - first_page >= pages.size()) {
            for (auto& [page, in_page] : pages) {
                if (page >= first_page && page <= last_page) {
                    look_through(in_page);
                }
            }
            continue;
        }
        for (ProgramCounterType page = first_page;; page++) {
            if (const auto iter = pages.find(page); iter != pages.end()) {
                look_through(iter->second);
            }
            if (page == last_page) {
                break;
            }
        }
    }
    return erase_locations;
}

template class BlockRangeInformation<u32>;
template class BlockRangeInformation<u64>;

}  // namespace Dynarmic::Backend
