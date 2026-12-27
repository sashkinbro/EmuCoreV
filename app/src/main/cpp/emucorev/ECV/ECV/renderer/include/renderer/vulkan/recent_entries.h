// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace renderer::vulkan {

// Remembers where the entries of an address map are (std::map never moves them): one look instead of a walk down the tree, each step of
// which is somewhere else in the memory. It only remembers: an entry it does not know is looked for in the map, and one that leaves the
// map has to be forgotten here first.
template <typename T>
class RecentEntries {
public:
    static constexpr size_t places = 8192;

    T *find(const uint32_t address) const {
        const Place &place = table->at(index(address));
        return place.entry && place.address == address ? place.entry : nullptr;
    }
    void remember(const uint32_t address, T *entry) { table->at(index(address)) = { address, entry }; }
    void forget(const uint32_t address) {
        Place &place = table->at(index(address));
        if (place.address == address)
            place.entry = nullptr;
    }
    void forget_all() { table->fill({}); }

    static constexpr size_t index(const uint32_t address) { return address * 0x9E3779B1u >> 19; }

private:
    struct Place {
        uint32_t address = 0;
        T *entry = nullptr;
    };
    std::unique_ptr<std::array<Place, places>> table = std::make_unique<std::array<Place, places>>();
};

} // namespace renderer::vulkan
