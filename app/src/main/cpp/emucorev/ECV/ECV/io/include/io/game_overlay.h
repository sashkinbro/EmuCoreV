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

/**
 * @file game_overlay.h
 * @brief Files that lie over the files of a game: a translation or another change made by players
 *
 * The console does it with the plugin rePatch: what lies in ux0:rePatch/<title> is taken instead of the file of the same
 * name in ux0:app/<title>, ux0:reAddcont/<title> does the same for the additional content. The game itself is never
 * changed. The folders are read once, at the start of the game, and names are compared without regard to case.
 * A game without such folders has no overlay at all (a null pointer).
 */

#pragma once

#include <util/fs.h>
#include <util/string_utils.h>

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class GameOverlay {
public:
    using Names = std::shared_ptr<const std::vector<std::string>>;

    // null when there is nothing to lay over the game
    static std::shared_ptr<const GameOverlay> find(const fs::path &vita_fs_path, const std::string &app_path, const std::string &addcont) {
        auto overlay = std::make_shared<GameOverlay>();
        const fs::path drive = vita_fs_path / "ux0";
        if (is_title(app_path))
            overlay->add(drive / "app" / app_path, drive / "rePatch" / app_path);
        if (is_title(addcont))
            overlay->add(drive / "addcont" / addcont, drive / "reAddcont" / addcont);
        return overlay->entries.empty() ? nullptr : overlay;
    }

    // What to open instead of a host path of the game, empty when the game's own is right. A folder of the game stays its own:
    // what the overlay adds to it is told by added_to().
    fs::path instead_of(const fs::path &host_path) const {
        const auto entry = entries.find(key(host_path));
        if (entry == entries.end())
            return {};
        if (entry->second.folder) {
            boost::system::error_code error;
            if (fs::is_directory(host_path, error))
                return {};
        }
        return entry->second.path;
    }

    // The names a folder has in the overlay, null when it has none.
    Names added_to(const fs::path &host_path) const {
        const auto entry = folders.find(key(host_path));
        return entry == folders.end() ? nullptr : entry->second;
    }

    size_t file_count() const {
        return files;
    }

private:
    struct Entry {
        fs::path path;
        bool folder;
    };

    // a plain folder name: nothing that leads out of the drive
    static bool is_title(const std::string &name) {
        return !name.empty() && name.front() != '.' && name.find_first_of("/\\:") == std::string::npos;
    }

    static std::string key(const fs::path &path) {
        std::string name = string_utils::tolower(path.generic_path().string());
        while (!name.empty() && name.back() == '/')
            name.pop_back();
        return name;
    }

    // What says which game this is stays the game's own, a patch made for another region would rename it. Names with a dot in
    // front belong to the app.
    static bool stays_the_games(const std::string &relative) {
        return relative.front() == '.' || relative == "sce_sys/param.sfo" || relative == "sce_sys/keystone" || relative == "sce_sys/package";
    }

    void add(const fs::path &game, const fs::path &over) {
        boost::system::error_code error;
        if (!fs::is_directory(over, error))
            return;
        const std::string root = key(game);
        const size_t skipped = over.generic_path().string().size() + 1;
        std::unordered_map<std::string, std::shared_ptr<std::vector<std::string>>> named;
        fs::recursive_directory_iterator entry(over, error), end;
        for (; !error && entry != end; entry.increment(error)) {
            const std::string relative = string_utils::tolower(entry->path().generic_path().string().substr(skipped));
            boost::system::error_code refused; // such an entry is neither a folder nor a file
            const fs::file_status status = entry->symlink_status(refused);
            const bool folder = fs::is_directory(status);
            if (stays_the_games(relative) || (!folder && !fs::is_regular_file(status))) {
                if (folder)
                    entry.disable_recursion_pending();
                continue;
            }
            const std::string place = root + '/' + relative;
            entries.insert_or_assign(place, Entry{ entry->path(), folder });
            files += !folder;
            auto &names = named[place.substr(0, place.find_last_of('/'))];
            if (!names)
                names = std::make_shared<std::vector<std::string>>();
            names->push_back(entry->path().filename().string());
        }
        for (auto &[place, names] : named)
            folders.emplace(place, std::move(names));
    }

    std::unordered_map<std::string, Entry> entries;
    std::unordered_map<std::string, Names> folders;
    size_t files = 0;
};
