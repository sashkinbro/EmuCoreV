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

// make_command (renderer/commands.h) runs for every GXM command on the guest thread: it must use the context's alloc/free
// callbacks in place, never copy the std::function (a capture larger than the small buffer would heap-allocate each time).

#include <renderer/commands.h>

#include <gtest/gtest.h>

#include <atomic>
#include <cstdlib>
#include <new>

namespace {
std::atomic<long> g_new_calls{ 0 };
std::atomic<bool> g_counting{ false };
} // namespace

void *operator new(std::size_t size) {
    if (g_counting.load(std::memory_order_relaxed))
        g_new_calls.fetch_add(1, std::memory_order_relaxed);
    if (void *p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}

void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }

TEST(CommandAlloc, MakeCommandDoesNotCopyCallbacks) {
    renderer::Command storage;
    // a capture well over the small-buffer size of std::function, like the SceGxm alloc lambda (context, kernel, mem, thread id)
    struct Capture {
        void *a;
        void *b;
        void *c;
        int d;
        void *e;
    } capture{ nullptr, nullptr, nullptr, 0, nullptr };
    int freed = 0;
    const renderer::CommandAllocFunc alloc = [capture, &storage]() {
        (void)capture;
        return &storage;
    };
    const renderer::CommandFreeFunc free_cb = [capture, &freed](renderer::Command *) {
        (void)capture;
        freed++;
    };
    ASSERT_GT(sizeof(capture), 3 * sizeof(void *));

    int status = 0;
    g_new_calls = 0;
    g_counting = true;
    for (int i = 0; i < 1000; i++)
        ASSERT_EQ(renderer::make_command(alloc, free_cb, renderer::CommandOpcode::Nop, &status, int32_t(i)), &storage);
    g_counting = false;
    EXPECT_EQ(g_new_calls.load(), 0);
    EXPECT_EQ(freed, 0);
}
