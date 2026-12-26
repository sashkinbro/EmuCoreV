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

// Host tests for the partners guessed for programs whose pair the game does not name (renderer/pair_guess.h).

#include <renderer/pair_guess.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <set>

using renderer::PairGuess;
using Pair = PairGuess::Pair;

namespace {
constexpr uint32_t position = 1u, colour = 1u << 1, t0 = 1u << 4, t1 = 1u << 5, t2 = 1u << 6, point_size = 1u << 14;
}

TEST(PairGuess, OnlyAVertexProgramThatWritesWhatIsReadFits) {
    PairGuess g;
    g.on_vertex(10, 110, position | t0, 0);
    g.on_vertex(11, 111, position | t0 | t1 | point_size, 0);
    g.on_fragment(1, 101, t0 | t1, 0, 0);
    EXPECT_EQ(g.next(), (Pair{ 1, 11 }));
    EXPECT_EQ(g.next(), std::nullopt);
    EXPECT_FALSE(g.left());
    // the position is always written, whatever the masks say
    g.on_fragment(2, 102, position | t0, 0, 0);
    EXPECT_TRUE(g.left());
    EXPECT_EQ(g.next(), (Pair{ 2, 10 }));
}

TEST(PairGuess, ExactOutputsBeforeOutputsNobodyReadsThenTheNearestInMemory) {
    PairGuess g;
    g.on_vertex(10, 110, t0 | t1 | t2, 0x1000);
    g.on_vertex(11, 111, t0, 0x9000);
    g.on_vertex(12, 112, t0, 0x1200);
    g.on_fragment(1, 101, t0, 0x1100, 0);
    EXPECT_EQ(g.next(), (Pair{ 1, 12 }));
    EXPECT_EQ(g.next(), (Pair{ 1, 11 }));
    EXPECT_EQ(g.next(), (Pair{ 1, 10 }));
    EXPECT_EQ(g.next(), std::nullopt);
}

TEST(PairGuess, WhatWasDrawnWithTheSameInputsComesFirst) {
    PairGuess g;
    g.on_vertex(10, 110, t0, 0x1000);
    g.on_vertex(11, 111, t0 | t1, 0x9000);
    g.on_fragment(1, 101, t0, 0, 0);
    EXPECT_TRUE(g.on_drawn({ 1, 11 }));
    EXPECT_FALSE(g.on_drawn({ 1, 11 })) << "nothing new";
    g.on_fragment(2, 102, t0, 0x1000, 0);
    EXPECT_EQ(g.next(), (Pair{ 2, 11 }));
    EXPECT_EQ(g.next(), (Pair{ 2, 10 }));
}

TEST(PairGuess, AnotherBlendingOfAKnownShaderGetsItsPartnerAndNoOther) {
    PairGuess g;
    g.on_vertex(10, 110, t0, 0);
    g.on_vertex(11, 111, t0, 0);
    g.on_vertex(12, 111, t0, 0); // the same shader, another attribute layout
    g.on_fragment(1, 101, t0, 0, 0);
    g.on_drawn({ 1, 11 });
    g.on_fragment(2, 101, t0, 0, 0);
    std::set<uint64_t> partners;
    while (const auto p = g.next()) {
        EXPECT_EQ(p->fragment_id, 2u);
        partners.insert(p->vertex_id);
    }
    EXPECT_EQ(partners, (std::set<uint64_t>{ 11, 12 }));
}

TEST(PairGuess, KnownPairsAreNotGuessed) {
    PairGuess g;
    g.on_vertex(10, 110, t0, 0);
    g.on_drawn({ 1, 10 }); // the list of an earlier session, before the game has made the program
    g.on_fragment(1, 101, t0, 0, 0);
    g.on_fragment(2, 102, t0, 0, 110); // named by the game
    EXPECT_FALSE(g.left());
    EXPECT_EQ(g.next(), std::nullopt);
    // what the game named teaches as well
    g.on_vertex(11, 111, t0, 0);
    g.on_fragment(3, 103, t0, 0, 0);
    EXPECT_EQ(g.next(), (Pair{ 3, 10 }));
}

