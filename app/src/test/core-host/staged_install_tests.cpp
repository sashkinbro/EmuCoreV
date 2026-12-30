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

TEST(StagedInstall, APatchTakesThePlacesOfTheFilesItChanges) {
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

// Android ended the process in the middle of a merge: some files are in, the version is still the old one.
TEST(StagedInstall, AStoppedMergeIsFinishedAtTheNextStart) {
    Place place;
    const fs::path apps = place.root / "app", app = apps / "PCSE00001", rest = apps / "PCSE00001.merge-12ab";
    put(app / "eboot.bin", "patched");
    put(app / "data/a.bin", "a");
    put(app / "sce_sys/param.sfo", "01.00");
    put(rest / "data/new/b.bin", "b");
    put(rest / "sce_sys/param.sfo", "01.02");
    put(apps / "PCSE00002.merge-34cd/eboot.bin", "of a deleted game");
    EXPECT_EQ(staged_install::finish_stopped_merges(apps), 1u);
    EXPECT_EQ(text_of(app / "eboot.bin"), "patched");
    EXPECT_EQ(text_of(app / "data/a.bin"), "a");
    EXPECT_EQ(text_of(app / "data/new/b.bin"), "b");
    EXPECT_EQ(text_of(app / "sce_sys/param.sfo"), "01.02");
    EXPECT_EQ(entries(apps), 1u);
    EXPECT_EQ(staged_install::finish_stopped_merges(apps), 0u);
    EXPECT_EQ(staged_install::finish_stopped_merges(place.root / "none"), 0u);
}

// The next patch waits for the rest of the one before it, and a game installed anew has nothing to do with it.
TEST(StagedInstall, TheRestOfAStoppedMergeGoesInBeforeTheNextPatchAndNotIntoANewCopy) {
    Place place;
    const fs::path apps = place.root / "app", app = apps / "PCSE00001", patch = place.root / "patch/PCSE00001.pkg-1";
    put(app / "eboot.bin", "old");
    put(apps / "PCSE00001.merge-12ab/data/b.bin", "first");
    put(apps / "PCSE00001.merge-12ab/eboot.bin", "first");
    put(patch / "eboot.bin", "second");
    ASSERT_TRUE(staged_install::merge_patch(app, patch));
    EXPECT_EQ(text_of(app / "eboot.bin"), "second");
    EXPECT_EQ(text_of(app / "data/b.bin"), "first");
    EXPECT_EQ(entries(apps), 1u);

    put(apps / "PCSE00001.merge-56ef/eboot.bin", "stale");
    const fs::path fresh = apps / "PCSE00001.pkg-2";
    put(fresh / "eboot.bin", "fresh");
    ASSERT_TRUE(staged_install::commit(fresh, app));
    staged_install::finish_stopped_merges(apps);
    EXPECT_EQ(text_of(app / "eboot.bin"), "fresh");
    EXPECT_EQ(entries(apps), 1u);
}

TEST(StagedInstall, APatchThatDoesNotFitChangesNothing) {
    Place place;
    const fs::path app = place.root / "app/PCSE00001", patch = place.root / "patch/PCSE00001";
    put(app / "a.bin", "old");
    put(app / "folder", "a file");
    put(patch / "a.bin", "patched");
    put(patch / "folder/in.bin", "x"); // a folder cannot take the place of a file
    EXPECT_FALSE(staged_install::merge_patch(app, patch));
    EXPECT_EQ(text_of(app / "a.bin"), "old");
    EXPECT_EQ(text_of(app / "folder"), "a file");
    EXPECT_EQ(entries(place.root / "app"), 1u);
}

// Incremental updates (their file name ends in -SP-PE.pkg) list unchanged files with a mark and no data: known by the
// first of them, before gigabytes are unpacked. Entries of UP9000-PCSA00107 01.12 and of its whole package.
TEST(StagedInstall, AStepOfAnUpdateIsKnownByTheFilesItLeavesOut) {
    EXPECT_TRUE(staged_install::is_left_out_entry(0xA0007003, 0));
    EXPECT_TRUE(staged_install::is_left_out_entry(0xA0007016, 0));
    EXPECT_FALSE(staged_install::is_left_out_entry(0xA0000803, 1588));
    EXPECT_FALSE(staged_install::is_left_out_entry(0xA0007818, 1088)); // digs.bin, in every package
    EXPECT_FALSE(staged_install::is_left_out_entry(0xA0000003, 0)); // a file that is really empty
}

// 30 Dec 2026: one icon that the emulator was not allowed to look at threw out of the library scan and the core did not
// start at all. A name longer than any file system takes gives the same kind of answer: an error, not "absent"
TEST(LibraryScan, AFileThatCannotBeLookedAtIsAbsentAndNothingIsThrown) {
    Place place;
    put(place.root / "app/PCSX00001/sce_sys/param.sfo", "sfo");
    put(place.root / "app/loose.txt", "text");
    const fs::path refused = place.root / "app" / std::string(40000, 'a');
    boost::system::error_code error;
    ASSERT_EQ(fs::status(refused, error).type(), fs::status_error) << "this system answers otherwise: the test shows nothing";

    EXPECT_FALSE(fs_utils::is_there(refused));
    EXPECT_FALSE(fs_utils::is_folder(refused));
    EXPECT_EQ(fs_utils::write_time(refused), -1);
    EXPECT_TRUE(fs_utils::folders_in(refused).empty());

    EXPECT_TRUE(fs_utils::is_there(place.root / "app/PCSX00001/sce_sys/param.sfo"));
    EXPECT_GT(fs_utils::write_time(place.root / "app/PCSX00001/sce_sys/param.sfo"), 0);
    EXPECT_EQ(fs_utils::write_time(place.root / "app/none"), -1);
    const auto folders = fs_utils::folders_in(place.root / "app");
    ASSERT_EQ(folders.size(), 1u);
    EXPECT_EQ(folders[0].filename().string(), "PCSX00001");
}
