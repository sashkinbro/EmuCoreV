// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later
// A state is decoded before it is written: a rule here that a real game breaks means "the game cannot be saved".
#include <emucorev/savestate/kernel_state_io.h>
#include <gtest/gtest.h>

using namespace emucorev::savestate;

static bool one_semaphore(const int highest, const int count, const int first, ParsedKernelSync &parsed, std::string &error) {
    BufferWriter writer;
    writer.u32(2);
    writer.u64(123);
    writer.u32(0); // events
    writer.u32(0); // timers
    writer.u32(1);
    writer.i32(500);
    writer.boolean(true);
    writer.i32(500);
    writer.u32(0);
    writer.boolean(false);
    const std::array<char, KERNELOBJECT_MAX_NAME_LENGTH + 1> name{};
    writer.append(name.data(), name.size());
    writer.i32(highest);
    writer.i32(count);
    writer.i32(first);
    for (int family = 3; family < 10; ++family)
        writer.u32(0);
    return parse_kernel_sync(writer.data(), parsed, error);
}

TEST(KernelSyncDecoder, every_semaphore_a_console_makes_can_be_saved) {
    ParsedKernelSync parsed;
    std::string error;
    EXPECT_TRUE(one_semaphore(2, 0, 0, parsed, error)) << error;
    EXPECT_TRUE(one_semaphore(0, 0, 0, parsed, error)) << error; // Escape Plan could not be saved
    ASSERT_EQ(parsed.objects.size(), 1u);
    EXPECT_EQ(parsed.objects[0].values[0], 0u);
    EXPECT_TRUE(one_semaphore(2, -3, 0, parsed, error)) << error; // Mortal Kombat
    EXPECT_FALSE(one_semaphore(-1, -1, 0, parsed, error));
    EXPECT_FALSE(one_semaphore(0, 1, 0, parsed, error));
    EXPECT_FALSE(one_semaphore(2, 0, 3, parsed, error));
    EXPECT_FALSE(one_semaphore(2, 0, -1, parsed, error));
}
