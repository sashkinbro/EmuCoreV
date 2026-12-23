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

// debug-only code: the host tests are a debug build of it
#define ECV_LAB_PROF 1
#include <renderer/compile_stats.h>

#include <gtest/gtest.h>

#include <chrono>
#include <thread>
#include <vector>

using namespace renderer;

static std::vector<uint64_t> reported_frames;
void renderer::log_compile_frame(const CompileStats &, uint64_t blocked_ns) {
    reported_frames.push_back(blocked_ns);
}

namespace {
void spend(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
} // namespace

TEST(CompileStats, NestedBlockingEventsCountOnceTowardsTheFrame) {
    CompileStats &s = compile_stats();
    s.reset();
    {
        const CompileTimer outer(CompileEvent::ScenePrecompile);
        const CompileTimer inner(CompileEvent::CacheMerge);
        spend(12);
    }
    EXPECT_EQ(s[CompileEvent::ScenePrecompile].count.load(), 1u);
    EXPECT_EQ(s[CompileEvent::CacheMerge].count.load(), 1u);
    EXPECT_EQ(s.frame_blocked_ns.load(), s[CompileEvent::ScenePrecompile].total_ns.load());
    s.end_frame();
    s.end_frame(); // nothing happened in this one
    EXPECT_EQ(s.frames.load(), 2u);
    EXPECT_EQ(s.frames_over[0].load(), 1u);
    EXPECT_EQ(s.worst_frame_ns.load(), s[CompileEvent::ScenePrecompile].max_ns.load());
}

TEST(CompileStats, WorkerEventsNeverCountTowardsTheFrame) {
    CompileStats &s = compile_stats();
    s.reset();
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; i++)
        threads.emplace_back([] {
            for (int n = 0; n < 500; n++)
                const CompileTimer timer(CompileEvent::AsyncCompile);
        });
    for (auto &t : threads)
        t.join();
    EXPECT_EQ(s[CompileEvent::AsyncCompile].count.load(), 2000u);
    EXPECT_GE(s[CompileEvent::AsyncCompile].total_ns.load(), s[CompileEvent::AsyncCompile].max_ns.load());
    EXPECT_EQ(s.frame_blocked_ns.load(), 0u);
}

TEST(CompileStats, GateWaitsAreSplitByWhoWaits) {
    EXPECT_EQ(gate_wait_event(), CompileEvent::WorkerGateWait);
    {
        const CompileTimer timer(CompileEvent::SyncCompile);
        EXPECT_EQ(gate_wait_event(), CompileEvent::RenderGateWait);
        std::thread([] { EXPECT_EQ(gate_wait_event(), CompileEvent::WorkerGateWait); }).join();
    }
    EXPECT_EQ(gate_wait_event(), CompileEvent::WorkerGateWait);
}

TEST(CompileStats, ALazyTimerRecordsOnlyWhenItBegan) {
    CompileStats &s = compile_stats();
    s.reset();
    {
        COMPILE_TIMER(never);
        COMPILE_TIMER_END(never);
    }
    COMPILE_TIMER(wait);
    COMPILE_TIMER_BEGIN(wait, CompileEvent::PrewarmWait);
    COMPILE_TIMER_BEGIN(wait, CompileEvent::PrewarmWait); // already running
    COMPILE_TIMER_END(wait);
    COMPILE_TIMER_END(wait);
    EXPECT_EQ(s[CompileEvent::PrewarmWait].count.load(), 1u);
}

TEST(CompileStatsReport, OnlyFramesThatWaitedLong) {
    reported_frames.clear();
    CompileStats s;
    s.end_frame();
    s.frame_blocked_ns = CompileStats::report_frame_ns - 1;
    s.end_frame();
    EXPECT_TRUE(reported_frames.empty());
    s.frame_blocked_ns = CompileStats::report_frame_ns;
    s.end_frame();
    EXPECT_EQ(reported_frames, std::vector<uint64_t>{ CompileStats::report_frame_ns });
}
