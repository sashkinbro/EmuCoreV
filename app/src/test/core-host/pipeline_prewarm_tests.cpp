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

// Host tests for the per-title pipeline prewarm list and its scheduling (renderer/pipeline_prewarm.h).

#include <renderer/pipeline_prewarm.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <map>
#include <set>
#include <thread>

using namespace renderer;

namespace {

PrewarmListIdentity test_identity(uint32_t state_size = 8) {
    PrewarmListIdentity id;
    id.recipe_hash = 0x1111;
    id.shader_key = 0x2222;
    id.path_key = 0x3333;
    id.state_size = state_size;
    return id;
}

PrewarmEntry make_entry(uint64_t key, uint64_t vertex, uint64_t fragment, uint8_t fill = 0xAB, size_t size = 8) {
    PrewarmEntry e;
    e.key = key;
    e.check = key * 31 + 7;
    e.vertex_id = vertex;
    e.fragment_id = fragment;
    e.state.assign(size, fill);
    e.state[0] = static_cast<uint8_t>(key);
    return e;
}

std::vector<PrewarmEntry> decode(const std::vector<uint8_t> &bytes, const PrewarmListIdentity &id, PrewarmListReject &reject) {
    std::vector<PrewarmEntry> out;
    reject = decode_prewarm_list(bytes.data(), bytes.size(), id, out);
    return out;
}

} // namespace

TEST(PrewarmList, RoundTrip) {
    const auto id = test_identity();
    const std::vector<PrewarmEntry> entries = { make_entry(1, 10, 20), make_entry(2, 10, 21), make_entry(3, 11, 20, 0x5A) };
    PrewarmListReject reject;
    const auto back = decode(encode_prewarm_list(id, entries), id, reject);
    EXPECT_EQ(reject, PrewarmListReject::None);
    EXPECT_EQ(back, entries);
}

TEST(PrewarmList, EmptyRoundTrip) {
    const auto id = test_identity();
    PrewarmListReject reject;
    EXPECT_TRUE(decode(encode_prewarm_list(id, {}), id, reject).empty());
    EXPECT_EQ(reject, PrewarmListReject::None);
}

TEST(PrewarmList, EntriesOfAnotherSizeAreNotWritten) {
    const auto id = test_identity(8);
    PrewarmListReject reject;
    const auto back = decode(encode_prewarm_list(id, { make_entry(1, 1, 1), make_entry(2, 1, 1, 0, 12) }), id, reject);
    ASSERT_EQ(back.size(), 1u);
    EXPECT_EQ(back[0].key, 1u);
}

TEST(PrewarmList, EveryIdentityFieldRejects) {
    const auto id = test_identity();
    const auto bytes = encode_prewarm_list(id, { make_entry(1, 1, 1) });
    PrewarmListReject reject;
    auto other = id;
    other.recipe_hash++;
    EXPECT_TRUE(decode(bytes, other, reject).empty());
    EXPECT_EQ(reject, PrewarmListReject::Recipe);
    other = id;
    other.shader_key++;
    decode(bytes, other, reject);
    EXPECT_EQ(reject, PrewarmListReject::Shader);
    other = id;
    other.path_key++;
    decode(bytes, other, reject);
    EXPECT_EQ(reject, PrewarmListReject::Path);
    other = id;
    other.state_size = 16;
    decode(bytes, other, reject);
    EXPECT_EQ(reject, PrewarmListReject::StateSize);
    other = id;
    other.format_version = 2;
    decode(bytes, other, reject);
    EXPECT_EQ(reject, PrewarmListReject::Format);
}

TEST(PrewarmList, TruncationAtEveryLengthIsRejected) {
    const auto id = test_identity();
    const auto bytes = encode_prewarm_list(id, { make_entry(1, 1, 1), make_entry(2, 2, 2) });
    for (size_t len = 0; len < bytes.size(); len++) {
        std::vector<PrewarmEntry> out;
        EXPECT_NE(decode_prewarm_list(bytes.data(), len, id, out), PrewarmListReject::None) << len;
        EXPECT_TRUE(out.empty());
    }
    auto longer = bytes;
    longer.push_back(0);
    PrewarmListReject reject;
    decode(longer, id, reject);
    EXPECT_EQ(reject, PrewarmListReject::Truncated);
}

TEST(PrewarmList, FlippedBitIsRejected) {
    const auto id = test_identity();
    auto bytes = encode_prewarm_list(id, { make_entry(1, 1, 1) });
    bytes.back() ^= 0x10;
    PrewarmListReject reject;
    EXPECT_TRUE(decode(bytes, id, reject).empty());
    EXPECT_EQ(reject, PrewarmListReject::Corrupt);
}

