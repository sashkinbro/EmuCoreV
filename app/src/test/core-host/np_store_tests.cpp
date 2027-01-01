// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// np/store.h: the requests of SceNpCommerce2. About seventy games ask it; "done" from a function that did nothing left them with a price
// list and a session made of whatever lay in their memory.

#include <gtest/gtest.h>

#include <http/uri.h>
#include <np/near.h>
#include <np/store.h>
#include <np/voice.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>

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

// Seventy-six games look for people nearby, over a hundred for messages and tickets.
TEST(NpServices, NearMessagesAndTicketsAnswerSomething) {
    for (const char *const module : { "SceNearUtil", "SceNpMessage" }) {
        std::ifstream file(std::filesystem::path(ECV_MODULES_DIR) / module / (std::string(module) + ".cpp"), std::ios::binary);
        const std::string text{ std::istreambuf_iterator<char>(file), {} };
        EXPECT_NE(text.find("EXPORT("), std::string::npos) << module;
        EXPECT_EQ(text.find("UNIMPLEMENTED()"), std::string::npos) << module;
    }
}

// Uncharted 1.03 as it goes through the gifts of people nearby: the number comes from the answer itself. From 0.3.5 to 0.3.7 that answer was
// an error, and the game asked about two thousand million gifts behind a black picture.
TEST(NpNear, NobodyNearbyIsANumberAndNoError) {
    namespace near = np::near;
    const uint32_t address = 0x83000000;
    uint32_t room = 0, asked = 0;
    room = near::list(&room, &address);
    EXPECT_EQ(near::list(&room, &address), 0u);
    for (uint32_t i = 0; i < room; i++)
        ASSERT_LT(asked++, 64u);
    EXPECT_EQ(asked, 0u);

    const uint64_t since = 0;
    uint32_t none = 0;
    for (const bool dated : { false, true }) {
        const auto list = [&](uint32_t *const r, const uint32_t *const l) { return dated ? near::list_since(&since, r, l) : near::list(r, l); };
        room = 64;
        EXPECT_EQ(list(&room, &address), 0u);
        EXPECT_EQ(room, 0u); // the room becomes the number
        EXPECT_EQ(list(nullptr, &address), near::INVALID_ARGUMENT);
        room = 64;
        EXPECT_EQ(list(&room, nullptr), near::INVALID_ARGUMENT);
        EXPECT_EQ(list(&room, &none), near::INVALID_ARGUMENT);
    }
    EXPECT_EQ(near::list_since(nullptr, &room, &address), near::INVALID_ARGUMENT);
}

TEST(NpNear, QuestionsAreAnsweredLikeTheLibrary) {
    namespace near = np::near;
    uint32_t out[near::my_status_size / 4 + 1];
    std::fill(std::begin(out), std::end(out), 0xCDCDCDCDu);
    EXPECT_EQ(near::my_status(out), 0u);
    EXPECT_EQ(out[near::my_status_size / 4 - 1], 0u);
    EXPECT_EQ(out[near::my_status_size / 4], 0xCDCDCDCDu);
    EXPECT_EQ(near::own_gift_status(out + near::my_status_size / 4), 0u);
    EXPECT_EQ(out[near::my_status_size / 4], 0u);
    EXPECT_EQ(near::gift(5, out), near::UNKNOWN_GIFT);
    EXPECT_EQ(near::gift(0, out), near::INVALID_ID);
    EXPECT_EQ(near::gift(5, nullptr), near::INVALID_ARGUMENT);
    EXPECT_EQ(near::last_found(out), near::NEVER_FOUND_ANYBODY);
    const uint32_t memory[] = { 0x83000000, 0x40000 }, little[] = { 0x83000000, 0x3FFFF };
    EXPECT_EQ(near::start(out, memory), 0u);
    EXPECT_EQ(near::start(out, little), near::NOT_ENOUGH_MEMORY);
    EXPECT_EQ(near::named(out), 0u); // a new look around
}

