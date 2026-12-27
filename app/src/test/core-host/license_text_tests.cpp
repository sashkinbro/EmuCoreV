// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// A license picked as a file is often a text with the zRIF key.

#include <packages/license_text.h>

#include <gtest/gtest.h>

using license_text::find_key;

namespace {
const std::string KEY = "KO5ifR1dQ+aaaabbbbccccddddeeeeffff0123456789/abcdefABCDEF+xyzXYZ0123456789==";
}

TEST(LicenseText, TheKeyIsFoundHoweverTheFileWasMade) {
    EXPECT_EQ(find_key(KEY), KEY);
    EXPECT_EQ(find_key(KEY + "\r\n"), KEY);
    EXPECT_EQ(find_key("\xEF\xBB\xBF" + KEY + "\n\n"), KEY);
    EXPECT_EQ(find_key("  \t" + KEY + "  "), KEY);
    EXPECT_EQ(find_key("zRIF: " + KEY + "\n"), KEY);
    EXPECT_EQ(find_key("zRIF\n" + KEY + "\n"), KEY);
    EXPECT_EQ(find_key("\"" + KEY + "\""), KEY);
}

TEST(LicenseText, AKeyBrokenIntoLinesIsPutTogether) {
    EXPECT_EQ(find_key(KEY.substr(0, 40) + "\r\n" + KEY.substr(40) + "\r\n"), KEY);
}

TEST(LicenseText, OtherFilesHaveNoKey) {
    EXPECT_EQ(find_key(""), "");
    EXPECT_EQ(find_key("this is not a license"), "");
    EXPECT_EQ(find_key(std::string(512, '\0')), "") << "a .rif is not a text";
    EXPECT_EQ(find_key(KEY + std::string(1, '\x01')), "");
    EXPECT_EQ(find_key(std::string(license_text::LONGEST_FILE + 1, 'A')), "");
}
