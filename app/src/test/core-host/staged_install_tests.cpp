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

// What is installed stays whole until the new content is: every road of an install goes through packages/staged_install.h.

#include <packages/staged_install.h>

#include <gtest/gtest.h>

#include <fstream>
#include <iterator>

namespace {

struct Place {
    fs::path root = fs::temp_directory_path() / fs::unique_path("ecv-staged-%%%%-%%%%");
    Place() { fs::create_directories(root / "app"); }
    ~Place() {
        boost::system::error_code error;
        fs::remove_all(root, error);
    }
};

void put(const fs::path &file, const char *text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file.string(), std::ios::binary) << text;
}

std::string text_of(const fs::path &file) {
    std::ifstream in(file.string(), std::ios::binary);
    return { std::istreambuf_iterator<char>(in), {} };
}

size_t entries(const fs::path &folder) {
    return static_cast<size_t>(std::distance(fs::directory_iterator(folder), fs::directory_iterator()));
}

} // namespace

TEST(StagedInstall, TheNewFolderReplacesTheOldOneWhole) {
    Place place;
    const fs::path app = place.root / "app/PCSE00001", fresh = staged_install::beside(app, "install");
    put(app / "eboot.bin", "old");
    put(app / "only-old.bin", "x");
    put(fresh / "eboot.bin", "new");
    ASSERT_TRUE(staged_install::commit(fresh, app));
    EXPECT_EQ(text_of(app / "eboot.bin"), "new");
    EXPECT_FALSE(fs::exists(app / "only-old.bin"));
    EXPECT_EQ(entries(place.root / "app"), 1u);
}

TEST(StagedInstall, WithoutTheNewFolderTheOldOneComesBack) {
    Place place;
    const fs::path app = place.root / "app/PCSE00001";
    put(app / "eboot.bin", "old");
    EXPECT_FALSE(staged_install::commit(place.root / "app/none", app));
    EXPECT_EQ(text_of(app / "eboot.bin"), "old");
    EXPECT_EQ(entries(place.root / "app"), 1u);
}

TEST(StagedInstall, APatchIsMergedIntoACopy) {
    Place place;
    const fs::path app = place.root / "app/PCSE00001", patch = place.root / "patch/PCSE00001";
    put(app / "eboot.bin", "old");
    put(app / "data/a.bin", "a");
    put(patch / "eboot.bin", "patched");
    ASSERT_TRUE(staged_install::merge_patch(app, patch));
    EXPECT_EQ(text_of(app / "eboot.bin"), "patched");
    EXPECT_EQ(text_of(app / "data/a.bin"), "a");
    EXPECT_EQ(entries(place.root / "app"), 1u);
}

TEST(StagedInstall, APatchThatCannotBeCopiedChangesNothing) {
    Place place;
    const fs::path app = place.root / "app/PCSE00001", patch = place.root / "patch/PCSE00001";
    put(app / "a.bin", "old");
    put(app / "folder", "a file");
    put(patch / "a.bin", "patched");
    put(patch / "folder/in.bin", "x"); // a folder cannot take the place of a file: the copy stops in the middle
    EXPECT_FALSE(staged_install::merge_patch(app, patch));
    EXPECT_EQ(text_of(app / "a.bin"), "old");
    EXPECT_EQ(text_of(app / "folder"), "a file");
    EXPECT_EQ(entries(place.root / "app"), 1u);
}
