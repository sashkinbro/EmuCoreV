#include <gtest/gtest.h>

#include <mem/functions.h>
#include <mem/state.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#endif

#include <memory>

namespace {

struct TestArena {
    std::unique_ptr<MemState> state = std::make_unique<MemState>();
    uint8_t *base = nullptr;

    TestArena() {
        state->host_page_size = KiB(4);
        state->allocator.set_maximum(MiB(1) / KiB(4));
        state->allocator.allocate_at(1, 10);
#ifdef _WIN32
        base = static_cast<uint8_t *>(VirtualAlloc(nullptr, MiB(1), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        state->memory = Memory(base, [](uint8_t *ptr) {
            if (ptr)
                VirtualFree(ptr, 0, MEM_RELEASE);
        });
#endif
    }
};

} // namespace

TEST(MemProtect, ExpiredWeakOwnersArePrunedUnderOverlappingReArm) {
    TestArena arena;
    ASSERT_NE(arena.base, nullptr);

    // Repeat overlapping add_protect on an already-protected span using expiring weak owners:
    // dead callbacks must be swept instead of accumulating unboundedly in ProtectSegmentInfo::blocks.
    for (int i = 0; i < 4000; i++) {
        auto trap = std::make_shared<int>(i);
        ASSERT_TRUE(add_protect(
            *arena.state, 0x1000, 0x1000, MemPerm::ReadOnly,
            [weak = std::weak_ptr<int>(trap)](Address, bool) { return !weak.expired(); },
            std::weak_ptr<void>(trap)));
    }

    auto live_owner = std::make_shared<int>(42);
    int fired = 0;
    ASSERT_TRUE(add_protect(
        *arena.state, 0x1000, 0x1000, MemPerm::ReadOnly,
        [&fired](Address, bool) {
            fired++;
            return true;
        },
        std::weak_ptr<void>(live_owner)));

    ASSERT_EQ(arena.state->protect_tree.size(), 1u);
    EXPECT_LT(arena.state->protect_tree.begin()->second.blocks.size(), 128u);

    // Fault on the segment invokes only the still-live callback and opens the segment.
    EXPECT_TRUE(handle_access_violation(*arena.state, arena.base + 0x1200, true));
    EXPECT_EQ(fired, 1);
    EXPECT_TRUE(arena.state->protect_tree.empty());
}

TEST(MemProtect, MergesExistingSegmentAlignedAboveUnalignedSize) {
    TestArena arena;
    ASSERT_NE(arena.base, nullptr);

    int hits_top = 0;
    int hits_bottom = 0;
    // Register upper page [0x2000, 0x3000) first, then add an unaligned span starting at 0x1FF0 with size 0x40
    // whose page-aligned extent [0x1000, 0x3000) reaches 0x2000 and must merge the upper segment.
    ASSERT_TRUE(add_protect(*arena.state, 0x2000, 0x1000, MemPerm::ReadOnly, [&](Address, bool) {
        hits_top++;
        return true;
    }));
    ASSERT_TRUE(add_protect(*arena.state, 0x1FF0, 0x40, MemPerm::ReadOnly, [&](Address, bool) {
        hits_bottom++;
        return true;
    }));

    EXPECT_EQ(arena.state->protect_tree.size(), 1u);
    auto it = arena.state->protect_tree.begin();
    EXPECT_EQ(it->first, 0x1000u);
    EXPECT_EQ(it->second.size, 0x2000u);
    EXPECT_EQ(it->second.blocks.size(), 2u);

    EXPECT_TRUE(handle_access_violation(*arena.state, arena.base + 0x2500, true));
    EXPECT_EQ(hits_top, 1);
    EXPECT_EQ(hits_bottom, 1);
}

static MemPerm perm_at(MemState &state, Address address) {
    MemPerm perm = MemPerm::ReadWrite;
    is_protecting(state, address, &perm);
    return perm;
}

// what the host really allows there
static MemPerm host_perm(const TestArena &arena, Address address) {
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION info{};
    VirtualQuery(arena.base + address, &info, sizeof(info));
    return info.Protect == PAGE_NOACCESS ? MemPerm::None : info.Protect == PAGE_READONLY ? MemPerm::ReadOnly : MemPerm::ReadWrite;
#else
    return MemPerm::ReadWrite;
#endif
}

TEST(MemProtect, ClosedPagesOpenAloneAndWatchersStay) {
    TestArena arena;
    ASSERT_NE(arena.base, nullptr);
    MemState &state = *arena.state;
    int watcher = 0, touched = 0;
    const auto count = [](int &counter) { return [&counter](Address, bool) { counter++; return true; }; };
    const auto owner = std::make_shared<int>(0);
    const auto expect_host = [&](std::initializer_list<MemPerm> pages) {
        Address page = 0x1000;
        for (const MemPerm perm : pages) {
            EXPECT_EQ(host_perm(arena, page), perm) << std::hex << page;
            page += 0x1000;
        }
    };
    constexpr auto none = MemPerm::None, read = MemPerm::ReadOnly, all = MemPerm::ReadWrite;

    close_pages(state, 0x2000, 0x1000, count(touched), owner);
    close_pages(state, 0x4000, 0x2000, count(touched), owner);
    ASSERT_TRUE(add_protect(state, 0x1000, 0x4000, read, count(watcher)));
    expect_host({ read, none, read, none, none, all });
    EXPECT_EQ(perm_at(state, 0x2000), none);
    EXPECT_EQ(perm_at(state, 0x3000), read);

    // a read opens one piece, up to what the watcher allows
    ASSERT_TRUE(handle_access_violation(state, arena.base + 0x4010, false));
    EXPECT_EQ(touched, 1);
    EXPECT_EQ(watcher, 0);
    expect_host({ read, none, read, read, all, all });
    // the second thread that came for the same page
    ASSERT_TRUE(handle_access_violation(state, arena.base + 0x4010, false));
    EXPECT_EQ(watcher, 0);
    expect_host({ read, none, read, read, all, all });

    // the GPU has drawn: the watcher is told once, closed pages stay
    notify_external_write(state, 0x1000, 0x800);
    notify_external_write(state, 0x1000, 0x800);
    EXPECT_EQ(watcher, 1);
    EXPECT_EQ(touched, 1);
    expect_host({ all, none, all, all, all, all });

    // a write of a closed and watched page: both
    ASSERT_TRUE(add_protect(state, 0x2000, 0x1000, read, count(watcher)));
    ASSERT_TRUE(handle_access_violation(state, arena.base + 0x2010, true));
    EXPECT_EQ(touched, 2);
    EXPECT_EQ(watcher, 1);
    expect_host({ all, read, all, all, all, all });
    ASSERT_TRUE(handle_access_violation(state, arena.base + 0x2010, true));
    EXPECT_EQ(watcher, 2);
    expect_host({ all, all, all, all, all, all });
    EXPECT_TRUE(state.closed_pages.empty());
    EXPECT_TRUE(state.protect_tree.empty());
}

// What the emulator writes itself does not end a watch that asks for it (the write-back of a colour surface in every scene), and a write
// of the CPU after it is still seen. Other watchers on the same pages get it like any write.
TEST(MemProtect, OwnWritesLeaveTheWatchInPlace) {
    TestArena arena;
    ASSERT_NE(arena.base, nullptr);
    MemState &state = *arena.state;
    constexpr MemPerm all = MemPerm::ReadWrite, read = MemPerm::ReadOnly;
    const auto count = [](int &counter) {
        return [&counter](Address, bool) {
            counter++;
            return true;
        };
    };
    int cpu = 0, own = 0, texture = 0;
    auto surface = std::make_shared<int>(0);
    ASSERT_TRUE(add_protect(state, 0x1000, 0x2000, read, count(cpu), surface, [&own] { own++; }));
    ASSERT_TRUE(add_protect(state, 0x2000, 0x1000, read, count(texture)));

    notify_external_write(state, 0x1000, 0x2000);
    notify_external_write(state, 0x1000, 0x2000);
    EXPECT_EQ(own, 2);
    EXPECT_EQ(cpu, 0);
    EXPECT_EQ(texture, 1);
    EXPECT_EQ(host_perm(arena, 0x1000), read);
    EXPECT_EQ(host_perm(arena, 0x2000), read);

    ASSERT_TRUE(handle_access_violation(state, arena.base + 0x2010, true));
    EXPECT_EQ(cpu, 1);
    EXPECT_EQ(texture, 1);
    EXPECT_EQ(host_perm(arena, 0x1000), all);
    EXPECT_TRUE(state.protect_tree.empty());

    // the surface is gone: nothing is kept for it
    ASSERT_TRUE(add_protect(state, 0x1000, 0x1000, read, count(cpu), surface, [&own] { own++; }));
    surface.reset();
    notify_external_write(state, 0x1000, 0x10);
    EXPECT_EQ(own, 2);
    EXPECT_EQ(cpu, 1);
    EXPECT_EQ(host_perm(arena, 0x1000), all);
    EXPECT_TRUE(state.protect_tree.empty());
}

TEST(MemProtect, OverlappingClosedPages) {
    TestArena arena;
    ASSERT_NE(arena.base, nullptr);
    MemState &state = *arena.state;
    int first = 0, second = 0;
    const auto count = [](int &counter) { return [&counter](Address, bool) { counter++; return true; }; };
    const auto owner = std::make_shared<int>(0);
    auto gone = std::make_shared<int>(0);
    close_pages(state, 0x1000, 0x3000, count(first), owner);
    close_pages(state, 0x3000, 0x3000, count(second), owner);
    close_pages(state, 0x7000, 0x1000, count(second), gone);
    ASSERT_TRUE(handle_access_violation(state, arena.base + 0x1000, true));
    EXPECT_EQ(first, 1);
    EXPECT_EQ(second, 0);
    EXPECT_EQ(host_perm(arena, 0x2000), MemPerm::ReadWrite);
    EXPECT_EQ(host_perm(arena, 0x3000), MemPerm::None); // the other one still holds it
    ASSERT_TRUE(handle_access_violation(state, arena.base + 0x3000, true));
    EXPECT_EQ(second, 1);
    EXPECT_EQ(host_perm(arena, 0x3000), MemPerm::ReadWrite);
    gone.reset();
    ASSERT_TRUE(handle_access_violation(state, arena.base + 0x7000, false));
    EXPECT_EQ(second, 1);
    EXPECT_EQ(host_perm(arena, 0x7000), MemPerm::ReadWrite);
}
