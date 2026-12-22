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

// libgxm 3.74 default uniform reservation state machine (gxm/default_uniform_reservation.h).

#include <gxm/default_uniform_reservation.h>

#include <gtest/gtest.h>

using gxm::DefaultUniformReservation;
using gxm::ReservationState;

TEST(DefaultUniformReservation, DrawMovesTheCursorToReservedOffsetPlusProgramSize) {
    DefaultUniformReservation r;
    r.reserve(64, 320);
    EXPECT_EQ(r.state, ReservationState::reserved);
    EXPECT_EQ(r.consume(256).value_or(0), 64u + 256u); // the program at draw time decides, not the reserving one
    EXPECT_EQ(r.state, ReservationState::consumed);
}

TEST(DefaultUniformReservation, SeveralDrawsOfOneReservationAdvanceOnce) {
    DefaultUniformReservation r;
    r.reserve(0, 320);
    EXPECT_TRUE(r.consume(320).has_value());
    EXPECT_FALSE(r.consume(320).has_value());
}

TEST(DefaultUniformReservation, SettingAProgramAbandonsTheReservation) {
    DefaultUniformReservation r;
    r.reserve(0, 320);
    r.program_set(); // also the program that is already set
    EXPECT_EQ(r.state, ReservationState::none);
    EXPECT_FALSE(r.consume(320).has_value());
    r.reserve(0, 320);
    r.consume(320);
    r.program_set(); // a consumed reservation is dropped as well
    EXPECT_EQ(r.state, ReservationState::none);
}

TEST(DefaultUniformReservation, UserBufferSurvivesProgramChangesAndConsumesNothing) {
    DefaultUniformReservation r;
    r.reserve(0, 320);
    r.user_buffer_set();
    EXPECT_EQ(r.state, ReservationState::user_buffer);
    r.program_set();
    EXPECT_EQ(r.state, ReservationState::user_buffer);
    EXPECT_FALSE(r.consume(320).has_value());
    r.reserve(128, 320); // a new reservation takes over again
    EXPECT_EQ(r.state, ReservationState::reserved);
}

TEST(DefaultUniformReservation, EmptyReservationReservesNothing) {
    DefaultUniformReservation r;
    r.reserve(0, 320);
    r.reserve(0, 0);
    EXPECT_EQ(r.state, ReservationState::none);
    EXPECT_FALSE(r.consume(0).has_value());
}

// The Tearaway ring: draws with different programs share one ring; the guest lays its data out by the cursor libgxm gives it
TEST(DefaultUniformReservation, MixedProgramSizesPackTheRing) {
    DefaultUniformReservation r;
    size_t cursor = 0;
    const size_t sizes[] = { 320, 256, 256, 128, 320 };
    size_t expected = 0;
    for (const size_t size : sizes) {
        cursor = (cursor + 3) & ~size_t(3);
        EXPECT_EQ(cursor, expected);
        r.reserve(static_cast<uint32_t>(cursor), size);
        cursor = r.consume(size).value();
        expected += size;
    }
}

TEST(DefaultUniformReservation, TheProgramIsOnlyNeededWhileAReservationIsPending) {
    gxm::DefaultUniformReservation r;
    EXPECT_FALSE(r.pending());
    r.reserve(64, 320);
    EXPECT_TRUE(r.pending());
    r.consume(320);
    EXPECT_FALSE(r.pending()); // the game may release the program now
    r.reserve(384, 320);
    r.program_set();
    EXPECT_FALSE(r.pending());
}
