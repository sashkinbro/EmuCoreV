// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

// The rules of textures against the answers of a real console ('.' accepted, '3' invalid value, '9' unsupported).

#include <gtest/gtest.h>

#include <gxm/texture_rules.h>

#include <bit>
#include <string>

namespace {
using namespace gxm::texture_rules;

constexpr uint32_t formats[] = { 0x00000000, 0x01000000, 0x02000000, 0x03000000, 0x04000000, 0x05000000, 0x06000000, 0x07000000, 0x08000000, 0x09000000, 0x0a000000, 0x0b000000, 0x0c000000, 0x0d000000, 0x0e000000, 0x0f000000, 0x10000000, 0x11000000, 0x12000000, 0x13000000, 0x14000000, 0x15000000, 0x16000000, 0x17000000, 0x18000000, 0x19000000, 0x1a000000, 0x1b000000, 0x1f000000, 0x80000000, 0x81000000, 0x82000000, 0x83000000, 0x85000000, 0x86000000, 0x87000000, 0x88000000, 0x90000000, 0x91000000, 0x92000000, 0x94000000, 0x95000000, 0x98000000, 0x9a000000 };

char answer(uint32_t error) {
    return error == 0 ? '.' : static_cast<char>('0' + (error & 15));
}

TEST(TextureRules, FormatsOfEveryKindOfTexture) {
    constexpr SceGxmTextureType types[] = { SCE_GXM_TEXTURE_LINEAR, SCE_GXM_TEXTURE_SWIZZLED, SCE_GXM_TEXTURE_TILED, SCE_GXM_TEXTURE_LINEAR_STRIDED };
    constexpr const char *console[] = { "....", "....", "....", "....", "....", "....", "....", "....", "....", "....", "....", "....", "....", "....", "....", "....", "....", "....", "....", "....", "....", "....", "3333", "....", "....", "....", "....", "....", "....", "9.99", "9.99", "9.99", "9.99", "9.99", "9.99", "9.99", "9.99", ".9.9", ".9.9", ".9..", "....", "....", "...9", "...." };
    for (size_t i = 0; i < std::size(formats); i++) {
        std::string ours;
        for (const SceGxmTextureType type : types)
            ours += answer(refuse_format(formats[i], type));
        EXPECT_EQ(ours, console[i]) << std::hex << formats[i];
    }
}

TEST(TextureRules, AddressModes) {
    struct Row {
        SceGxmTextureType type;
        uint32_t format;
        const char *console;
    };
    constexpr Row rows[] = {
        { SCE_GXM_TEXTURE_LINEAR, 0x0c000000, ".9..9999" },
        { SCE_GXM_TEXTURE_LINEAR, 0x00000000, ".9..9999" },
        { SCE_GXM_TEXTURE_LINEAR, 0x95000000, ".9..9999" },
        { SCE_GXM_TEXTURE_LINEAR, 0x94000000, ".9..9999" },
        { SCE_GXM_TEXTURE_LINEAR, 0x1a000000, ".9..9999" },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x0c000000, "........" },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x00000000, "........" },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x85000000, "....9999" },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x95000000, "....9999" },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x94000000, "....9999" },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x1a000000, "........" },
        { SCE_GXM_TEXTURE_TILED, 0x0c000000, ".9..9999" },
        { SCE_GXM_TEXTURE_TILED, 0x00000000, ".9..9999" },
        { SCE_GXM_TEXTURE_TILED, 0x95000000, ".9..9999" },
        { SCE_GXM_TEXTURE_TILED, 0x94000000, ".9..9999" },
        { SCE_GXM_TEXTURE_TILED, 0x1a000000, ".9..9999" },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x0c000000, "99.99999" },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x00000000, "99.99999" },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x95000000, "99.99999" },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x94000000, "99.99999" },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x1a000000, "99.99999" },
        { SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY, 0x0c000000, ".9......" },
        { SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY, 0x00000000, ".9......" },
        { SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY, 0x85000000, ".9..9999" },
        { SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY, 0x95000000, ".9..9999" },
        { SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY, 0x94000000, ".9..9999" },
        { SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY, 0x1a000000, ".9......" },
        { SCE_GXM_TEXTURE_CUBE, 0x0c000000, "99.99999" },
        { SCE_GXM_TEXTURE_CUBE, 0x00000000, "99.99999" },
        { SCE_GXM_TEXTURE_CUBE, 0x85000000, "99.99999" },
        { SCE_GXM_TEXTURE_CUBE, 0x95000000, "99.99999" },
        { SCE_GXM_TEXTURE_CUBE, 0x94000000, "99.99999" },
        { SCE_GXM_TEXTURE_CUBE, 0x1a000000, "99.99999" },
    };
    for (const Row &row : rows) {
        std::string ours;
        for (uint32_t mode = 0; mode < 8; mode++)
            ours += address_mode_allowed(row.type, row.format, mode) ? '.' : '9';
        EXPECT_EQ(ours, row.console) << std::hex << row.type << ' ' << row.format;
    }
}

