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

// A translation lies over a game (ux0:rePatch/<title>): the game reads the new files, its own stay as they were.

#include <io/functions.h>
#include <io/state.h>
#include <io/vfs.h>

#include <gtest/gtest.h>

#include <fstream>
#include <iterator>
#include <set>

namespace {

struct Game {
    fs::path root = fs::temp_directory_path() / fs::unique_path("ecv-overlay-%%%%-%%%%");
    IOState io{};

    Game() {
        io.app_path = io.title_id = io.addcont = io.savedata = "PCSE00001";
        io.user_id = "00";
        io.case_isens_find_enabled = true;
        put("app/PCSE00001/data/text.pak", "english");
        put("app/PCSE00001/data/sound.pak", "sound");
        put("app/PCSE00001/eboot.bin", "program");
        put("app/PCSE00001/sce_sys/param.sfo", "own name");
        init_device_paths(io);
    }
    ~Game() {
        io_deinit(io);
        boost::system::error_code error;
        fs::remove_all(root, error);
    }

    void put(const std::string &file, const std::string &text) const {
        const fs::path path = root / "ux0" / file;
        fs::create_directories(path.parent_path());
        std::ofstream(path.string(), std::ios::binary) << text;
    }
    std::string on_disk(const std::string &file) const {
        std::ifstream in((root / "ux0" / file).string(), std::ios::binary);
        return { std::istreambuf_iterator<char>(in), {} };
    }
    void start() { init_game_overlay(io, root); }

    std::string read(const char *path, const int flags = SCE_O_RDONLY) {
        const SceUID fd = open_file(io, path, flags, root, "test");
        if (fd < 0)
            return "error";
        char text[64]{};
        const int size = read_file(text, io, fd, sizeof(text), "test");
        close_file(io, fd, "test");
        return { text, static_cast<size_t>(std::max(size, 0)) };
    }
    SceOff size_of(const char *path) {
        SceIoStat stat{};
        return stat_file(io, path, &stat, root, "test") < 0 ? -1 : stat.st_size;
    }
    std::multiset<std::string> list(const char *path) {
        std::multiset<std::string> names;
        const SceUID fd = open_dir(io, path, root, "test");
        if (fd < 0)
            return { "error" };
        SceIoDirent entry{};
        while (read_dir(io, fd, &entry, root, "test") > 0)
            names.insert(entry.d_name);
        close_dir(io, fd, "test");
        return names;
    }
};

} // namespace

// A path the system refuses to look at (a folder without the rights for it, here a name longer than it takes) is a file
// that is not there. An exception out of any of these ended the emulator without a word.
TEST(FilesOfAGame, APathTheSystemRefusesIsAnswered) {
    Game game;
    boost::system::error_code error;
    const std::string name(40000, 'a');
    ASSERT_EQ(fs::status(game.root / "ux0" / name, error).type(), fs::status_error) << "this system answers otherwise: the test shows nothing";

    for (const std::string &path : { "ux0:" + name, "app0:" + name }) {
        SCOPED_TRACE(path.substr(0, 5));
        const char *file = path.c_str();
        SceIoStat stat{};
        EXPECT_LT(open_file(game.io, file, SCE_O_RDONLY, game.root, "test"), 0);
        EXPECT_LT(stat_file(game.io, file, &stat, game.root, "test"), 0);
        EXPECT_LT(open_dir(game.io, file, game.root, "test"), 0);
        EXPECT_NO_THROW(open_file(game.io, file, SCE_O_WRONLY | SCE_O_CREAT, game.root, "test", true));
        EXPECT_NO_THROW(change_stat(game.io, file, &stat, SCE_CST_SIZE, game.root, "test"));
        EXPECT_NO_THROW(create_dir(game.io, file, 0777, game.root, "test"));
        EXPECT_NO_THROW(create_dir(game.io, file, 0777, game.root, "test", true));
        EXPECT_NO_THROW(remove_file(game.io, file, game.root, "test"));
        EXPECT_NO_THROW(remove_dir(game.io, file, game.root, "test"));
        EXPECT_NO_THROW(remove_dir(game.io, file, game.root, "test", true));
        EXPECT_NO_THROW(rename(game.io, file, "ux0:data/b", game.root, "test"));
        EXPECT_NO_THROW(rename(game.io, "ux0:app/PCSE00001/eboot.bin", file, game.root, "test"));
    }
    EXPECT_EQ(vfs::get_directory_used_size(VitaIoDevice::ux0, name, game.root), 0u);
    EXPECT_TRUE(fs_utils::is_empty(game.root / name));
    EXPECT_FALSE(fs_utils::is_file(game.root / name));
}

