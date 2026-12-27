// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

// A deferred GXM context gets its memory from a callback of the game. It has to run on the thread that draws. After a quick load it ran on the
// main thread of the game instead, which slept: the drawing thread waited for ever and with it the whole game (Sly 2, saved in the museum).
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>

namespace {

std::string module_source() {
    std::ifstream file(std::filesystem::path(ECV_MODULES_DIR) / "SceGxm" / "SceGxm.cpp", std::ios::binary);
    return { std::istreambuf_iterator<char>(file), {} };
}

std::string body_of(const std::string &text, const std::string &name) {
    const size_t start = text.find(name);
    return start == std::string::npos ? std::string() : text.substr(start, text.find("\n}", start) - start);
}

TEST(GxmMemoryCallback, NoContextRemembersAThread) {
    const std::string text = module_source();
    // every place that gives a context its allocator: created, a list begun, loaded from a quick save
    static const std::regex allocator(R"(alloc_func = \[([^\]]*)\]\(\) \{\s*return \w+->allocate_new_command\(([^;]*)\);)");
    size_t places = 0;
    for (std::sregex_iterator it(text.begin(), text.end(), allocator), end; it != end; ++it) {
        places++;
        EXPECT_EQ((*it)[0].str().find("thread"), std::string::npos) << (*it)[0].str();
    }
    EXPECT_EQ(places, 3u);
}

TEST(GxmMemoryCallback, RunsOnTheThreadThatAskedAndHoldsNobodyUp) {
    const std::string body = body_of(module_source(), "static Ptr<void> gxmRunDeferredMemoryCallback(");
    ASSERT_FALSE(body.empty());
    EXPECT_NE(body.find("g_tls_guest_thread"), std::string::npos);
    EXPECT_EQ(body.find("get_thread("), std::string::npos);
    // two threads are inside their callbacks at the same time
    EXPECT_NE(body.find("std::shared_lock<std::shared_mutex>"), std::string::npos);
    EXPECT_EQ(body.find("std::lock_guard"), std::string::npos);
}

} // namespace
