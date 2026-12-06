/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include "dynarmic/interface/exclusive_monitor.h"

#include <algorithm>
#include <bit>

#include <mcl/assert.hpp>

namespace Dynarmic {

ExclusiveMonitor::ExclusiveMonitor(size_t processor_count)
        : exclusive_addresses(processor_count, INVALID_EXCLUSIVE_ADDRESS), exclusive_values(processor_count), active_mask((processor_count + 63) / 64, 0) {}

size_t ExclusiveMonitor::GetProcessorCount() const {
    return exclusive_addresses.size();
}

void ExclusiveMonitor::Lock() {
    lock.Lock();
}

void ExclusiveMonitor::Unlock() {
    lock.Unlock();
}

bool ExclusiveMonitor::CheckAndClear(size_t processor_id, VAddr address) {
    const VAddr masked_address = address & RESERVATION_GRANULE_MASK;

    Lock();
    if (exclusive_addresses[processor_id] != masked_address) {
        Unlock();
        return false;
    }

    for (size_t word_idx = 0; word_idx < active_mask.size(); ++word_idx) {
        std::uint64_t bits = active_mask[word_idx];
        while (bits) {
            const unsigned bit = static_cast<unsigned>(std::countr_zero(bits));
            const size_t idx = (word_idx << 6) + bit;
            if (exclusive_addresses[idx] == masked_address) {
                exclusive_addresses[idx] = INVALID_EXCLUSIVE_ADDRESS;
                active_mask[word_idx] &= ~(std::uint64_t{1} << bit);
            }
            bits &= bits - 1;
        }
    }
    return true;
}

void ExclusiveMonitor::Clear() {
    Lock();
    for (size_t word_idx = 0; word_idx < active_mask.size(); ++word_idx) {
        std::uint64_t bits = active_mask[word_idx];
        while (bits) {
            const unsigned bit = static_cast<unsigned>(std::countr_zero(bits));
            exclusive_addresses[(word_idx << 6) + bit] = INVALID_EXCLUSIVE_ADDRESS;
            bits &= bits - 1;
        }
        active_mask[word_idx] = 0;
    }
    Unlock();
}

void ExclusiveMonitor::ClearProcessor(size_t processor_id) {
    Lock();
    exclusive_addresses[processor_id] = INVALID_EXCLUSIVE_ADDRESS;
    active_mask[processor_id >> 6] &= ~(std::uint64_t{1} << (processor_id & 63));
    Unlock();
}

}  // namespace Dynarmic
