// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// The attributes of a new thread: every Unity game ended at its first thread when one of them was refused (0.3.5).

#include <kernel/thread_attr.h>

#include <gtest/gtest.h>

TEST(ThreadAttr, TheThreadsOfUnityAreMade) {
    EXPECT_FALSE(thread_attr::refused(0x04000000));
}

TEST(ThreadAttr, WhatTheConsoleTakesIsTaken) {
    for (uint32_t bit = 0; bit < 32; bit++) {
        if ((thread_attr::REFUSED_TO_A_PROGRAM_OF_OURS >> bit & 1) == 0) {
            EXPECT_FALSE(thread_attr::refused(1u << bit)) << bit;
        }
    }
    EXPECT_FALSE(thread_attr::refused(0));
}

TEST(ThreadAttr, NoAttributeOfTheUpperHalfEndsAGame) {
    EXPECT_FALSE(thread_attr::refused(0xFFFF0000));
    EXPECT_TRUE(thread_attr::refused(0x00000001)) << "measured";
    EXPECT_TRUE(thread_attr::refused(0x04000001));
}
