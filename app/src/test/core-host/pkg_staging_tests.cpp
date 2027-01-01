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

// The PKG installer's free-space rule and the cleanup of staging left by an interrupted install.
// Packages of 2 to 4 GiB (a collection with a 1.8 GiB archive) need about three times their size on disk.

#include <packages/pkg_staging.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace {

namespace stdfs = std::filesystem;

constexpr uint64_t kGiB = 1024ull * 1024 * 1024;

struct TempDir {
    stdfs::path path;
    TempDir() {
        path = stdfs::temp_directory_path() / ("pkg_staging_test_" + std::to_string(reinterpret_cast<uintptr_t>(this)));
        stdfs::remove_all(path);
        stdfs::create_directories(path);
    }
    ~TempDir() {
        std::error_code error;
        stdfs::remove_all(path, error);
    }
};

void make_staging(const stdfs::path &dir) {
    stdfs::create_directories(dir / "sce_sys");
    std::ofstream(dir / "sce_sys" / "param.sfo") << "x";
    std::ofstream(dir / "data.bin") << "payload";
}

TEST(PkgStaging, RequiredBytesIsOneCopyPlusSlack) {
    EXPECT_EQ(pkg_staging::required_bytes(0), pkg_staging::kSlackBytes);
    // a 3.12 GB package (Uncharted) is decrypted in place: 4.9 GB free are enough for it
    EXPECT_EQ(pkg_staging::required_bytes(3'121'105'264ull), 3'121'105'264ull + pkg_staging::kSlackBytes);
    EXPECT_EQ(pkg_staging::check_space(4'934'291'456ull, 3'121'105'264ull), pkg_staging::SpaceCheck::Enough);
    // no 32-bit wrap for packages beyond 2 GiB
    EXPECT_GT(pkg_staging::required_bytes(5 * kGiB), 5 * kGiB);
}

TEST(PkgStaging, SpaceCheckRefusesOnlyWhatDoesNotFit) {
    const uint64_t data = 1'921'871'920ull; // Metal Gear Solid 3 HD (1.92 GB)
    const uint64_t need = pkg_staging::required_bytes(data);
    EXPECT_EQ(pkg_staging::check_space(need, data), pkg_staging::SpaceCheck::Enough);
    EXPECT_EQ(pkg_staging::check_space(need - 1, data), pkg_staging::SpaceCheck::NotEnough);
    EXPECT_EQ(pkg_staging::check_space(100 * kGiB, data), pkg_staging::SpaceCheck::Enough);
    // a file system that reports nothing is not a full disk
    EXPECT_EQ(pkg_staging::check_space(0, data), pkg_staging::SpaceCheck::Unknown);
}

TEST(PkgStaging, RemovesOnlyTheStagingOfTheSameTitle) {
    TempDir tmp;
    make_staging(tmp.path / "PCSB00176");                  // the installed title
    make_staging(tmp.path / "PCSB00176.pkg-ab12-cd34");     // interrupted install: extracted tree
    make_staging(tmp.path / "PCSB00176.pkg-ab12-cd34_dec"); // ... and its decrypted tree
    make_staging(tmp.path / "PCSB00176.backup-ee01");       // may be the only copy of the previous install
    make_staging(tmp.path / "PCSB00176.patch-ff02");
    make_staging(tmp.path / "PCSF00482.pkg-1111");          // another title's install (maybe running)
    make_staging(tmp.path / "PCSB001760.pkg-2222");         // a longer title id with the same prefix

    EXPECT_EQ(pkg_staging::remove_stale_staging(tmp.path, "PCSB00176"), 2u);

    EXPECT_TRUE(stdfs::exists(tmp.path / "PCSB00176" / "data.bin"));
    EXPECT_FALSE(stdfs::exists(tmp.path / "PCSB00176.pkg-ab12-cd34"));
    EXPECT_FALSE(stdfs::exists(tmp.path / "PCSB00176.pkg-ab12-cd34_dec"));
    EXPECT_TRUE(stdfs::exists(tmp.path / "PCSB00176.backup-ee01"));
    EXPECT_TRUE(stdfs::exists(tmp.path / "PCSB00176.patch-ff02"));
    EXPECT_TRUE(stdfs::exists(tmp.path / "PCSF00482.pkg-1111"));
    EXPECT_TRUE(stdfs::exists(tmp.path / "PCSB001760.pkg-2222"));
}

TEST(PkgStaging, MissingParentIsNotAnError) {
    TempDir tmp;
    EXPECT_EQ(pkg_staging::remove_stale_staging(tmp.path / "nope", "PCSB00176"), 0u);
    EXPECT_EQ(pkg_staging::remove_stale_staging(tmp.path, "PCSB00176"), 0u);
}

TEST(PkgStaging, FilesWithTheStagingPrefixAreLeftAlone) {
    TempDir tmp;
    std::ofstream(tmp.path / "PCSB00176.pkg-note.txt") << "not a directory";
    EXPECT_EQ(pkg_staging::remove_stale_staging(tmp.path, "PCSB00176"), 0u);
    EXPECT_TRUE(stdfs::exists(tmp.path / "PCSB00176.pkg-note.txt"));
}

} // namespace
