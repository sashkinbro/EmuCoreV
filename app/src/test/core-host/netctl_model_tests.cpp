// SceNetCtl model (net/netctl_model.h): init order, handler tables, callbacks, Inet answers online and offline.

#include <net/netctl_model.h>

#include <gtest/gtest.h>

#include <cstring>

using namespace netctl;

TEST(NetCtlModel, InitOrderAndDoubleInit) {
    Model m;
    EXPECT_FALSE(m.inited());
    EXPECT_EQ(m.init(), 0u);
    EXPECT_TRUE(m.inited());
    EXPECT_EQ(m.init(), static_cast<uint32_t>(ERROR_NOT_TERMINATED));
    m.term();
    EXPECT_FALSE(m.inited());
    EXPECT_EQ(m.init(), 0u);
}

TEST(NetCtlModel, InetFollowsTheHostConnection) {
    Model m;
    EXPECT_EQ(m.inet_state(), STATE_DISCONNECTED);
    for (int code = INFO_CODE_FIRST; code <= INFO_CODE_LAST; code++)
        EXPECT_EQ(m.inet_get_info(code), static_cast<uint32_t>(ERROR_NOT_CONNECTED)) << code;
    EXPECT_EQ(m.inet_get_info(0), static_cast<uint32_t>(ERROR_INVALID_CODE));
    EXPECT_EQ(m.inet_get_info(INFO_CODE_LAST + 1), static_cast<uint32_t>(ERROR_INVALID_CODE));

    m.set_inet_connected(true);
    EXPECT_EQ(m.inet_state(), STATE_IPOBTAINED);
    for (int code = INFO_CODE_FIRST; code <= INFO_CODE_LAST; code++)
        EXPECT_EQ(m.inet_get_info(code), 0u) << code;
    EXPECT_EQ(m.inet_get_info(0), static_cast<uint32_t>(ERROR_INVALID_CODE));
}

TEST(NetCtlModel, HandlerSlotsReuseLowestFreeAndRejectBadIds) {
    HandlerTable t;
    int cid = -1;
    for (int i = 0; i < CALLBACK_MAX; i++) {
        ASSERT_EQ(t.add(0x81000000u + i, i, cid), 0u);
        EXPECT_EQ(cid, i);
    }
    EXPECT_EQ(t.add(0x82000000u, 0, cid), static_cast<uint32_t>(ERROR_CALLBACK_MAX));
    EXPECT_EQ(t.remove(3), 0u);
    EXPECT_EQ(t.remove(3), static_cast<uint32_t>(ERROR_ID_NOT_FOUND));
    EXPECT_EQ(t.remove(-1), static_cast<uint32_t>(ERROR_INVALID_ID));
    EXPECT_EQ(t.remove(CALLBACK_MAX), static_cast<uint32_t>(ERROR_INVALID_ID));
    ASSERT_EQ(t.add(0x83000000u, 7, cid), 0u);
    EXPECT_EQ(cid, 3);
}

TEST(NetCtlModel, InetHandlersAreNeverCalledWhileOffline) {
    Model m;
    ASSERT_EQ(m.init(), 0u);
    int cid = -1;
    ASSERT_EQ(m.inet.add(0x81000100u, 0x1234, cid), 0u);
    for (int i = 0; i < 4; i++)
        EXPECT_TRUE(m.check_callback().empty());
}

TEST(NetCtlModel, InetChangesAreDeliveredOnceAfterInit) {
    Model m;
    // the state at init is not an event
    m.set_inet_connected(true);
    ASSERT_EQ(m.init(), 0u);
    int a = -1, b = -1, adhoc = -1;
    ASSERT_EQ(m.inet.add(0x81000500u, 7, a), 0u);
    ASSERT_EQ(m.inet.add(0x81000600u, 8, b), 0u);
    ASSERT_EQ(m.adhoc.add(0x81000700u, 9, adhoc), 0u);
    EXPECT_TRUE(m.check_callback().empty());

    m.set_inet_connected(false);
    auto calls = m.check_callback();
    ASSERT_EQ(calls.size(), 2u);
    EXPECT_EQ(calls[0].pc, 0x81000500u);
    EXPECT_EQ(calls[0].event, EVENT_DISCONNECTED);
    EXPECT_EQ(calls[0].arg, 7u);
    EXPECT_EQ(calls[1].pc, 0x81000600u);
    EXPECT_TRUE(m.check_callback().empty());
    EXPECT_EQ(m.inet_state(), STATE_DISCONNECTED);

    // a repeated report of the same state is no event
    m.set_inet_connected(false);
    EXPECT_TRUE(m.check_callback().empty());

    m.set_inet_connected(true);
    calls = m.check_callback();
    ASSERT_EQ(calls.size(), 2u);
    EXPECT_EQ(calls[0].event, EVENT_IPOBTAINED);

    // term drops a pending event
    m.set_inet_connected(false);
    m.term();
    ASSERT_EQ(m.init(), 0u);
    EXPECT_TRUE(m.check_callback().empty());
}

TEST(NetCtlModel, AdhocEventIsDeliveredOnceToEveryHandler) {
    Model m;
    ASSERT_EQ(m.init(), 0u);
    int a = -1, b = -1, inet = -1;
    ASSERT_EQ(m.adhoc.add(0x81000200u, 1, a), 0u);
    ASSERT_EQ(m.adhoc.add(0x81000300u, 2, b), 0u);
    ASSERT_EQ(m.inet.add(0x81000400u, 3, inet), 0u);

    m.post_adhoc_event(EVENT_IPOBTAINED);
    auto calls = m.check_callback();
    ASSERT_EQ(calls.size(), 2u);
    EXPECT_EQ(calls[0].pc, 0x81000200u);
    EXPECT_EQ(calls[0].event, EVENT_IPOBTAINED);
    EXPECT_EQ(calls[0].arg, 1u);
    EXPECT_EQ(calls[1].pc, 0x81000300u);
    EXPECT_EQ(calls[1].arg, 2u);
    EXPECT_TRUE(m.check_callback().empty());

    m.post_adhoc_event(EVENT_DISCONNECT_REQ_FINISHED);
    calls = m.check_callback();
    ASSERT_EQ(calls.size(), 2u);
    EXPECT_EQ(calls[0].event, EVENT_DISCONNECT_REQ_FINISHED);

    // term drops handlers and pending events
    m.post_adhoc_event(EVENT_DISCONNECTED);
    m.term();
    ASSERT_EQ(m.init(), 0u);
    EXPECT_TRUE(m.check_callback().empty());
}

TEST(NetCtlModel, OfflineRoutesOnlyReachLoopback) {
    const auto addr = [](uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
        uint32_t v;
        const uint8_t bytes[4] = { a, b, c, d };
        std::memcpy(&v, bytes, 4);
        return v;
    };
    EXPECT_TRUE(offline_route_exists(addr(127, 0, 0, 1)));
    EXPECT_TRUE(offline_route_exists(addr(127, 1, 2, 3)));
    EXPECT_TRUE(offline_route_exists(0));
    EXPECT_FALSE(offline_route_exists(addr(192, 168, 0, 1)));
    EXPECT_FALSE(offline_route_exists(addr(8, 8, 8, 8)));
    EXPECT_FALSE(offline_route_exists(addr(255, 255, 255, 255)));
}