TEST(PrewarmList, HostileCountDoesNotOverflow) {
    const auto id = test_identity();
    auto bytes = encode_prewarm_list(id, { make_entry(1, 1, 1) });
    PrewarmListHeader h;
    std::memcpy(&h, bytes.data(), sizeof(h));
    for (const uint64_t count : { uint64_t(prewarm_list_max_entries + 1), ~uint64_t(0), uint64_t(1) << 62 }) {
        h.entry_count = count;
        std::memcpy(bytes.data(), &h, sizeof(h));
        PrewarmListReject reject;
        EXPECT_TRUE(decode(bytes, id, reject).empty());
        EXPECT_EQ(reject, PrewarmListReject::TooMany);
    }
}

TEST(PrewarmList, OtherMagicIsOtherFormat) {
    const auto id = test_identity();
    auto bytes = encode_prewarm_list(id, {});
    bytes[0] ^= 1;
    PrewarmListReject reject;
    decode(bytes, id, reject);
    EXPECT_EQ(reject, PrewarmListReject::Format);
}

TEST(PrewarmList, WriterIsBoundedToMaxEntries) {
    const auto id = test_identity();
    std::vector<PrewarmEntry> many;
    for (uint64_t i = 0; i < prewarm_list_max_entries + 10; i++)
        many.push_back(make_entry(i + 1, 1, 1));
    PrewarmListReject reject;
    EXPECT_EQ(decode(encode_prewarm_list(id, many), id, reject).size(), prewarm_list_max_entries);
    EXPECT_EQ(reject, PrewarmListReject::None);
}

TEST(PrewarmList, MergeKeepsSessionFirstThenOlderBounded) {
    const std::vector<PrewarmEntry> used = { make_entry(5, 1, 1), make_entry(2, 1, 1) };
    const std::vector<PrewarmEntry> previous = { make_entry(1, 1, 1), make_entry(2, 1, 1, 0x11), make_entry(3, 1, 1) };
    const auto merged = merge_prewarm_list(used, previous, 4);
    ASSERT_EQ(merged.size(), 4u);
    EXPECT_EQ(merged[0].key, 5u);
    EXPECT_EQ(merged[1].key, 2u);
    EXPECT_EQ(merged[1].state, used[1].state); // this session's state wins for a key seen in both
    EXPECT_EQ(merged[2].key, 1u);
    EXPECT_EQ(merged[3].key, 3u);
    EXPECT_EQ(merge_prewarm_list(used, previous, 1).size(), 1u);
}

TEST(PrewarmScheduler, DeferredUntilBothProgramsRegistered) {
    PrewarmScheduler s;
    s.load({ make_entry(1, 10, 20), make_entry(2, 10, 21) });
    // vertex first: nothing runnable yet, but both entries ask for an early vertex translation
    auto jobs = s.on_registered(PrewarmSide::Vertex, 10);
    ASSERT_EQ(jobs.size(), 2u);
    for (const auto &j : jobs) {
        EXPECT_EQ(j.kind, PrewarmJob::Kind::Shader);
        EXPECT_EQ(j.side, PrewarmSide::Vertex);
        EXPECT_EQ(j.program_id, 10u);
    }
    jobs = s.on_registered(PrewarmSide::Fragment, 20);
    ASSERT_EQ(jobs.size(), 1u);
    EXPECT_EQ(jobs[0].kind, PrewarmJob::Kind::Pipeline);
    EXPECT_EQ(jobs[0].key, 1u);
    // a second object with the same identity does not queue again
    EXPECT_TRUE(s.on_registered(PrewarmSide::Fragment, 20).empty());
    jobs = s.on_registered(PrewarmSide::Fragment, 21);
    ASSERT_EQ(jobs.size(), 1u);
    EXPECT_EQ(jobs[0].key, 2u);
    // unknown programs produce nothing
    EXPECT_TRUE(s.on_registered(PrewarmSide::Vertex, 99).empty());
}

TEST(PrewarmScheduler, ReadyBeforeFirstUse) {
    PrewarmScheduler s;
    const auto e = make_entry(1, 10, 20);
    s.load({ e });
    s.on_registered(PrewarmSide::Vertex, 10);
    s.on_registered(PrewarmSide::Fragment, 20);
    PrewarmEntry got;
    ASSERT_TRUE(s.begin(1, got));
    EXPECT_EQ(got, e);
    EXPECT_FALSE(s.begin(1, got)); // never twice
    EXPECT_TRUE(s.finish(1, 0xBEEF));
    const auto r = s.claim(1, e.check, e.state, false);
    EXPECT_EQ(r.kind, PrewarmScheduler::Claim::Ready);
    EXPECT_EQ(r.handle, 0xBEEFu);
    // taken: a second claim is the normal path, never the same handle twice
    EXPECT_EQ(s.claim(1, e.check, e.state, false).kind, PrewarmScheduler::Claim::NotListed);
    const auto c = s.get_counters();
    EXPECT_EQ(c.listed, 1u);
    EXPECT_EQ(c.ready, 1u);
    EXPECT_EQ(c.on_demand, 0u);
    EXPECT_TRUE(s.take_unclaimed().empty());
}