TEST(TextureRules, ChangeOfTheFormat) {
    struct Row {
        SceGxmTextureType type;
        uint32_t format;
        const char *console;
    };
    constexpr Row rows[] = {
        { SCE_GXM_TEXTURE_LINEAR, 0x0c000000, "999999999999..........3....9999999999.....9." },
        { SCE_GXM_TEXTURE_LINEAR, 0x00000000, "..999999999999999999993999999999999999999999" },
        { SCE_GXM_TEXTURE_LINEAR, 0x95000000, "999999999999..........3....9999999999.....9." },
        { SCE_GXM_TEXTURE_LINEAR, 0x94000000, "999999999999..........3....9999999999.....9." },
        { SCE_GXM_TEXTURE_LINEAR, 0x1a000000, "999999999999..........3....9999999999.....9." },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x0c000000, "999999999999..........3....99.............9." },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x00000000, "..999999999999999999993999999999999999999999" },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x85000000, "999999999999..........3....99.............9." },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x95000000, "999999999999..........3....99.............9." },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x94000000, "999999999999..........3....99.............9." },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x1a000000, "999999999999..........3....99.............9." },
        { SCE_GXM_TEXTURE_TILED, 0x0c000000, "999999999999..........3....9999999999.....9." },
        { SCE_GXM_TEXTURE_TILED, 0x00000000, "..999999999999999999993999999999999999999999" },
        { SCE_GXM_TEXTURE_TILED, 0x95000000, "999999999999..........3....9999999999.....9." },
        { SCE_GXM_TEXTURE_TILED, 0x94000000, "999999999999..........3....9999999999.....9." },
        { SCE_GXM_TEXTURE_TILED, 0x1a000000, "999999999999..........3....9999999999.....9." },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x0c000000, "999999999999..........3....9999999999.....9." },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x00000000, "..999999999999999999993999999999999999999999" },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x95000000, "999999999999..........3....9999999999.....9." },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x94000000, "999999999999..........3....9999999999.....9." },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x1a000000, "999999999999..........3....9999999999.....9." },
    };
    for (const Row &row : rows) {
        std::string ours;
        for (const uint32_t format : formats)
            ours += answer(refuse_format_change(row.format, format, row.type, 0));
        EXPECT_EQ(ours, row.console) << std::hex << row.type << ' ' << row.format;
    }
}

// The same question asked by a program of SDK 3.15, as nearly every game is one: another rule
TEST(TextureRules, FormatChangesOfAGame) {
    struct Row {
        SceGxmTextureType type;
        uint32_t format;
        const char *console;
    };
    constexpr Row rows[] = {
        { SCE_GXM_TEXTURE_LINEAR, 0x0c000000, "999999999999..........3....9999999999999999." },
        { SCE_GXM_TEXTURE_LINEAR, 0x00000000, "..999999999999999999993999999999999999999.99" },
        { SCE_GXM_TEXTURE_LINEAR, 0x95000000, "..999999999999999999993999999999999999999.99" },
        { SCE_GXM_TEXTURE_LINEAR, 0x94000000, "9999999999999999999999399999999999999999.999" },
        { SCE_GXM_TEXTURE_LINEAR, 0x1a000000, "999999999999..........3....9999999999999999." },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x0c000000, "999999999999..........3....9999999999999999." },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x00000000, "..99999999999999999999399999999999..99999.99" },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x85000000, "999999999999999999999939999999.9..99.999.999" },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x95000000, "..99999999999999999999399999999999..99999.99" },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x94000000, "999999999999999999999939999999.9..99.999.999" },
        { SCE_GXM_TEXTURE_SWIZZLED, 0x1a000000, "999999999999..........3....9999999999999999." },
        { SCE_GXM_TEXTURE_TILED, 0x0c000000, "999999999999..........3....9999999999999999." },
        { SCE_GXM_TEXTURE_TILED, 0x00000000, "..999999999999999999993999999999999999999.99" },
        { SCE_GXM_TEXTURE_TILED, 0x95000000, "..999999999999999999993999999999999999999.99" },
        { SCE_GXM_TEXTURE_TILED, 0x94000000, "9999999999999999999999399999999999999999.999" },
        { SCE_GXM_TEXTURE_TILED, 0x1a000000, "999999999999..........3....9999999999999999." },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x0c000000, "999999999999..........3....9999999999999999." },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x00000000, "..999999999999999999993999999999999999999.99" },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x95000000, "..999999999999999999993999999999999999999.99" },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x94000000, "9999999999999999999999399999999999999999.999" },
        { SCE_GXM_TEXTURE_LINEAR_STRIDED, 0x1a000000, "999999999999..........3....9999999999999999." },
    };
    for (const Row &row : rows) {
        std::string ours;
        for (const uint32_t format : formats)
            ours += answer(refuse_format_change(row.format, format, row.type, 0x03150000));
        EXPECT_EQ(ours, row.console) << std::hex << row.type << ' ' << row.format;
    }
}

TEST(TextureRules, LevelsOfATiledTexture) {
    EXPECT_FALSE(tiled_levels_fit(31, 64, 1));
    EXPECT_TRUE(tiled_levels_fit(32, 32, 0));
    EXPECT_TRUE(tiled_levels_fit(33, 32, 1));
    EXPECT_TRUE(tiled_levels_fit(64, 64, 2));
    EXPECT_FALSE(tiled_levels_fit(64, 64, 3));
    EXPECT_FALSE(tiled_levels_fit(1024, 16, 11));
}

TEST(TextureRules, StrideInTheControlWord) {
    constexpr uint32_t rows[][2] = { { 4, 0x90 }, { 252, 0xe0c90 }, { 256, 0xe0e90 }, { 1024, 0x3e0e90 }, { 4096, 0xfe0e90 }, { 32764, 0x7fe0c90 }, { 32768, 0x7fe0e90 }, { 32772, 0x92 }, { 65536, 0x7fe0e92 }, { 131072, 0x7fe0e96 } }; // stride, control word of the console
    for (const auto &row : rows) {
        SceGxmTexture texture = std::bit_cast<SceGxmTexture>(std::array<uint32_t, 4>{});
        texture.uaddr_mode = texture.vaddr_mode = SCE_GXM_TEXTURE_ADDR_CLAMP;
        put_stride(texture, row[0]);
        EXPECT_EQ((std::bit_cast<std::array<uint32_t, 4>>(texture)[0]), row[1]) << row[0];
    }
}

} // namespace
