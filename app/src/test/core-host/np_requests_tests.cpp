// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// np/requests.h: the requests of SceNpScore and SceNpTus. Jetpack Joyride asked for the scores of friends, was told "done" by a function
// that did nothing, took what lay in its memory for the outcome and waited for ever.

#include <gtest/gtest.h>

#include <np/requests.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>

namespace {

constexpr int32_t code(const np::CommunityError error) { return static_cast<int32_t>(error); }

TEST(NpRequests, AnOperationWithoutANetworkEndsAndSaysWhy) {
    np::Requests requests;
    ASSERT_EQ(requests.init(), 0);
    const int32_t context = requests.create_context();
    ASSERT_GT(context, 0);
    const int32_t request = requests.create_request(context);
    ASSERT_GT(request, 0);
    ASSERT_NE(request, context);
    EXPECT_EQ(requests.start(request, np::COMMUNITY_NO_LOGIN, true), 0);
    int32_t result = 0x12345678;
    EXPECT_EQ(requests.poll(request, &result), 1);
    EXPECT_EQ(result, 0x12345678); // nothing is written before it is over
    EXPECT_EQ(requests.poll(request, &result), 0);
    EXPECT_EQ(result, code(np::COMMUNITY_NO_LOGIN));
    EXPECT_EQ(requests.poll(request, nullptr), 0); // a game need not want to know
    EXPECT_EQ(requests.delete_request(request), 0);
    EXPECT_EQ(requests.poll(request, &result), code(np::COMMUNITY_INVALID_ID));
}

TEST(NpRequests, TheOtherWaysToTheOutcome) {
    np::Requests requests;
    requests.init();
    const int32_t request = requests.create_request(requests.create_context());
    int32_t result = 0;
    EXPECT_EQ(requests.start(request, np::COMMUNITY_NO_LOGIN, false), code(np::COMMUNITY_NO_LOGIN)); // synchronous
    requests.start(request, np::COMMUNITY_NO_LOGIN, true);
    EXPECT_EQ(requests.wait(request, &result), 0);
    EXPECT_EQ(result, code(np::COMMUNITY_NO_LOGIN));
    requests.start(request, np::COMMUNITY_NO_LOGIN, true);
    EXPECT_EQ(requests.abort(request), 0);
    requests.wait(request, &result);
    EXPECT_EQ(result, code(np::COMMUNITY_ABORTED));
}

TEST(NpRequests, WrongCallsGetTheErrorsOfTheConsole) {
    np::Requests requests;
    int32_t result = 7;
    EXPECT_EQ(requests.create_context(), code(np::COMMUNITY_NOT_INITIALIZED));
    EXPECT_EQ(requests.poll(1, &result), code(np::COMMUNITY_NOT_INITIALIZED));
    EXPECT_EQ(requests.wait(1, &result), code(np::COMMUNITY_NOT_INITIALIZED));
    EXPECT_EQ(requests.term(), code(np::COMMUNITY_NOT_INITIALIZED));
    EXPECT_EQ(requests.init(), 0);
    EXPECT_EQ(requests.init(), code(np::COMMUNITY_ALREADY_INITIALIZED));
    const int32_t context = requests.create_context();
    EXPECT_EQ(requests.create_request(0), code(np::COMMUNITY_INVALID_ID));
    EXPECT_EQ(requests.start(context, np::COMMUNITY_NO_LOGIN, true), code(np::COMMUNITY_INVALID_ID)); // a context is no request
    EXPECT_EQ(requests.set_timeout(context, 1000), code(np::COMMUNITY_INVALID_ARGUMENT));
    EXPECT_EQ(requests.set_timeout(context, 10'000'000), 0);
    EXPECT_EQ(result, 7);
    for (size_t i = 0; i < np::Requests::max_objects; i++)
        EXPECT_GT(requests.create_request(context), 0);
    EXPECT_EQ(requests.create_request(context), code(np::COMMUNITY_TOO_MANY_OBJECTS));
    EXPECT_EQ(requests.term(), 0);
    EXPECT_TRUE(requests.requests.empty());
}

// "Done" from a function that does nothing leaves the outcome unwritten, and a window that never says "closed" is waited for as long as the
// game runs. No library a game asks again and again may have such a function.
TEST(NpRequests, NothingAGameWaitsForIsEmpty) {
    size_t files = 0;
    std::string empty;
    for (const auto &entry : std::filesystem::recursive_directory_iterator(ECV_MODULES_DIR)) {
        const std::string library = entry.path().parent_path().filename().string();
        if (entry.path().extension() != ".cpp" || (!library.starts_with("SceNp") && library != "SceCommonDialog"))
            continue;
        std::ifstream file(entry.path(), std::ios::binary);
        const std::string text{ std::istreambuf_iterator<char>(file), {} };
        static const std::regex function(R"(EXPORT\(\w+, (\w+)[^{]*\{([^}]*)\})");
        static const std::regex asked("Async$|Poll|DialogGetStatus$|DialogInit$");
        for (std::sregex_iterator it(text.begin(), text.end(), function), end; it != end; ++it)
            if (std::regex_search((*it)[1].str(), asked) && (*it)[2].str().find("return UNIMPLEMENTED()") != std::string::npos)
                empty += (*it)[1].str() + ' ';
        files++;
    }
    EXPECT_GT(files, 15u);
    EXPECT_EQ(empty, "");
}

} // namespace
