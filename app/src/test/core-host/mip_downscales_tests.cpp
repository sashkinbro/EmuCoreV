// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// Which mip levels of a texture can be made from its first one (renderer/mip_downscales.h)

#include <renderer/mip_downscales.h>

#include <gtest/gtest.h>

using renderer::MipDownscales;

namespace {
// the reflection map of Killzone Mercenary: 384x64, levels behind each other at 512x64, 256x32, ...
constexpr uint32_t base = 0x66be2000;

MipDownscales chain(int count) {
    const MipDownscales::Level levels[] = {
        { base, 0x66c02000, 1536, 768, 192, 32 },
        { 0x66c02000, 0x66c0a000, 768, 384, 96, 16 },
        { 0x66c0a000, 0x66c0c000, 384, 192, 48, 8 },
        { 0x66c0c000, 0x66c0c800, 192, 96, 24, 4 },
    };
    MipDownscales m;
    for (int i = 0; i < count; i++)
        m.note(levels[i]);
    return m;
}
} // namespace

TEST(MipDownscales, FullChain) {
    EXPECT_EQ(chain(4).known(base, 384, 64, 5), 5u);
    EXPECT_EQ(chain(4).known(base, 384, 64, 3), 3u);
    EXPECT_EQ(chain(4).known(base, 384, 64, 7), 5u);
}

TEST(MipDownscales, NothingKnown) {
    EXPECT_EQ(MipDownscales{}.known(base, 384, 64, 5), 1u);
    EXPECT_EQ(chain(4).known(base + 0x1000, 384, 64, 5), 1u);
    EXPECT_EQ(chain(4).known(base, 256, 64, 5), 1u);
    EXPECT_EQ(chain(4).known(base, 0, 0, 5), 1u);
}

TEST(MipDownscales, StopsAtTheFirstGap) {
    MipDownscales m = chain(4);
    m.drop(0x66c0a000, 0x66c0a004);
    EXPECT_EQ(m.known(base, 384, 64, 5), 2u);
    m.drop(0x66c02000 + 768 * 32, 0x66c0a000); // behind the last row of the first one
    EXPECT_EQ(m.known(base, 384, 64, 5), 2u);
    m.drop(0x66c02000 + 768 * 32 - 1, 0x66c0a000);
    EXPECT_EQ(m.known(base, 384, 64, 5), 1u);
}

TEST(MipDownscales, OtherStrideOrSourceIsNoLevel) {
    MipDownscales m;
    m.note({ base, 0x66c02000, 1536, 1024, 192, 32 });
    EXPECT_EQ(m.known(base, 384, 64, 5), 1u);
    m.clear();
    m.note({ base + 4, 0x66c02000, 1536, 768, 192, 32 });
    EXPECT_EQ(m.known(base, 384, 64, 5), 1u);
}

TEST(MipDownscales, RowsAreAlignedToEightPixels) {
    MipDownscales m;
    m.note({ 0x1000, 0x1000 + 16 * 16 * 4, 64, 32, 8, 8 });
    m.note({ 0x1400, 0x1400 + 8 * 8 * 4, 32, 32, 4, 4 });
    m.note({ 0x1500, 0x1500 + 8 * 4 * 4, 32, 32, 2, 2 });
    EXPECT_EQ(m.known(0x1000, 16, 16, 5), 4u);
}

TEST(MipDownscales, KeepsTheNewest) {
    MipDownscales m = chain(4);
    for (uint32_t i = 0; i < MipDownscales::max_levels - 4; i++)
        m.note({ 0x100, 0x1000 + i * 0x100, 64, 32, 8, 8 });
    EXPECT_EQ(m.known(base, 384, 64, 5), 5u);
    m.note({ 0x100, 0x90000, 64, 32, 8, 8 });
    EXPECT_EQ(m.known(base, 384, 64, 5), 1u);
}
