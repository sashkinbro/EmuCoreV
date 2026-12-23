// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// Texture memory size of a cube map: the six faces must be counted, otherwise the content hash, the write trap and the
// frame capture only see the first face.
#include <gxm/functions.h>
#include <gxm/types.h>

#include <gtest/gtest.h>

#include <cstring>

namespace {
SceGxmTexture make_cube(const uint32_t size_log2, const uint32_t mip_count) {
    SceGxmTexture t;
    std::memset(&t, 0, sizeof(t));
    t.type = SCE_GXM_TEXTURE_CUBE >> 29;
    t.base_format = SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8 >> 24;
    t.width_base2 = size_log2;
    t.height_base2 = size_log2;
    t.mip_count = mip_count;
    return t;
}
} // namespace

TEST(GxmTextureSize, CubeWithoutMipsCoversAllSixFaces) {
    const SceGxmTexture t = make_cube(8, 0xF); // 256x256 RGBA8, no mips
    EXPECT_EQ(gxm::texture_size_first_mip(t), 256u * 256u * 4u);
    EXPECT_EQ(gxm::texture_size(t), 6u * 256u * 256u * 4u);
}

TEST(GxmTextureSize, CubeWithMipsStillSpansEveryFace) {
    const SceGxmTexture t = make_cube(4, 4); // 16x16, 4 mips
    EXPECT_GT(gxm::texture_size(t), 6u * gxm::texture_size_first_mip(t));
}

TEST(GxmTextureSize, PlainTextureIsUnchanged) {
    SceGxmTexture t = make_cube(8, 0xF);
    t.type = SCE_GXM_TEXTURE_SWIZZLED >> 29;
    EXPECT_EQ(gxm::texture_size(t), 256u * 256u * 4u);
}

// The levels follow each other: the offset of the level behind the last one is the size of the texture.
TEST(GxmTextureSize, ALevelBeginsWhereTheOneBeforeItEnds) {
    for (const uint32_t type : { SCE_GXM_TEXTURE_SWIZZLED >> 29, SCE_GXM_TEXTURE_LINEAR >> 29, SCE_GXM_TEXTURE_TILED >> 29 }) {
        for (const uint32_t format : { SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8 >> 24, SCE_GXM_TEXTURE_BASE_FORMAT_UBC1 >> 24, SCE_GXM_TEXTURE_BASE_FORMAT_U8 >> 24 }) {
            for (uint32_t levels = 1; levels <= 7; levels++) {
                SceGxmTexture t = make_cube(8, levels - 1);
                t.type = type;
                t.base_format = format;
                if (type != SCE_GXM_TEXTURE_SWIZZLED >> 29) { // width and height instead of their logarithms
                    t.width = 255;
                    t.height = 255;
                }
                ASSERT_EQ(t.true_mip_count(), levels);
                EXPECT_EQ(gxm::mip_offset(t, 0), 0u);
                EXPECT_EQ(gxm::mip_offset(t, levels), gxm::texture_size(t)) << type << ' ' << format << ' ' << levels;
            }
        }
    }
}
