// Host tests for the pure logic behind the first "stubs that must really work" wave:
// the codec engine unmap memory allocator and the sceNetEpollAbort wait/abort state machine.
#include <codec_engine_alloc.h>
#include <net/epoll_abort.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>

TEST(CodecEngineAlloc, PartsLieApartInsideTheBlockAndStartWhereAsked) {
    codec_engine::Parts parts;
    const uint32_t base = codec_engine::device_base(7);
    EXPECT_NE(base, codec_engine::device_base(8));
    std::vector<std::pair<uint32_t, uint32_t>> given;
    for (const auto &[size, alignment] : { std::pair{ 0x40000u, 0x40000u }, { 0x1000u, 0x100u }, { 0x20u, 0x4000u }, { 0x10u, 0u }, { 0x10u, 3u }, { 1u, 1u } }) {
        const uint32_t at = codec_engine::alloc(7, 0x100000, 0, parts, size, alignment);
        ASSERT_GT(static_cast<int32_t>(at), 0);
        EXPECT_EQ((at - base) % std::max(alignment == 3 ? 0 : alignment, codec_engine::UNIT), 0u);
        EXPECT_LE(at - base + size, 0x100000u);
        for (const auto &[start, length] : given)
            EXPECT_TRUE(at + size <= start || start + length <= at);
        given.emplace_back(at, size);
    }
}

// The two parts Ridge Racer takes for its first film. Counted from the start of the block the second one found no room.
TEST(CodecEngineAlloc, BothPartsOfRidgeRacersFilmFindRoom) {
    codec_engine::Parts parts;
    const uint32_t frames = codec_engine::alloc(5, 0x800000, 0, parts, 0x580000, 0x40000), rest = codec_engine::alloc(5, 0x800000, 0, parts, 0x240000, 0x100000);
    EXPECT_NE(frames, 0u);
    EXPECT_NE(rest, 0u);
    EXPECT_EQ(frames % 0x40000, 0u);
    EXPECT_EQ(rest % 0x100000, 0u);
}

// parts given back were lost once, and a refusal was an error code where the console answers 0
TEST(CodecEngineAlloc, WhatIsGivenBackIsGivenOutAgain) {
    codec_engine::Parts parts;
    for (int film = 0; film < 100; film++) {
        const uint32_t frames = codec_engine::alloc(3, 0x400000, 0, parts, 0x300000, 0x100000), rest = codec_engine::alloc(3, 0x400000, 0, parts, 0x100000, 0x100);
        ASSERT_NE(frames, 0u);
        ASSERT_NE(rest, 0u);
        EXPECT_EQ(codec_engine::alloc(3, 0x400000, 0, parts, 1, 1), 0u);
        EXPECT_TRUE(codec_engine::free(3, 0, parts, frames));
        EXPECT_FALSE(codec_engine::free(3, 0, parts, frames));
        EXPECT_TRUE(codec_engine::free(3, 0, parts, rest));
    }
    EXPECT_TRUE(parts.empty());
}

TEST(CodecEngineAlloc, NoRoomIsAnsweredWithZero) {
    codec_engine::Parts parts;
    EXPECT_EQ(codec_engine::alloc(1, 0x1000, 0, parts, 0, 0x100), 0u);
    EXPECT_EQ(codec_engine::alloc(1, 0x1000, 0, parts, 0x1001, 0x100), 0u);
    EXPECT_EQ(codec_engine::alloc(1, 0x1000, 0, parts, 0xFFFFFFFF, 0x100), 0u);
    EXPECT_NE(codec_engine::alloc(1, 0x1000, 0, parts, 0x1000, 0x100), 0u);
    EXPECT_FALSE(codec_engine::free(1, 0, parts, 0));
    EXPECT_FALSE(codec_engine::free(1, 0, parts, 0xDEADBEAF));
}