TEST(GameOverlay, AGameWithoutOneHasNone) {
    Game game;
    game.start();
    EXPECT_EQ(game.io.overlay, nullptr);
    EXPECT_EQ(game.read("app0:data/text.pak"), "english");
    fs::create_directories(game.root / "ux0/rePatch/PCSE00001/empty");
    game.put("rePatch/PCSE00002/data/text.pak", "of another game");
    game.start();
    EXPECT_EQ(game.read("app0:data/text.pak"), "english");
}

TEST(GameOverlay, TheGameReadsTheTranslationAndKeepsItsOwnFiles) {
    Game game;
    game.put("rePatch/PCSE00001/Data/TEXT.pak", "ukrainian text");
    game.start();
    ASSERT_NE(game.io.overlay, nullptr);
    EXPECT_EQ(game.read("app0:data/text.pak"), "ukrainian text");
    EXPECT_EQ(game.read("app0:/data/text.pak"), "ukrainian text");
    EXPECT_EQ(game.read("ux0:app/PCSE00001/data/text.pak"), "ukrainian text");
    EXPECT_EQ(game.size_of("app0:data/text.pak"), 14);
    EXPECT_EQ(game.read("app0:data/sound.pak"), "sound");
    EXPECT_EQ(expand_path(game.io, "app0:data/text.pak", game.root).filename().string(), "TEXT.pak");
    EXPECT_EQ(game.on_disk("app/PCSE00001/data/text.pak"), "english");
}

TEST(GameOverlay, TheProgramAndItsModulesComeFromItToo) {
    Game game;
    game.put("rePatch/PCSE00001/eboot.bin", "changed program");
    game.start();
    std::vector<uint8_t> data;
    ASSERT_TRUE(read_game_file(game.io, data, game.root, "eboot.bin"));
    EXPECT_EQ(std::string(data.begin(), data.end()), "changed program");
    ASSERT_TRUE(read_game_file(game.io, data, game.root, "data/sound.pak"));
    EXPECT_EQ(std::string(data.begin(), data.end()), "sound");
}

TEST(GameOverlay, NewFilesAndFoldersAreListedOnce) {
    Game game;
    game.put("rePatch/PCSE00001/data/TEXT.PAK", "a");
    game.put("rePatch/PCSE00001/data/font.pak", "b");
    game.put("rePatch/PCSE00001/data/uk/menu.txt", "c");
    game.start();
    EXPECT_EQ(game.list("app0:data"), (std::multiset<std::string>{ "font.pak", "sound.pak", "text.pak", "uk" }));
    EXPECT_EQ(game.list("app0:data/uk"), (std::multiset<std::string>{ "menu.txt" }));
    EXPECT_EQ(game.read("app0:data/uk/menu.txt"), "c");
    EXPECT_EQ(game.read("app0:data/nothing.txt"), "error");
}

TEST(GameOverlay, WhichGameItIsStaysTheGames) {
    Game game;
    game.put("rePatch/PCSE00001/sce_sys/param.sfo", "of another region");
    game.put("rePatch/PCSE00001/.ecv/translation.json", "{}");
    game.put("rePatch/PCSE00001/data/text.pak", "x");
    game.start();
    EXPECT_EQ(game.read("app0:sce_sys/param.sfo"), "own name");
    EXPECT_EQ(game.io.overlay->file_count(), 1u);
    EXPECT_FALSE(game.list("app0:").contains(".ecv"));
}

TEST(GameOverlay, NothingIsEverWrittenIntoIt) {
    Game game;
    game.put("rePatch/PCSE00001/data/text.pak", "translated");
    game.start();
    EXPECT_LT(open_file(game.io, "app0:data/text.pak", SCE_O_WRONLY | SCE_O_TRUNC, game.root, "test"), 0);
    EXPECT_EQ(game.on_disk("rePatch/PCSE00001/data/text.pak"), "translated");
}

TEST(GameOverlay, TheAdditionalContentHasItsOwn) {
    Game game;
    game.put("addcont/PCSE00001/DLC1/text.txt", "english");
    game.put("reAddcont/PCSE00001/DLC1/text.txt", "ukrainian");
    game.start();
    EXPECT_EQ(game.read("addcont0:DLC1/text.txt"), "ukrainian");
}

TEST(GameOverlay, TheNextGameDoesNotInheritIt) {
    Game game;
    game.put("rePatch/PCSE00001/data/text.pak", "translated");
    game.start();
    ASSERT_NE(game.io.overlay, nullptr);
    io_deinit(game.io);
    EXPECT_EQ(game.io.overlay, nullptr);
}
