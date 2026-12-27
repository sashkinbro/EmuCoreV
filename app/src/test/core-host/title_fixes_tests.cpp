// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// Corrections of a game's own mistakes: they may only touch the exact code they were written for.

#include <patch/title_fixes.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {
std::vector<uint8_t> code_of(const title_fixes::Fix &fix) {
    size_t size = 0;
    for (const auto &place : fix.places)
        size = std::max(size, place.offset + place.was.size() / 2);
    std::vector<uint8_t> code(size + 16, 0xAB);
    for (const auto &place : fix.places) {
        for (size_t i = 0; i < place.was.size() / 2; i++)
            code[place.offset + i] = title_fixes::hex_byte(place.was, i);
    }
    return code;
}
} // namespace

TEST(TitleFixes, TheTableIsWellFormed) {
    for (const auto &fix : title_fixes::FIXES) {
        EXPECT_EQ(fix.title_id.size(), 9u);
        EXPECT_FALSE(fix.places.empty());
        EXPECT_EQ(std::ranges::count(title_fixes::FIXES, fix.title_id, &title_fixes::Fix::title_id), 1) << fix.title_id;
        for (const auto &place : fix.places) {
            EXPECT_EQ(place.was.size(), place.now.size()) << std::hex << place.offset;
            EXPECT_EQ(place.was.size() % 4, 0u) << "whole Thumb halfwords";
            EXPECT_EQ(place.offset % 2, 0u);
            EXPECT_NE(place.was, place.now);
            for (const auto text : { place.was, place.now })
                EXPECT_EQ(text.find_first_not_of("0123456789abcdef"), std::string_view::npos);
        }
    }
}

TEST(TitleFixes, ChangesItsPlacesAndNothingElse) {
    for (const auto &fix : title_fixes::FIXES) {
        const auto before = code_of(fix);
        auto code = before;
        EXPECT_EQ(title_fixes::apply(fix.title_id, code), fix.places.size());
        std::vector<bool> inside(code.size());
        for (const auto &place : fix.places) {
            for (size_t i = 0; i < place.now.size() / 2; i++) {
                inside[place.offset + i] = true;
                EXPECT_EQ(code[place.offset + i], title_fixes::hex_byte(place.now, i));
            }
        }
        for (size_t i = 0; i < code.size(); i++) {
            if (!inside[i])
                ASSERT_EQ(code[i], before[i]) << i;
        }
        // Laid over once: the second time the old bytes are gone
        EXPECT_EQ(title_fixes::apply(fix.title_id, code), 0u);
    }
}

TEST(TitleFixes, AnotherVersionStaysAsItIs) {
    for (const auto &fix : title_fixes::FIXES) {
        for (const auto &place : fix.places) {
            auto code = code_of(fix);
            code[place.offset] ^= 1;
            const auto before = code;
            EXPECT_EQ(title_fixes::apply(fix.title_id, code), 0u);
            EXPECT_EQ(code, before) << "one place differs, so none may change";
        }
        auto shorter = code_of(fix);
        shorter.resize(shorter.size() - 17);
        const auto before = shorter;
        EXPECT_EQ(title_fixes::apply(fix.title_id, shorter), 0u);
        EXPECT_EQ(shorter, before);
        std::vector<uint8_t> none;
        EXPECT_EQ(title_fixes::apply(fix.title_id, none), 0u);
    }
}

TEST(TitleFixes, AnotherGameStaysAsItIs) {
    for (const auto &fix : title_fixes::FIXES) {
        auto code = code_of(fix);
        const auto before = code;
        for (const auto *title : { "", "PCSB00048", "PCSE00120", "NPXS10008" })
            EXPECT_EQ(title_fixes::apply(title, code), 0u);
        EXPECT_EQ(code, before);
    }
}

// Silent Hill releases the pictures of its loading screen when a loading ends; the mark "they are loaded" (byte 0xC behind the
// one r5 points to) has to go with them, or the next loading draws pictures that are gone.
TEST(TitleFixes, SilentHillForgetsThePicturesItReleases) {
    for (const auto title : { "PCSE00011", "PCSB00115" }) {
        const auto fix = std::ranges::find(title_fixes::FIXES, std::string_view(title), &title_fixes::Fix::title_id);
        ASSERT_NE(fix, std::end(title_fixes::FIXES));
        const std::string_view release = fix->places[2].now;
        // b, bl unlock, bl "lock off" (leaves r1 = 0), strb r1, [r5, #0xc], and only then the pictures: mov r0, r9; bl release
        EXPECT_EQ(release.substr(20, 4), "2973") << title;
        EXPECT_EQ(release.substr(40, 4), "4846") << title;
        // the five other pictures follow behind the first: add.w r9, r9, #0x48
        EXPECT_EQ(release.substr(52, 8), "09f14809") << title;
    }
}