TEST(PrewarmScheduler, DrawBeforeWorkerTakesItAndWorkerSkips) {
    PrewarmScheduler s;
    const auto e = make_entry(1, 10, 20);
    s.load({ e });
    s.on_registered(PrewarmSide::Vertex, 10);
    s.on_registered(PrewarmSide::Fragment, 20); // queued
    EXPECT_EQ(s.claim(1, e.check, e.state, false).kind, PrewarmScheduler::Claim::OnDemand);
    PrewarmEntry got;
    EXPECT_FALSE(s.begin(1, got)); // no double compile
    EXPECT_EQ(s.get_counters().on_demand, 1u);
}

TEST(PrewarmScheduler, StateMismatchIsNeverUsed) {
    PrewarmScheduler s;
    const auto e = make_entry(1, 10, 20);
    s.load({ e });
    s.on_registered(PrewarmSide::Vertex, 10);
    s.on_registered(PrewarmSide::Fragment, 20);
    PrewarmEntry got;
    ASSERT_TRUE(s.begin(1, got));
    EXPECT_TRUE(s.finish(1, 0x1234));
    auto other = e.state;
    other.back() ^= 1;
    const auto r = s.claim(1, e.check, other, false);
    EXPECT_EQ(r.kind, PrewarmScheduler::Claim::Mismatch);
    // the created pipeline is not used: it is handed back for destruction, exactly once
    EXPECT_EQ(r.handle, 0x1234u);
    EXPECT_TRUE(s.take_unclaimed().empty());
    const auto c = s.get_counters();
    EXPECT_EQ(c.mismatched, 1u);
    EXPECT_EQ(c.on_demand, 1u);
    // a different check alone is also a mismatch
    PrewarmScheduler s2;
    s2.load({ e });
    EXPECT_EQ(s2.claim(1, e.check + 1, e.state, false).kind, PrewarmScheduler::Claim::Mismatch);
}

TEST(PrewarmScheduler, MismatchWhileRunningHandsThePipelineBack) {
    PrewarmScheduler s;
    const auto e = make_entry(1, 10, 20);
    s.load({ e });
    s.on_registered(PrewarmSide::Vertex, 10);
    s.on_registered(PrewarmSide::Fragment, 20);
    PrewarmEntry got;
    ASSERT_TRUE(s.begin(1, got));
    auto other = e.state;
    other[1] ^= 1;
    EXPECT_EQ(s.claim(1, e.check, other, true).kind, PrewarmScheduler::Claim::Mismatch);
    EXPECT_FALSE(s.finish(1, 0x77)); // caller destroys it
    EXPECT_EQ(s.claim(1, e.check, e.state, true).kind, PrewarmScheduler::Claim::NotListed);
}

TEST(PrewarmScheduler, RunningJobSkipsOrWaits) {
    PrewarmScheduler s;
    const auto e = make_entry(1, 10, 20);
    s.load({ e });
    s.on_registered(PrewarmSide::Vertex, 10);
    s.on_registered(PrewarmSide::Fragment, 20);
    PrewarmEntry got;
    ASSERT_TRUE(s.begin(1, got));
    // a skippable draw does not block and does not consume the entry
    EXPECT_EQ(s.claim(1, e.check, e.state, false).kind, PrewarmScheduler::Claim::Running);
    std::thread worker([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        EXPECT_TRUE(s.finish(1, 0x55));
    });
    const auto r = s.claim(1, e.check, e.state, true);
    worker.join();
    EXPECT_EQ(r.kind, PrewarmScheduler::Claim::Ready);
    EXPECT_EQ(r.handle, 0x55u);
    const auto c = s.get_counters();
    EXPECT_EQ(c.waited, 1u);
    EXPECT_EQ(c.ready, 0u);
    EXPECT_EQ(c.on_demand, 1u);
}

TEST(PrewarmScheduler, AWaitingDrawLendsItsPriorityToTheRunningWorker) {
    PrewarmScheduler s;
    const auto e = make_entry(1, 10, 20);
    s.load({ e });
    s.on_registered(PrewarmSide::Vertex, 10);
    s.on_registered(PrewarmSide::Fragment, 20);
    PrewarmEntry got;
    ASSERT_TRUE(s.begin(1, got, 4242));
    std::vector<uint64_t> boosted;
    const auto boost = [&](uint64_t runner) { boosted.push_back(runner); };
    // a skippable draw neither waits nor boosts
    EXPECT_EQ(s.claim(1, e.check, e.state, false, boost).kind, PrewarmScheduler::Claim::Running);
    EXPECT_TRUE(boosted.empty());
    std::thread worker([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        s.finish(1, 0x55);
    });
    const auto r = s.claim(1, e.check, e.state, true, boost);
    worker.join();
    EXPECT_EQ(r.kind, PrewarmScheduler::Claim::Ready);
    ASSERT_EQ(boosted.size(), 1u);
    EXPECT_EQ(boosted[0], 4242u);
}

