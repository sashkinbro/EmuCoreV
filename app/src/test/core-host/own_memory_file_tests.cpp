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

#include <gtest/gtest.h>

#include <mem/own_memory_file.h>

#include <vector>

namespace {
// The kernel of a phone: the file belongs to the app only while its process may be dumped
struct Phone {
    int dumpable_now = 0;
    bool may_change = true;
    bool file_exists = true;
    int opens = 0;
    std::vector<int> changes;

    int open() {
        opens++;
        return file_exists && dumpable_now == 1 ? 42 : -1;
    }
    int dumpable() const { return dumpable_now; }
    bool set_dumpable(const int value) {
        if (!may_change || value < 0 || value > 1) // the kernel: EINVAL
            return false;
        changes.push_back(value);
        dumpable_now = value;
        return true;
    }
};
}

TEST(OwnMemoryFile, AReleaseBuildGetsItAndIsProtectedAgainAfterwards) {
    Phone phone;
    EXPECT_EQ(open_own_memory(phone), 42);
    EXPECT_EQ(phone.dumpable_now, 0);
    EXPECT_EQ(phone.changes, (std::vector<int>{ 1, 0 }));
}

TEST(OwnMemoryFile, AProtectionTheKernelAloneMaySetIsNotLeftOpen) {
    Phone phone;
    phone.dumpable_now = 2; // "only root may read the dump"
    EXPECT_EQ(open_own_memory(phone), 42);
    EXPECT_EQ(phone.dumpable_now, 0);
}

TEST(OwnMemoryFile, ABuildThatOwnsTheFileChangesNothing) {
    Phone phone;
    phone.dumpable_now = 1;
    EXPECT_EQ(open_own_memory(phone), 42);
    EXPECT_EQ(phone.opens, 1);
    EXPECT_TRUE(phone.changes.empty());
}

TEST(OwnMemoryFile, WhenItIsRefusedTheProtectionIsBackToo) {
    Phone phone;
    phone.file_exists = false;
    EXPECT_EQ(open_own_memory(phone), -1);
    EXPECT_EQ(phone.dumpable_now, 0);

    Phone strict;
    strict.may_change = false;
    EXPECT_EQ(open_own_memory(strict), -1);
    EXPECT_EQ(strict.opens, 1);
}
