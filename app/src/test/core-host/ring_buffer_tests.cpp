// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#include <vkutil/objects.h>

#include <gtest/gtest.h>

namespace {
// The bookkeeping of a ring without a device
class CountedRing : public vkutil::RingBuffer {
public:
    int made = 0;

    CountedRing()
        : RingBuffer(vk::BufferUsageFlagBits::eIndexBuffer, 1024) {
        alignment = 4;
    }
    void create() override {
        made++;
        cursor = 0;
    }
    void copy(vk::CommandBuffer, uint32_t, const void *, uint32_t) override {}
};
}

// Michael Jackson The Experience HD: indices outside the mappings, and nobody had made the ring for them in a release build
TEST(RingBuffer, TheFirstDrawThatWritesIntoItMakesIt) {
    CountedRing ring;
    EXPECT_EQ(ring.made, 0);
    ring.allocate(100);
    EXPECT_EQ(ring.made, 1);
    EXPECT_EQ(ring.data_offset, 0u);
    EXPECT_EQ(ring.wrap_count(), 0u);
    ring.allocate(100);
    EXPECT_EQ(ring.made, 1);
    EXPECT_EQ(ring.data_offset, 100u);
}

TEST(RingBuffer, OneThatIsMadeAlreadyStaysAsItIs) {
    CountedRing ring;
    ring.create();
    ring.allocate(1000);
    ring.allocate(100); // the next lap
    EXPECT_EQ(ring.made, 1);
    EXPECT_EQ(ring.data_offset, 0u);
    EXPECT_EQ(ring.wrap_count(), 1u);
}