TEST(PrewarmScheduler, WaitOnFailedJobCompilesOnDemand) {
    PrewarmScheduler s;
    const auto e = make_entry(1, 10, 20);
    s.load({ e });
    s.on_registered(PrewarmSide::Vertex, 10);
    s.on_registered(PrewarmSide::Fragment, 20);
    PrewarmEntry got;
    ASSERT_TRUE(s.begin(1, got));
    std::thread worker([&] { s.finish(1, 0); });
    const auto r = s.claim(1, e.check, e.state, true);
    worker.join();
    EXPECT_EQ(r.kind, PrewarmScheduler::Claim::OnDemand);
    EXPECT_EQ(s.get_counters().failed, 1u);
}

TEST(PrewarmScheduler, ReleasedProgramDefersUntilReRegistration) {
    PrewarmScheduler s;
    const auto e = make_entry(1, 10, 20);
    s.load({ e });
    s.on_registered(PrewarmSide::Vertex, 10);
    s.on_registered(PrewarmSide::Fragment, 20);
    PrewarmEntry got;
    ASSERT_TRUE(s.begin(1, got));
    s.on_unregistered(PrewarmSide::Fragment, 20);
    s.defer(1); // the worker found the fragment program gone
    EXPECT_FALSE(s.begin(1, got));
    const auto jobs = s.on_registered(PrewarmSide::Fragment, 20);
    ASSERT_EQ(jobs.size(), 1u);
    EXPECT_EQ(jobs[0].kind, PrewarmJob::Kind::Pipeline);
    EXPECT_TRUE(s.begin(1, got));
}

TEST(PrewarmScheduler, ForgetRegistrationsAfterRestore) {
    PrewarmScheduler s;
    s.load({ make_entry(1, 10, 20) });
    s.on_registered(PrewarmSide::Vertex, 10);
    s.forget_registrations();
    // only the fragment side is registered now: a shader job, not a pipeline job
    auto jobs = s.on_registered(PrewarmSide::Fragment, 20);
    ASSERT_EQ(jobs.size(), 1u);
    EXPECT_EQ(jobs[0].kind, PrewarmJob::Kind::Shader);
    // a job queued before the restore (its queue was dropped) is queued again by the re-registration
    jobs = s.on_registered(PrewarmSide::Vertex, 10);
    ASSERT_EQ(jobs.size(), 1u);
    EXPECT_EQ(jobs[0].kind, PrewarmJob::Kind::Pipeline);
    s.forget_registrations();
    s.on_registered(PrewarmSide::Vertex, 10);
    jobs = s.on_registered(PrewarmSide::Fragment, 20);
    ASSERT_EQ(jobs.size(), 1u);
    EXPECT_EQ(jobs[0].kind, PrewarmJob::Kind::Pipeline);
}

TEST(PrewarmScheduler, UnusedPipelinesAreReturnedAtLoad) {
    PrewarmScheduler s;
    s.load({ make_entry(1, 10, 20), make_entry(2, 10, 20) });
    s.on_registered(PrewarmSide::Vertex, 10);
    s.on_registered(PrewarmSide::Fragment, 20);
    PrewarmEntry got;
    ASSERT_TRUE(s.begin(1, got));
    s.finish(1, 0xA1);
    const auto orphans = s.load({});
    EXPECT_EQ(orphans, std::vector<uint64_t>{ 0xA1 });
    EXPECT_EQ(s.get_counters().listed, 0u);
}

TEST(PrewarmScheduler, DuplicateKeysInListAreLoadedOnce) {
    PrewarmScheduler s;
    s.load({ make_entry(1, 10, 20), make_entry(1, 11, 21) });
    EXPECT_EQ(s.get_counters().listed, 1u);
    EXPECT_TRUE(s.on_registered(PrewarmSide::Vertex, 11).empty());
}

TEST(PrewarmWorkers, ThreadCountIsBounded) {
    EXPECT_EQ(PrewarmWorkers::default_thread_count(0), 1u);
    EXPECT_EQ(PrewarmWorkers::default_thread_count(1), 1u);
    EXPECT_EQ(PrewarmWorkers::default_thread_count(4), 2u);
    EXPECT_EQ(PrewarmWorkers::default_thread_count(6), 3u);
    EXPECT_EQ(PrewarmWorkers::default_thread_count(16), 4u);
}