TEST(PairGuess, EveryProgramGetsItsFirstGuessBeforeAnyGetsTheSecondNewestFirst) {
    PairGuess g;
    for (uint64_t v = 0; v < 3; v++)
        g.on_vertex(10 + v, 110 + v, t0, 0);
    for (uint64_t f = 1; f <= 3; f++)
        g.on_fragment(f, 100 + f, t0, 0, 0);
    std::vector<uint64_t> order;
    while (const auto p = g.next())
        order.push_back(p->fragment_id);
    EXPECT_EQ(order, (std::vector<uint64_t>{ 3, 2, 1, 3, 2, 1, 3, 2, 1 }));
}

TEST(PairGuess, TheGuessesOfAProgramAreLimitedAndNeverRepeated) {
    PairGuess g;
    for (uint64_t v = 0; v < 50; v++)
        g.on_vertex(1000 + v, 2000 + v, t0, 0);
    g.on_fragment(1, 101, t0, 0, 0);
    std::set<uint64_t> tried;
    while (const auto p = g.next())
        EXPECT_TRUE(tried.insert(p->vertex_id).second);
    EXPECT_EQ(tried.size(), PairGuess::max_guesses);
}

TEST(PairGuess, GuessesTheGameNeverDrawsStopAndDrawnOnesPayForMore) {
    // Need for Speed: 627 guesses built, 2 of them drawn
    PairGuess g;
    g.on_vertex(10, 110, t0, 0);
    for (uint64_t f = 1; f <= 2000; f++)
        g.on_fragment(f, 10000 + f, t0, 0, 0);
    size_t given = 0;
    while (g.next(0))
        given++;
    EXPECT_EQ(given, PairGuess::allowance(0));
    EXPECT_LT(given, 200u);
    EXPECT_FALSE(g.left(0));
    EXPECT_TRUE(g.left(1));
    while (g.next(1))
        given++;
    EXPECT_EQ(given, PairGuess::allowance(1));
    // Killzone draws every fourth: nothing stops there
    EXPECT_GT(PairGuess::allowance(500), 2000u);
    EXPECT_LE(PairGuess::allowance(1000000), PairGuess::max_total);
}

TEST(PairGuess, ANewProgramOpensWhatHadNoPartnerAndAReleasedOneIsGone) {
    PairGuess g;
    g.on_fragment(1, 101, t0, 0, 0);
    EXPECT_EQ(g.next(), std::nullopt);
    g.on_vertex(10, 110, t0, 0);
    EXPECT_TRUE(g.left());
    g.on_vertex_released(10);
    EXPECT_EQ(g.next(), std::nullopt);
    g.on_vertex(11, 111, t0, 0);
    g.on_fragment_released(1);
    EXPECT_FALSE(g.left());
    EXPECT_EQ(g.next(), std::nullopt);
    g.on_fragment(2, 102, t0, 0, 0);
    EXPECT_EQ(g.next(), (Pair{ 2, 11 }));
    g.clear();
    EXPECT_EQ(g.next(), std::nullopt);
}

TEST(PairGuess, ProgramsOfAnEarlierSessionTeachAndGetTheirAddressLater) {
    PairGuess guess;
    // from the file: no address yet
    guess.on_vertex(1, 101, 0x6, 0);
    guess.on_vertex(2, 102, 0x6, 0);
    guess.on_fragment(10, 201, 0x6, 0, 0);
    guess.on_drawn({ 10, 2 });
    // new in this session, with the same inputs
    guess.on_fragment(11, 202, 0x6, 0x81000000, 0);
    EXPECT_EQ(guess.next(), (PairGuess::Pair{ 11, 2 })) << "the partner the earlier session drew with";
    guess.clear();

    guess.on_vertex(1, 101, 0x6, 0);
    guess.on_vertex(2, 102, 0x6, 0x81800000);
    guess.on_vertex(1, 101, 0x6, 0x81000100); // the game made it now
    guess.on_fragment(11, 202, 0x6, 0x81000000, 0);
    EXPECT_EQ(guess.next(), (PairGuess::Pair{ 11, 1 })) << "the nearest in guest memory";
}