// The older names of the same functions wrote nothing at all
TEST(NpNear, BothLibrariesAnswer) {
    for (const auto &[module, prefix] : { std::pair{ "SceNearUtil", "sceNear" }, std::pair{ "SceNearDialogUtil", "sceNearUtility" } }) {
        std::ifstream file(std::filesystem::path(ECV_MODULES_DIR) / module / (std::string(module) + ".cpp"), std::ios::binary);
        const std::string text{ std::istreambuf_iterator<char>(file), {} };
        for (const char *const name : { "GetDiscoveredGifts", "GetNeighbors", "GetNewNeighbors", "GetRecentNeighbors" }) {
            const size_t at = text.find("EXPORT(int, " + std::string(prefix) + name + ",");
            ASSERT_NE(at, std::string::npos) << prefix << name;
            EXPECT_LT(text.find("near::list", at), text.find("EXPORT(", at + 1)) << prefix << name;
        }
    }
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

// Fifty-eight games build an address with it; before, the text was left unwritten.
TEST(HttpUri, EscapesLikeTheConsole) {
    char out[64];
    uint32_t size = 0;
    EXPECT_EQ(http::uri::escape(out, &size, sizeof(out), "a b/~*+%", 0x03150000), 0u);
    EXPECT_STREQ(out, "a%20b%2F~%2A%2B%25");
    EXPECT_EQ(size, 19u);
    EXPECT_EQ(http::uri::escape(out, &size, sizeof(out), "~*", 0x01800000), 0u);
    EXPECT_STREQ(out, "%7E*");
    size = 0;
    EXPECT_EQ(http::uri::escape(nullptr, &size, 0, "a b", 0x03150000), 0u);
    EXPECT_EQ(size, 6u);
    EXPECT_EQ(http::uri::escape(out, nullptr, 5, "a b", 0x03150000), http::uri::NO_ROOM);
    EXPECT_EQ(http::uri::escape(nullptr, nullptr, 0, "a b", 0x03150000), http::uri::INVALID_VALUE);
}

TEST(HttpUri, UnescapesLikeTheConsole) {
    char out[64];
    uint32_t size = 0;
    EXPECT_EQ(http::uri::unescape(out, &size, sizeof(out), "a%20b%2f+", 0x03150000), 0u);
    EXPECT_STREQ(out, "a b/+");
    EXPECT_EQ(size, 6u);
    EXPECT_EQ(http::uri::unescape(out, &size, sizeof(out), "a%2", 0x03150000), http::uri::NOT_ESCAPED);
    EXPECT_EQ(http::uri::unescape(out, &size, sizeof(out), "a b", 0x01800000), http::uri::NOT_ESCAPED);
    EXPECT_EQ(http::uri::unescape(out, &size, 3, "a%20b", 0x03150000), http::uri::NO_ROOM);
}

// Thirty-nine games open the voice chat; the numbers of the ports were left unwritten.
TEST(NpVoice, PortsAreMadeJoinedAndForgotten) {
    np::Voice voice;
    np::Voice::Port in, out;
    in.type = np::Voice::IN_DEVICE;
    out.type = np::Voice::OUT_VOICE;
    uint32_t a = 99, b = 99;
    EXPECT_EQ(voice.create(a, in), np::Voice::NOT_STARTED);
    EXPECT_EQ(voice.init(), 0u);
    EXPECT_EQ(voice.init(), np::Voice::ALREADY_STARTED);
    EXPECT_EQ(voice.create(a, in), 0u);
    EXPECT_EQ(voice.create(b, out), 0u);
    EXPECT_NE(a, b);
    EXPECT_EQ(voice.join(b, a, true), np::Voice::UNKNOWN_PORT);
    EXPECT_EQ(voice.join(a, b, true), 0u);
    EXPECT_EQ(voice.state(voice.ports[a]), np::Voice::IDLE);
    EXPECT_EQ(voice.run(true), 0u);
    EXPECT_EQ(voice.state(voice.ports[a]), np::Voice::RUNNING);
    EXPECT_EQ(voice.remove(b), 0u);
    EXPECT_EQ(voice.state(voice.ports[a]), np::Voice::READY);
    EXPECT_EQ(voice.remove(b), np::Voice::UNKNOWN_PORT);
    EXPECT_EQ(voice.remove(0x40), np::Voice::INVALID_ID);
    for (uint32_t i = 1; i < np::Voice::MOST_PORTS; ++i)
        EXPECT_EQ(voice.create(b, out), 0u);
    EXPECT_EQ(voice.create(b, out), np::Voice::NO_MORE_PORTS);
    EXPECT_EQ(voice.end(), 0u);
    EXPECT_EQ(voice.end(), np::Voice::NOT_STARTED);
}
