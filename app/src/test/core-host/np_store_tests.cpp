// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// np/store.h: the requests of SceNpCommerce2. About seventy games ask it; "done" from a function that did nothing left them with a price
// list and a session made of whatever lay in their memory.

#include <gtest/gtest.h>

#include <np/store.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

constexpr int32_t code(const np::StoreError error) { return static_cast<int32_t>(error); }
constexpr uint32_t offline = 0x80550705;

TEST(NpStore, ARequestEndsWithTheReasonAndNeverWithSuccess) {
    np::Store store;
    ASSERT_EQ(store.init(), 0);
    uint32_t context = 0, request = 0, second = 0;
    ASSERT_EQ(store.create_context(2, &context), 0);
    ASSERT_EQ(store.create_request(context, &request), 0);
    ASSERT_EQ(store.create_request(context, &second), 0);
    EXPECT_EQ(request >> 16, context); // the console keeps the context in the upper half
    EXPECT_NE(request, second);
    EXPECT_EQ(store.start(request), 0);
    EXPECT_EQ(store.result(request, offline), int32_t(offline));
    EXPECT_EQ(store.abort(second), 0);
    EXPECT_EQ(store.result(second, offline), code(np::STORE_ABORTED));
    EXPECT_EQ(store.destroy_request(request), 0);
    EXPECT_EQ(store.result(request, offline), code(np::STORE_UNKNOWN_REQUEST));
    EXPECT_EQ(store.destroy_context(context), 0);
    EXPECT_EQ(store.result(second, offline), code(np::STORE_UNKNOWN_CONTEXT));
}

TEST(NpStore, WrongCallsGetTheErrorsOfTheConsole) {
    np::Store store;
    uint32_t id = 7;
    EXPECT_EQ(store.create_context(0, &id), code(np::STORE_NOT_INITIALIZED));
    EXPECT_EQ(store.start(1), code(np::STORE_NOT_INITIALIZED));
    EXPECT_EQ(store.term(), 0);
    EXPECT_EQ(store.init(), 0);
    EXPECT_EQ(store.init(), code(np::STORE_ALREADY_INITIALIZED));
    EXPECT_EQ(store.create_context(3, &id), code(np::STORE_UNSUPPORTED_VERSION));
    EXPECT_EQ(store.create_context(2, nullptr), code(np::STORE_INVALID_ARGUMENT));
    EXPECT_EQ(store.create_request(1, &id), code(np::STORE_UNKNOWN_CONTEXT));
    EXPECT_EQ(id, 7u);
    uint32_t context = 0;
    EXPECT_EQ(store.create_context(0, &context), 0);
    EXPECT_EQ(store.create_context(0, &id), code(np::STORE_TOO_MANY_CONTEXTS));
    for (size_t i = 0; i < np::Store::max_requests; i++)
        EXPECT_EQ(store.create_request(context, &id), 0);
    EXPECT_EQ(store.create_request(context, &id), code(np::STORE_TOO_MANY_REQUESTS));
}

TEST(NpStore, NumbersGoRoundWithoutMeetingALivingOne) {
    np::Store store;
    store.init();
    uint32_t context = 0, first = 0, last = 0;
    store.create_context(2, &context);
    store.create_request(context, &first);
    store.next_request = 0xFFFF;
    EXPECT_EQ(store.create_request(context, &last), 0);
    EXPECT_EQ(last & 0xFFFF, 0xFFFFu);
    EXPECT_EQ(store.create_request(context, &last), 0);
    EXPECT_NE(last, first);
    EXPECT_NE(last & 0xFFFF, 0u);
}

// Only the icon of the store may do nothing: it gives the game no answer to work with.
TEST(NpStore, NoFunctionWithAnAnswerIsEmpty) {
    std::ifstream file(std::filesystem::path(ECV_MODULES_DIR) / "SceNpCommerce2" / "SceNpCommerce2.cpp", std::ios::binary);
    const std::string text{ std::istreambuf_iterator<char>(file), {} };
    ASSERT_NE(text.find("sceNpCommerce2CreateSessionGetResult"), std::string::npos);
    std::string empty;
    for (size_t at = text.find("UNIMPLEMENTED()"); at != std::string::npos; at = text.find("UNIMPLEMENTED()", at + 1)) {
        const size_t name = text.rfind("sceNpCommerce2", at);
        const std::string function = text.substr(name, text.find_first_of(",)", name) - name);
        if (function.find("PsStoreIcon") == std::string::npos)
            empty += function + ' ';
    }
    EXPECT_EQ(empty, "");
}

// A request to a room or a lobby is answered by a callback: one that nobody took may not be called "done".
TEST(NpMatching, NoRequestIsTakenWithoutAContextThatStarted) {
    std::ifstream file(std::filesystem::path(ECV_MODULES_DIR) / "SceNpMatching2" / "SceNpMatching2.cpp", std::ios::binary);
    const std::string text{ std::istreambuf_iterator<char>(file), {} };
    for (const char *const request : { "SearchRoom", "CreateJoinRoom", "JoinRoom", "LeaveRoom", "GetWorldInfoList", "GetServerLocal", "SetRoomDataExternal", "SendRoomMessage", "SignalingGetConnectionInfo" }) {
        const size_t at = text.find("sceNpMatching2" + std::string(request) + ')');
        ASSERT_NE(at, std::string::npos) << request;
        EXPECT_LT(text.find("not_started", at), text.find("EXPORT(", at)) << request;
    }
}

} // namespace
