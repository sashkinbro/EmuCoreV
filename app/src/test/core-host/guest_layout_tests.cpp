// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The memory of a program lies where the console has it: cheat codes name addresses of its heap. Every address below was read on the
// console (lab programs twin47 to twin50, 28 December 2026).

#include <mem/functions.h>
#include <mem/guest_layout.h>
#include <mem/state.h>

#include <gtest/gtest.h>

#include <vector>

namespace {
struct Program {
    MemState mem;
    bool ready;

    explicit Program(uint32_t size)
        : ready(init(mem, false)) {
        EXPECT_EQ(try_alloc_at(mem, guest_layout::program_start, size, "program"), guest_layout::program_start);
        first_stack = thread_stack(0x40000);
        first_tls = take(0x1000);
        // the only library of the lab program in the memory of the program: SceAppUtil, code and data
        const auto *const apputil = guest_layout::find_system_module("apputil");
        apputil_code = take(apputil->code);
        apputil_data = take(apputil->data);
        const Address scratch = take(guest_layout::start_scratch);
        system_block = take(guest_layout::start_block);
        free(mem, scratch);
        system_last = alloc_program(mem, guest_layout::start_last_block, "last", 0, true);
        // the lab program keeps its answers in a block of its own
        own_block = take(0x20000);
    }

    Address take(uint32_t size) { return alloc_program(mem, size, "block"); }
    Address thread_stack(uint32_t size) { return split_first_page(mem, alloc_program(mem, size + guest_layout::stack_guard_size, "stack")); }

    Address first_stack, first_tls, apputil_code, apputil_data, system_block, system_last, own_block;
};
} // namespace

TEST(GuestLayout, AlignmentFollowsTheSize) {
    EXPECT_EQ(guest_layout::alignment_of(1), 0x1000u);
    EXPECT_EQ(guest_layout::alignment_of(0x1000), 0x1000u);
    EXPECT_EQ(guest_layout::alignment_of(0x3000), 0x2000u);
    EXPECT_EQ(guest_layout::alignment_of(0x11000), 0x10000u);
    EXPECT_EQ(guest_layout::alignment_of(0x123000), 0x100000u);
    EXPECT_EQ(guest_layout::alignment_of(0x1000000), 0x100000u);
}

// twin48: the same program with three sizes, and what it asks for: 0x1000, 0x2345000, 0x1000, 0x123000, 0x800000, 0x200000, 0x81000, 0x123000
TEST(GuestLayout, ProgramsOfThreeSizesLieAsOnTheConsole) {
    struct Case {
        uint32_t size;
        Address stack, tls, code, data, system_block, system_last, own_block;
        std::vector<Address> blocks;
        Address thread;
    };
    const Case cases[] = {
        { 0x346000, 0x81381000, 0x81346000, 0x81348000, 0x81347000, 0x81360000, 0x8135C000, 0x813E0000,
            { 0x81352000, 0x81400000, 0x81353000, 0x83800000, 0x83A00000, 0x84200000, 0x84400000, 0x84500000 }, 0x83751000 },
        { 0x4F2000, 0x81501000, 0x814F2000, 0x81548000, 0x814F3000, 0x81558000, 0x814FC000, 0x81560000,
            { 0x814F4000, 0x81600000, 0x814F5000, 0x83A00000, 0x83C00000, 0x84400000, 0x84600000, 0x84700000 }, 0x81581000 },
        { 0x401000, 0x81441000, 0x81401000, 0x81408000, 0x81402000, 0x81420000, 0x81404000, 0x814A0000,
            { 0x81403000, 0x81500000, 0x81412000, 0x83900000, 0x83B00000, 0x84300000, 0x84500000, 0x84600000 }, 0x814C1000 },
    };
    constexpr uint32_t wanted[] = { 0x1000, 0x2345000, 0x1000, 0x123000, 0x800000, 0x200000, 0x81000, 0x123000 };
    for (const Case &c : cases) {
        SCOPED_TRACE(c.size);
        Program program(c.size);
        ASSERT_TRUE(program.ready);
        EXPECT_EQ(program.first_stack, c.stack);
        EXPECT_EQ(program.first_tls, c.tls);
        EXPECT_EQ(program.apputil_code, c.code);
        EXPECT_EQ(program.apputil_data, c.data);
        EXPECT_EQ(program.system_block, c.system_block);
        EXPECT_EQ(program.system_last, c.system_last);
        EXPECT_EQ(program.own_block, c.own_block);
        for (size_t i = 0; i < std::size(wanted); i++)
            EXPECT_EQ(program.take(wanted[i]), c.blocks[i]) << i;
        EXPECT_EQ(program.thread_stack(0x10000), c.thread);
    }
}

// twin49: six threads with a stack of one page. The stack comes first, then the storage of the thread; the page below a stack stays closed.
TEST(GuestLayout, ThreadsLieAsOnTheConsole) {
    Program program(0x346000);
    const Address expected[][2] = { { 0x81353000, 0x81354000 }, { 0x81357000, 0x81355000 }, { 0x81359000, 0x8135A000 },
        { 0x81369000, 0x8135B000 }, { 0x8136B000, 0x8136C000 }, { 0x8136F000, 0x8136D000 } };
    for (const auto &[stack, tls] : expected) {
        EXPECT_EQ(program.thread_stack(0x1000), stack);
        EXPECT_EQ(program.take(0x1000), tls);
    }
    // then the libraries SceLibFios2 and SceNgsUser
    for (const auto &[file, code, data] : { std::tuple{ "libfios2", 0x81400000u, 0x81370000u }, std::tuple{ "libngs", 0x813C8000u, 0x81376000u } }) {
        const auto *const module = guest_layout::find_system_module(file);
        EXPECT_EQ(program.take(module->code), code) << file;
        EXPECT_EQ(program.take(module->data), data) << file;
    }
}

