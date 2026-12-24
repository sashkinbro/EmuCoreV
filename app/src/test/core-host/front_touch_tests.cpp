// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <touch/front_contacts.h>

#include <gtest/gtest.h>

using hostio::TouchFingerEvent;

static TouchFingerEvent at(hostio::FingerID finger, float x, hostio::TouchID device = 1) {
    return TouchFingerEvent{ .touchID = device, .fingerID = finger, .x = x, .y = 0.5f };
}

struct FrontTouch : testing::Test {
    touch_front::Contacts c;
    int next = 10;
    void press(const TouchFingerEvent &event, int limit = 8) {
        touch_front::press(c, event, limit, [this] { return next++; });
    }
};

TEST_F(FrontTouch, ATapBetweenTwoVsyncsIsSeenByAGameOf30Frames) {
    press(at(0, 0.25f));
    touch_front::release(c, at(0, 0.25f));
    for (int i = 0; i < touch_front::MIN_SAMPLES; ++i) {
        ASSERT_EQ(c.count, 1);
        EXPECT_FLOAT_EQ(c.finger[0].x, 0.25f);
        touch_front::end_sampling(c);
    }
    EXPECT_EQ(c.count, 0);
}

TEST_F(FrontTouch, TheNextTapEndsTheOneThatWasSeen) {
    press(at(0, 0.25f));
    touch_front::release(c, at(0, 0.25f));
    touch_front::end_sampling(c);
    press(at(0, 0.75f));
    ASSERT_EQ(c.count, 1);
    EXPECT_EQ(c.finger[0].touchID, 11);
}

TEST_F(FrontTouch, ASampledFingerGoesAtOnce) {
    press(at(0, 0.25f));
    for (int i = 0; i < touch_front::MIN_SAMPLES; ++i)
        touch_front::end_sampling(c);
    EXPECT_EQ(c.count, 1);
    touch_front::release(c, at(0, 0.25f));
    EXPECT_EQ(c.count, 0);
}

TEST_F(FrontTouch, TwoTapsInOneFrameAreTwoContacts) {
    press(at(0, 0.25f));
    touch_front::release(c, at(0, 0.25f));
    press(at(0, 0.75f));
    touch_front::move(c, at(0, 0.8f));
    ASSERT_EQ(c.count, 2);
    EXPECT_FLOAT_EQ(c.finger[0].x, 0.25f);
    EXPECT_FLOAT_EQ(c.finger[1].x, 0.8f);
    EXPECT_NE(c.finger[0].touchID, c.finger[1].touchID);
    EXPECT_TRUE(c.id_in_use(10) && c.id_in_use(11));
    for (int i = 0; i < touch_front::MIN_SAMPLES; ++i)
        touch_front::end_sampling(c);
    ASSERT_EQ(c.count, 1);
    EXPECT_EQ(c.finger[0].touchID, 11);
    touch_front::release(c, at(0, 0.8f));
    EXPECT_EQ(c.count, 0);
}

TEST_F(FrontTouch, MovesKeepTheNumberAndOtherFingersStay) {
    press(at(0, 0.1f));
    press(at(1, 0.2f));
    press(at(1, 0.3f, 2)); // the same finger number of another device
    for (int i = 0; i < touch_front::MIN_SAMPLES; ++i)
        touch_front::end_sampling(c);
    press(at(1, 0.4f)); // down again without an up: the same contact
    touch_front::release(c, at(0, 0.1f));
    touch_front::move(c, at(0, 0.9f)); // gone
    ASSERT_EQ(c.count, 2);
    EXPECT_EQ(c.finger[0].touchID, 11);
    EXPECT_FLOAT_EQ(c.finger[0].x, 0.4f);
    EXPECT_EQ(c.finger[1].touchID, 12);
    touch_front::release(c, at(1, 0.4f));
    ASSERT_EQ(c.count, 1);
    EXPECT_EQ(c.device[0], 2);
}

TEST_F(FrontTouch, NoMoreThanTheLimit) {
    for (int i = 0; i < 8; i++)
        press(at(i, 0.1f), 6);
    EXPECT_EQ(c.count, 6);
    EXPECT_EQ(next, 16);
}
