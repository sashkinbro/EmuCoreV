// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// High accuracy GPU resolution: user's per-game override, then the global option, then the built-in title default.

#include <config/title_defaults.h>

#include <gtest/gtest.h>

using namespace config::title_defaults;

TEST(TitleDefaults, TableHasTheKnownTitlesAndEveryRegion) {
    for (const char *id : { "PCSB00356", "PCSG00353", "PCSE00383", "PCSE00001", "PCSG00001" })
        EXPECT_TRUE(high_accuracy(id)) << id;
    EXPECT_FALSE(high_accuracy("PCSE00291"));
    for (const char *id : { "PCSA00099", "PCSA00144", "PCSC00048", "PCSC00064", "PCSD00072", "PCSF00214", "PCSF00476" })
        EXPECT_FALSE(high_accuracy(id)) << id; // Tearaway renders correctly with the default sync and mapping
    EXPECT_FALSE(high_accuracy(""));
    EXPECT_FALSE(high_accuracy("PCSA0014"));
}

TEST(TitleDefaults, TableHasNoDuplicates) {
    for (size_t i = 0; i < std::size(HIGH_ACCURACY_TITLES); ++i)
        for (size_t j = i + 1; j < std::size(HIGH_ACCURACY_TITLES); ++j)
            EXPECT_NE(HIGH_ACCURACY_TITLES[i], HIGH_ACCURACY_TITLES[j]);
}

TEST(TitleDefaults, ListedTitleIsOnUnlessTheUserOverridesItOff) {
    auto r = resolve_high_accuracy(false, true, std::nullopt);
    EXPECT_TRUE(r.value);
    EXPECT_EQ(r.source, Source::TitleDefault);
    r = resolve_high_accuracy(false, true, false);
    EXPECT_FALSE(r.value);
    EXPECT_EQ(r.source, Source::UserOverride);
    r = resolve_high_accuracy(false, true, true);
    EXPECT_TRUE(r.value);
    EXPECT_EQ(r.source, Source::UserOverride);
}

TEST(TitleDefaults, GlobalOnStaysOnForEveryTitle) {
    EXPECT_TRUE(resolve_high_accuracy(true, false, std::nullopt).value);
    auto r = resolve_high_accuracy(true, true, std::nullopt);
    EXPECT_TRUE(r.value);
    EXPECT_EQ(r.source, Source::Global);
    EXPECT_FALSE(resolve_high_accuracy(true, false, false).value); // an explicit per-game off still wins
}

TEST(TitleDefaults, UnlistedTitleFollowsGlobal) {
    auto r = resolve_high_accuracy(false, false, std::nullopt);
    EXPECT_FALSE(r.value);
    EXPECT_EQ(r.source, Source::Global);
    EXPECT_TRUE(resolve_high_accuracy(false, false, true).value);
}

TEST(TitleDefaults, SourceNames) {
    EXPECT_STREQ(source_name(Source::Global), "global");
    EXPECT_STREQ(source_name(Source::TitleDefault), "title-default");
    EXPECT_STREQ(source_name(Source::UserOverride), "user-override");
}