// twin51: threads with a large stack (a game asks for 8 MB) between large blocks of the game
TEST(GuestLayout, LargeStacksLieAsOnTheConsole) {
    Program program(0x8E000);
    EXPECT_EQ(program.first_stack, 0x810C1000u);
    EXPECT_EQ(program.own_block, 0x81120000u);
    struct Step {
        bool thread;
        uint32_t size;
        Address place;
    };
    const Step steps[] = { { false, 0x110000, 0x81200000 }, { false, 0x30000, 0x81140000 }, { true, 0x800000, 0x81401000 },
        { false, 0x190000, 0x81D00000 }, { true, 0x20000, 0x81181000 }, { true, 0x100000, 0x81F01000 }, { false, 0x110000, 0x82100000 },
        { true, 0x400000, 0x82301000 }, { true, 0x200000, 0x82801000 }, { true, 0xFF000, 0x82B01000 }, { true, 0xFE000, 0x82C01000 },
        { false, 0x10000, 0x810B0000 } };
    for (const auto &[thread, size, place] : steps) {
        EXPECT_EQ(thread ? program.thread_stack(size) : program.take(size), place) << std::hex << size;
        if (thread)
            program.take(0x1000); // its storage
    }
}

TEST(GuestLayout, WhatIsGivenBackIsUsedAgainFromBelow) {
    Program program(0x346000);
    const Address small = program.take(0x1000), next = program.take(0x1000), big = program.take(0x1000000), behind = program.take(0x100000);
    free(program.mem, small);
    free(program.mem, big);
    EXPECT_EQ(program.take(0x800000), big);
    EXPECT_EQ(program.take(0x1000), small);
    EXPECT_EQ(program.take(0x100000), big + 0x800000);
    EXPECT_LT(next, big);
    EXPECT_LT(big, behind);
}

TEST(GuestLayout, TheEmulatorTakesNothingOfTheProgram) {
    MemState mem;
    ASSERT_TRUE(init(mem, false));
    const Address before = alloc_program(mem, 0x1000, "program");
    EXPECT_EQ(before, guest_layout::program_start);
    Address last = 0;
    for (int i = 0; i < 40; i++) { // more than there is room below the program
        last = alloc(mem, MiB(1), "emulator");
        ASSERT_NE(last, 0u);
        EXPECT_TRUE(last + MiB(1) <= guest_layout::program_start || last >= guest_layout::spare_start) << i;
    }
    EXPECT_GE(last, guest_layout::spare_start);
    EXPECT_EQ(alloc_program(mem, 0x1000, "program"), before + 0x1000);
}

TEST(GuestLayout, StackAndItsPageAreTwoBlocks) {
    MemState mem;
    ASSERT_TRUE(init(mem, false));
    const Address room = alloc_program(mem, 0x5000, "stack");
    const Address stack = split_first_page(mem, room);
    EXPECT_EQ(stack, room + 0x1000);
    EXPECT_EQ(mem.alloc_table[room / 0x1000].size, 1u);
    EXPECT_EQ(mem.alloc_table[stack / 0x1000].size, 4u);
    free(mem, stack);
    EXPECT_NE(alloc_program(mem, 0x1000, "other"), room);
    free(mem, room);
    EXPECT_EQ(alloc_program(mem, 0x1000, "other"), room);
}

TEST(GuestLayout, SharedModulesAndOursLieApart) {
    using guest_layout::ModulePlace;
    using guest_layout::place_of_library;
    EXPECT_EQ(place_of_library("app0:sce_module/libc.suprx"), ModulePlace::WithProgram);
    EXPECT_EQ(place_of_library("vs0:sys/external/libngs.suprx"), ModulePlace::WithProgram);
    EXPECT_EQ(place_of_library("vs0:sys/external/libSceFt2.suprx"), ModulePlace::Apart);
    EXPECT_EQ(place_of_library("vs0:sys/external/libpvf.suprx"), ModulePlace::Apart);
    EXPECT_EQ(place_of_library("os0:kd/sysmodule.skprx"), ModulePlace::Apart);
}

TEST(GuestLayout, LowestPlaceWithTheAlignmentIsFound) {
    BitmapAllocator pages(200);
    ASSERT_EQ(pages.allocate_at(3, 5), 0); // free: 0..2, 8..
    ASSERT_EQ(pages.allocate_at(40, 1), 0);
    EXPECT_EQ(pages.allocate_aligned(1, 200, 2, 2), -1 + 9); // 2 is free, 3 is not
    EXPECT_EQ(pages.allocate_aligned(0, 200, 32, 8), 48);
    EXPECT_EQ(pages.allocate_aligned(0, 200, 4, 1, true), 36); // the end of the lowest hole that fits: 10..39
    EXPECT_EQ(pages.allocate_aligned(0, 40, 27, 1), -1);
    EXPECT_EQ(pages.allocate_aligned(0, 40, 26, 1), 10);
    EXPECT_EQ(pages.allocate_aligned(0, 1000, 1000, 1), -1);
    EXPECT_EQ(pages.allocate_aligned(0, 200, 120, 1), 80);
    EXPECT_EQ(pages.allocate_aligned(150, 200, 1, 1), -1);
}