TEST(PrewarmWorkers, EndToEndEveryEntryCreatedOnceAndClaimedOnce) {
    PrewarmScheduler s;
    std::vector<PrewarmEntry> list;
    for (uint64_t k = 1; k <= 200; k++)
        list.push_back(make_entry(k, 100 + k % 7, 200 + k % 5));
    s.load(list);

    std::mutex created_mutex;
    std::map<uint64_t, int> created;
    std::atomic<int> init_calls{ 0 };
    PrewarmWorkers w;
    w.configure(3, [&](const PrewarmJob &job) {
        if (job.kind != PrewarmJob::Kind::Pipeline)
            return;
        PrewarmEntry e;
        if (!s.begin(job.key, e))
            return;
        {
            std::lock_guard<std::mutex> lock(created_mutex);
            created[job.key]++;
        }
        s.finish(job.key, job.key + 0x1000); }, [&] { init_calls++; });
    EXPECT_EQ(w.running_threads(), 0u); // lazily started

    // the game registers its programs while the "render thread" draws some keys early
    std::thread render([&] {
        for (uint64_t k = 1; k <= 200; k += 3) {
            const auto &e = list[k - 1];
            const auto r = s.claim(k, e.check, e.state, true);
            if (r.kind == PrewarmScheduler::Claim::Ready)
                EXPECT_EQ(r.handle, k + 0x1000);
        }
    });
    for (uint64_t v = 100; v < 107; v++)
        for (const auto &job : s.on_registered(PrewarmSide::Vertex, v))
            w.enqueue(job);
    for (uint64_t f = 200; f < 205; f++)
        for (const auto &job : s.on_registered(PrewarmSide::Fragment, f))
            w.enqueue(job);
    render.join();
    w.wait_idle();
    EXPECT_EQ(w.running_threads(), 3u); // capped pool, started at the first job
    for (const auto &[key, n] : created)
        EXPECT_EQ(n, 1) << key;
    // every key not claimed by the render thread is now ready (claimed keys were either ready or compiled on demand)
    for (uint64_t k = 1; k <= 200; k++) {
        if ((k - 1) % 3 == 0)
            continue;
        const auto &e = list[k - 1];
        const auto r = s.claim(k, e.check, e.state, false);
        EXPECT_EQ(r.kind, PrewarmScheduler::Claim::Ready) << k;
    }
    const auto c = s.get_counters();
    EXPECT_EQ(c.ready + c.on_demand, 200u);
    EXPECT_EQ(c.created, created.size());
    w.stop();
    EXPECT_EQ(w.running_threads(), 0u);
    EXPECT_EQ(init_calls.load(), 3); // every thread ran its low-priority init
    EXPECT_TRUE(s.take_unclaimed().empty());
}

TEST(PrewarmWorkers, StopDropsQueuedJobs) {
    std::atomic<int> ran{ 0 };
    PrewarmWorkers w;
    w.configure(1, [&](const PrewarmJob &) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        ran++;
    });
    for (int i = 0; i < 100; i++)
        w.enqueue({});
    w.stop();
    EXPECT_LT(ran.load(), 100);
    // reusable after a stop
    w.configure(1, [&](const PrewarmJob &) { ran++; });
    const int before = ran.load();
    w.enqueue({});
    w.wait_idle();
    EXPECT_EQ(ran.load(), before + 1);
}

namespace {
// fails the test instead of hanging the run when `fn` deadlocks
template <typename Fn>
bool finishes_within(std::chrono::milliseconds limit, Fn fn) {
    auto done = std::make_shared<std::promise<void>>();
    std::future<void> f = done->get_future();
    std::thread([done, fn]() mutable {
        fn();
        done->set_value();
    }).detach();
    return f.wait_for(limit) == std::future_status::ready;
}
} // namespace

