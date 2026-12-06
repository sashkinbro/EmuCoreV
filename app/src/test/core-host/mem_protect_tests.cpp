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