TEST(CodecEngineAlloc, ASavedGameOfAnOlderVersionKeepsWhatItHadTaken) {
    codec_engine::Parts parts;
    const uint32_t base = codec_engine::device_base(2);
    const uint32_t at = codec_engine::alloc(2, 0x2000, 0x1000, parts, 0x1000, 0x100);
    EXPECT_EQ(at, base + 0x1000);
    EXPECT_EQ(codec_engine::alloc(2, 0x2000, 0x1000, parts, 0x100, 0x100), 0u);
    EXPECT_TRUE(codec_engine::free(2, 0x1000, parts, base + 0x40)); // a part of before
}

TEST(EpollAbort, PollResultEndsTheWait) {
    epoll_abort::State state;
    int result = 0;
    int polls = 0;
    const auto outcome = epoll_abort::wait(
        state, 1000000, [&](int) { return ++polls == 3 ? 2 : 0; }, &result);
    EXPECT_EQ(outcome, epoll_abort::Outcome::Ready);
    EXPECT_EQ(result, 2);
    EXPECT_EQ(polls, 3);
    EXPECT_EQ(state.waiting.load(), 0);
}

TEST(EpollAbort, TimeoutIsSlicedAndExact) {
    epoll_abort::State state;
    int total = 0;
    int polls = 0;
    const int timeout = epoll_abort::SLICE_MICROSECONDS * 2 + 5;
    const auto outcome = epoll_abort::wait(
        state, timeout, [&](int slice) { total += slice; ++polls; return 0; }, nullptr);
    EXPECT_EQ(outcome, epoll_abort::Outcome::Timeout);
    EXPECT_EQ(total, timeout);
    EXPECT_EQ(polls, 3);
}

TEST(EpollAbort, ZeroTimeoutPollsOnceWithoutBlocking) {
    epoll_abort::State state;
    int polls = 0;
    int last_slice = -1;
    const auto outcome = epoll_abort::wait(
        state, 0, [&](int slice) { ++polls; last_slice = slice; return 0; }, nullptr);
    EXPECT_EQ(outcome, epoll_abort::Outcome::Timeout);
    EXPECT_EQ(polls, 1);
    EXPECT_EQ(last_slice, 0);
}

TEST(EpollAbort, AbortWakesAnInfiniteWait) {
    epoll_abort::State state;
    std::atomic<bool> started{ false };
    epoll_abort::Outcome outcome = epoll_abort::Outcome::Ready;
    std::thread waiter([&] {
        outcome = epoll_abort::wait(
            state, -1, [&](int) { started = true; std::this_thread::sleep_for(std::chrono::milliseconds(1)); return 0; }, nullptr);
    });
    while (!started)
        std::this_thread::yield();
    EXPECT_TRUE(state.abort(0));
    waiter.join();
    EXPECT_EQ(outcome, epoll_abort::Outcome::Aborted);
    EXPECT_EQ(state.waiting.load(), 0);
    // nobody was waiting any more and no preservation was asked: the next wait is unaffected
    int polls = 0;
    EXPECT_EQ(epoll_abort::wait(state, 0, [&](int) { ++polls; return 0; }, nullptr), epoll_abort::Outcome::Timeout);
}

TEST(EpollAbort, AbortWithoutWaiterIsLostUnlessPreserved) {
    epoll_abort::State state;
    EXPECT_TRUE(state.abort(0));
    EXPECT_EQ(epoll_abort::wait(state, 0, [](int) { return 0; }, nullptr), epoll_abort::Outcome::Timeout);

    EXPECT_TRUE(state.abort(epoll_abort::FLAG_PRESERVATION));
    EXPECT_EQ(epoll_abort::wait(state, 0, [](int) { return 0; }, nullptr), epoll_abort::Outcome::Aborted);
    // the preserved abort is consumed by exactly one wait
    EXPECT_EQ(epoll_abort::wait(state, 0, [](int) { return 0; }, nullptr), epoll_abort::Outcome::Timeout);
}

TEST(EpollAbort, UnknownFlagsAreRejected) {
    epoll_abort::State state;
    EXPECT_FALSE(state.abort(0x2));
    EXPECT_FALSE(state.abort(0x80000000));
    EXPECT_EQ(state.generation.load(), 0u);
    EXPECT_FALSE(state.preserved.load());
}