// review finding: an enqueue between stop()'s swap and its join started a new pool and cleared the shared stop flag, so the
// old worker never exited and stop() joined forever (guest thread creating a program vs sceGxm teardown / save-state load)
TEST(PrewarmWorkers, EnqueueDuringStopStartsANewPoolAndTheOldOneStillExits) {
    std::atomic<bool> started{ false };
    std::atomic<bool> release{ false };
    std::atomic<int> ran{ 0 };
    auto w = std::make_shared<PrewarmWorkers>();
    w->configure(1, [&](const PrewarmJob &job) {
        if (job.key == 1) {
            started = true;
            while (!release)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        ran++;
    });
    w->enqueue({ PrewarmJob::Kind::Pipeline, PrewarmSide::Vertex, 1, 0, true });
    while (!started)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::thread stopper([w] { w->stop(); });
    // stop() has swapped the threads out and now joins the busy worker
    while (w->running_threads() != 0)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    w->enqueue({ PrewarmJob::Kind::Pipeline, PrewarmSide::Vertex, 2, 0, true });
    EXPECT_EQ(w->running_threads(), 1u); // a new pool
    release = true;
    EXPECT_TRUE(finishes_within(std::chrono::seconds(10), [&stopper] { stopper.join(); }));
    EXPECT_TRUE(finishes_within(std::chrono::seconds(10), [w] { w->wait_idle(); }));
    EXPECT_EQ(ran.load(), 2); // the job queued during the stop ran on the new pool
    EXPECT_TRUE(finishes_within(std::chrono::seconds(10), [w] { w->shutdown(); }));
}

TEST(PrewarmWorkers, EnqueueRacingStopNeverDeadlocks) {
    auto w = std::make_shared<PrewarmWorkers>();
    std::atomic<int> ran{ 0 };
    w->configure(3, [&](const PrewarmJob &) {
        std::this_thread::sleep_for(std::chrono::microseconds(200));
        ran++;
    });
    const bool finished = finishes_within(std::chrono::seconds(30), [w] {
        std::atomic<bool> done{ false };
        std::thread producer([&] {
            while (!done)
                w->enqueue({});
        });
        std::thread stopper2([&] {
            for (int i = 0; i < 300; i++)
                w->stop();
        });
        for (int i = 0; i < 300; i++)
            w->stop();
        stopper2.join();
        done = true;
        producer.join();
        w->stop();
    });
    ASSERT_TRUE(finished) << "stop() deadlocked against a racing enqueue()";
    EXPECT_EQ(w->running_threads(), 0u);
}

TEST(PrewarmWorkers, ShutdownIsTerminalUntilRearmedOrConfigured) {
    std::atomic<int> ran{ 0 };
    PrewarmWorkers w;
    w.configure(2, [&](const PrewarmJob &) { ran++; });
    w.enqueue({});
    w.wait_idle();
    EXPECT_EQ(ran.load(), 1);
    w.shutdown();
    // a program registered after the end of the game: no thread, no job
    for (int i = 0; i < 10; i++)
        w.enqueue({});
    EXPECT_EQ(w.running_threads(), 0u);
    w.wait_idle();
    EXPECT_EQ(ran.load(), 1);
    // stop() does not re-arm
    w.stop();
    w.enqueue({});
    EXPECT_EQ(w.running_threads(), 0u);
    // the next game's list load
    w.rearm();
    w.enqueue({});
    w.wait_idle();
    EXPECT_EQ(ran.load(), 2);
    w.shutdown();
    w.enqueue({});
    EXPECT_EQ(w.running_threads(), 0u);
    // a new device
    w.configure(1, [&](const PrewarmJob &) { ran += 10; });
    w.enqueue({});
    w.wait_idle();
    EXPECT_EQ(ran.load(), 12);
}

TEST(PrewarmWorkers, ShutdownRacingEnqueueLeavesNoThread) {
    for (int round = 0; round < 50; round++) {
        auto w = std::make_shared<PrewarmWorkers>();
        w->configure(2, [](const PrewarmJob &) { std::this_thread::sleep_for(std::chrono::microseconds(100)); });
        const bool finished = finishes_within(std::chrono::seconds(10), [w] {
            std::thread producer([&] {
                for (int i = 0; i < 200; i++)
                    w->enqueue({});
            });
            w->shutdown();
            producer.join();
        });
        ASSERT_TRUE(finished) << round;
        // whatever the interleaving, nothing runs after the shutdown returned and the producer is done
        EXPECT_EQ(w->running_threads(), 0u) << round;
    }
}

TEST(PrewarmPairs, BuiltOnceWhicheverProgramComesFirst) {
    PrewarmPairs p;
    using Pair = PrewarmPairs::Pair;
    EXPECT_TRUE(p.on_fragment(1, 100).empty()); // its vertex program does not exist yet
    EXPECT_EQ(p.on_vertex(10, 100), (std::vector<Pair>{ { 1, 10 } }));
    EXPECT_TRUE(p.on_vertex(10, 100).empty()); // the same program again
    EXPECT_EQ(p.on_fragment(2, 100), (std::vector<Pair>{ { 2, 10 } }));
    EXPECT_EQ(p.on_vertex(11, 100), (std::vector<Pair>{ { 1, 11 }, { 2, 11 } })); // another attribute layout
    EXPECT_TRUE(p.on_vertex(12, 200).empty());
    EXPECT_TRUE(p.on_fragment(3, 0).empty()); // the game named no vertex program
    EXPECT_EQ(p.get_counters().queued, 4u);
    for (const uint64_t covered : { 1, 2, 10, 11 })
        EXPECT_TRUE(p.covers(covered)); // translated with their pairs
    for (const uint64_t alone : { 3, 12 })
        EXPECT_FALSE(p.covers(alone));

    p.clear();
    EXPECT_FALSE(p.covers(1));
    EXPECT_TRUE(p.on_vertex(10, 100).empty());
    EXPECT_EQ(p.on_fragment(1, 100).size(), 1u);
}

TEST(PrewarmPairs, LayoutsPerProgramAreBounded) {
    PrewarmPairs p;
    p.on_fragment(1, 100);
    size_t queued = 0;
    for (uint64_t id = 0; id < 20; id++)
        queued += p.on_vertex(10 + id, 100).size();
    EXPECT_EQ(queued, PrewarmPairs::max_layouts);
}

TEST(PrewarmPairs, ADrawTakesWhatHasNotStarted) {
    PrewarmPairs p;
    p.on_vertex(10, 100);
    const auto pair = p.on_fragment(1, 100).at(0);
    EXPECT_FALSE(p.settle(pair));
    EXPECT_FALSE(p.begin(pair, 7)); // the worker leaves it alone
    // drawn before the game's second program object made it a named pair
    const PrewarmPairs::Pair early{ 2, 10 };
    EXPECT_FALSE(p.settle(early));
    EXPECT_TRUE(p.on_fragment(2, 100).empty());
    EXPECT_EQ(p.get_counters().missed, 2u);

    const auto built = p.on_fragment(3, 100).at(0);
    ASSERT_TRUE(p.begin(built, 7));
    p.finish(built, true);
    EXPECT_TRUE(p.settle(built));
    EXPECT_TRUE(p.settle(built)); // another pipeline of the same pair
    const auto failed = p.on_fragment(4, 100).at(0);
    ASSERT_TRUE(p.begin(failed, 7));
    p.finish(failed, false);
    EXPECT_FALSE(p.settle(failed));
}

TEST(PrewarmPairs, ADrawWaitsForARunningBuildAndForClear) {
    for (const bool clear : { false, true }) {
        const auto p = std::make_shared<PrewarmPairs>();
        p->on_vertex(10, 100);
        const auto pair = p->on_fragment(1, 100).at(0);
        ASSERT_TRUE(p->begin(pair, 7));
        const auto result = std::make_shared<std::atomic<int>>(-1);
        ASSERT_TRUE(finishes_within(std::chrono::seconds(10), [=] {
            std::atomic<uint64_t> boosted{ 0 };
            std::thread draw([&] { *result = p->settle(pair, [&](uint64_t runner) { boosted = runner; }) ? 1 : 0; });
            while (boosted != 7)
                std::this_thread::yield();
            if (clear)
                p->clear();
            else
                p->finish(pair, true);
            draw.join();
        }));
        EXPECT_EQ(result->load(), clear ? 0 : 1);
        p->finish(pair, true); // after a clear: nothing left to finish
    }
}

TEST(PrewarmWorkers, ListedJobsThenPairsThenSinglePrograms) {
    PrewarmWorkers w;
    std::mutex m;
    std::vector<uint64_t> order;
    std::promise<void> gate;
    std::shared_future<void> open = gate.get_future().share();
    w.configure(1, [&](const PrewarmJob &job) {
        open.wait();
        std::lock_guard<std::mutex> lock(m);
        order.push_back(job.key);
    });
    w.enqueue({ .key = 1 });
    w.enqueue({ .kind = PrewarmJob::Kind::Shader, .key = 8, .from_list = false });
    w.enqueue({ .kind = PrewarmJob::Kind::Pair, .key = 7, .from_list = false });
    w.enqueue({ .kind = PrewarmJob::Kind::Shader, .key = 2 });
    w.enqueue({ .key = 3 });
    // the worker may have taken the first job only
    gate.set_value();
    w.wait_idle();
    EXPECT_EQ(order, (std::vector<uint64_t>{ 1, 2, 3, 7, 8 }));
}

TEST(PrewarmScheduler, KnowsWhichPairsAreListed) {
    PrewarmScheduler s;
    PrewarmEntry e;
    e.key = 1;
    e.vertex_id = 10;
    e.fragment_id = 20;
    s.load({ e });
    EXPECT_TRUE(s.lists_pair(10, 20));
    EXPECT_FALSE(s.lists_pair(11, 20));
    EXPECT_FALSE(s.lists_pair(10, 21));
}

TEST(PrewarmWorkers, HoldKeepsPairJobsBackOnly) {
    PrewarmWorkers w;
    std::atomic<int> pairs{ 0 }, others{ 0 };
    w.configure(2, [&](const PrewarmJob &job) { (job.kind == PrewarmJob::Kind::Pair ? pairs : others)++; });
    {
        const PrewarmWorkers::Hold outer(w);
        const PrewarmWorkers::Hold inner(w);
        w.enqueue({ .kind = PrewarmJob::Kind::Pair });
        w.enqueue({ .kind = PrewarmJob::Kind::Shader });
        while (others == 0)
            std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        EXPECT_EQ(pairs, 0);
    }
    w.wait_idle();
    EXPECT_EQ(pairs, 1);
    // a stop does not wait for held jobs
    const PrewarmWorkers::Hold hold(w);
    w.enqueue({ .kind = PrewarmJob::Kind::Pair });
    w.stop();
    EXPECT_EQ(pairs, 1);
}

TEST(PrewarmPairs, AGuessedPairCountsOnlyWhenADrawComesForIt) {
    PrewarmPairs p;
    const PrewarmPairs::Pair right{ 1, 10 }, wrong{ 1, 11 };
    EXPECT_TRUE(p.adopt(right));
    EXPECT_FALSE(p.adopt(right));
    EXPECT_TRUE(p.adopt(wrong));
    for (const auto &pair : { right, wrong }) {
        ASSERT_TRUE(p.begin(pair, 5));
        p.finish(pair, true);
    }
    EXPECT_TRUE(p.built().empty()) << "a guess is not worth building for further surfaces";
    EXPECT_TRUE(p.settle(right));
    EXPECT_TRUE(p.settle(right));
    const auto built = p.built();
    ASSERT_EQ(built.size(), 1u);
    EXPECT_EQ(built[0], right);
    const auto c = p.get_counters();
    EXPECT_EQ(c.guessed, 2u);
    EXPECT_EQ(c.guessed_right, 1u);
}

TEST(PrewarmWorkers, SpareWorkOnlyWhenNothingIsQueuedOrHeld) {
    PrewarmWorkers w;
    std::atomic<int> given{ 0 }, spare_done{ 0 }, queued_done{ 0 };
    w.configure(
        2, [&](const PrewarmJob &job) { (job.guessed ? spare_done : queued_done)++; }, {},
        [&]() -> PrewarmWorkers::Spare {
            if (given.fetch_add(1) < 5)
                return { .job = PrewarmJob{ .kind = PrewarmJob::Kind::Pair, .guessed = true } };
            return {};
        });
    {
        const PrewarmWorkers::Hold hold(w);
        w.offer_spare();
        w.enqueue({ .kind = PrewarmJob::Kind::Shader });
        while (queued_done == 0)
            std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        EXPECT_EQ(spare_done, 0);
    }
    w.wait_idle();
    EXPECT_EQ(spare_done, 5);
    // nothing asks again by itself
    const int asked = given;
    std::this_thread::sleep_for(PrewarmWorkers::spare_retry + std::chrono::milliseconds(100));
    EXPECT_EQ(given, asked);
}

TEST(PrewarmWorkers, SpareWorkForLaterIsAskedForAgain) {
    PrewarmWorkers w;
    std::atomic<bool> loading{ false }, taken{ false };
    std::atomic<int> done{ 0 }, asked{ 0 };
    w.configure(
        2, [&](const PrewarmJob &) { done++; }, {},
        [&]() -> PrewarmWorkers::Spare {
            asked++;
            if (!loading)
                return { .job = std::nullopt, .later = true };
            if (taken.exchange(true))
                return {};
            return { .job = PrewarmJob{ .kind = PrewarmJob::Kind::Pair, .guessed = true } };
        });
    w.offer_spare();
    std::this_thread::sleep_for(PrewarmWorkers::spare_retry * 2 + std::chrono::milliseconds(100));
    EXPECT_EQ(done, 0);
    EXPECT_GE(asked, 2);
    EXPECT_LE(asked, 12) << "it waits between two questions";
    loading = true;
    for (int i = 0; i < 1000 && done == 0; i++)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    EXPECT_EQ(done, 1);
    w.stop(); // also while it would ask again
}

TEST(PrewarmScheduler, TellsHowManyJobsAreNotDone) {
    PrewarmScheduler s;
    std::vector<PrewarmEntry> entries(3);
    for (uint64_t i = 0; i < 3; i++)
        entries[i] = { .key = i + 1, .check = 0, .vertex_id = 10 + i, .fragment_id = 20 + i, .state = {} };
    s.load(entries);
    EXPECT_EQ(s.outstanding(), 0u) << "programs nobody has registered are not waited for";
    for (uint64_t i = 0; i < 2; i++) {
        s.on_registered(PrewarmSide::Vertex, 10 + i);
        s.on_registered(PrewarmSide::Fragment, 20 + i);
    }
    EXPECT_EQ(s.outstanding(), 2u);
    PrewarmEntry e;
    ASSERT_TRUE(s.begin(1, e));
    EXPECT_EQ(s.outstanding(), 2u);
    s.finish(1, 77);
    EXPECT_EQ(s.outstanding(), 1u);
    ASSERT_TRUE(s.begin(2, e));
    s.finish(2, 0);
    EXPECT_EQ(s.outstanding(), 0u) << "a failed one is done as well";
}

TEST(LoadingSignal, KnowsLoadingFromPlaying) {
    LoadingSignal signal;
    EXPECT_TRUE(signal.draws_nothing(5)) << "before the first picture, whatever the clock says";
    EXPECT_TRUE(signal.loads(5));
    signal.drew(10000);
    EXPECT_FALSE(signal.draws_nothing(10250));
    EXPECT_FALSE(signal.loads(10250)) << "a game that plays is left alone";
    EXPECT_TRUE(signal.draws_nothing(10251));
    // an animated loading screen: pictures all the time, but programs are made
    signal.made_program(10300);
    signal.drew(10310);
    EXPECT_TRUE(signal.loads(10320));
    EXPECT_FALSE(signal.draws_nothing(10320)) << "the background threads keep their low priority";
    signal.drew(11900);
    EXPECT_FALSE(signal.loads(11910)) << "a while after the last program it plays again";
}

TEST(PreparationProgress, NeverGoesBackAndEndsAtTheTotal) {
    PreparationProgress progress(10, 5);
    EXPECT_EQ(progress.total(), 15);
    EXPECT_EQ(progress.update(0, 5), 0);
    EXPECT_EQ(progress.update(4, 3), 6);
    EXPECT_EQ(progress.update(4, 40), 6) << "the running game brought programs of other pipelines";
    EXPECT_EQ(progress.update(10, 9), 12);
    EXPECT_EQ(progress.update(10, 0), 15);
    EXPECT_EQ(progress.update(10, 3), 15) << "what comes later is not waited for";
    EXPECT_EQ(PreparationProgress(0, 0).update(0, 7), 0);
}
