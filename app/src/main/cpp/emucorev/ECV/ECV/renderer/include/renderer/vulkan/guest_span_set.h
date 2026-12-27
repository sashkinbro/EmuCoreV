// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <renderer/vulkan/surface_sync.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace renderer::vulkan {

// A set of guest addresses made of spans, in order and none touching another: whether an address range has a part in it is a search by
// halves. Every buffer of every draw asks that, and a game that lets its programs write has thousands of such spans.
class GuestSpanSet {
public:
    bool empty() const { return spans.empty(); }
    size_t size() const { return spans.size(); }

    bool touches(const uint64_t address, const uint64_t bytes) const {
        // the last one that starts below the end
        const auto behind = std::partition_point(spans.begin(), spans.end(), [&](const GuestSpan &span) { return span.start < address + bytes; });
        return behind != spans.begin() && address < (behind - 1)->end;
    }

    void add(const uint64_t address, const uint64_t bytes) {
        if (bytes == 0)
            return;
        GuestSpan span{ address, address + bytes };
        // all that overlap or adjoin become one with it
        const auto first = std::partition_point(spans.begin(), spans.end(), [&](const GuestSpan &known) { return known.end < span.start; });
        const auto last = std::partition_point(first, spans.end(), [&](const GuestSpan &known) { return known.start <= span.end; });
        if (first == last) {
            spans.insert(first, span);
            return;
        }
        first->start = std::min(first->start, span.start);
        first->end = std::max((last - 1)->end, span.end);
        spans.erase(first + 1, last);
    }

private:
    std::vector<GuestSpan> spans;
};

} // namespace renderer::vulkan
