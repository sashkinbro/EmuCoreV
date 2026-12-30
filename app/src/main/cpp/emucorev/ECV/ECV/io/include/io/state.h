// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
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

#pragma once

#include <io/async_io.h>
#include <io/filesystem.h>
#include <io/game_overlay.h>
#include <io/types.h>
#include <io/util.h>

#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>

// An open host file. Its position belongs to it, so whoever moves the position holds `use`. A read of a slow storage must not
// hold up the other files, so nobody holds IOState::file_mutex during one: the stream is taken out of the table under that
// mutex and lives until its last user is done, even when the guest closes the descriptor meanwhile.
class FileStream {
public:
    FileStream(FilePtr file, const bool writable, const bool readable = true, const bool append = false)
        : file(std::move(file))
        , writable(writable)
        , readable(readable)
        , append(append) {}

    FILE *get() const { return file.get(); }
    bool can_write() const { return writable; }
    bool can_read() const { return readable; }

    SceOff read(void *input_data, int element_size, SceSize element_count) const;
    // Reads at a place of its own and leaves the position alone.
    SceOff read_at(void *input_data, SceSize size, SceOff offset) const;
    SceOff write(const void *data, SceSize size, int count) const;
    // At the position the stream has, also when it was opened to append.
    SceOff write_here(const void *data, size_t size) const;
    int truncate(SceSize size) const;
    bool seek(SceOff offset, SceIoSeekMode seek_mode) const;
    SceOff tell() const;
    // Hands what waits in memory to the storage; false when it does not take it.
    bool store() const {
        const std::lock_guard<std::mutex> lock(use);
        return !file || fflush(file.get()) == 0;
    }

    mutable std::mutex use;

private:
    FilePtr file;
    bool writable;
    bool readable;
    // What is written goes to the end and the position stays where it was, as on the console (measured, program twin2).
    bool append;
};

// Class for all needed information to access files on Vita3K.
class FileStats : public VitaStats {
    std::shared_ptr<FileStream> stream;

public:
    // Constructor used for files
    // Based on https://codereview.stackexchange.com/questions/4679/
    explicit FileStats(const char *vita, const std::string &t, const fs::path &file, const int open) {
        file_info.vita_loc = vita;
        file_info.translated = t;
        file_info.sys_loc = file;
        file_info.open_mode = open;
        file_info.file_mode = SCE_SO_IFREG | SCE_SO_IROTH;
        file_info.access_mode = SCE_S_IFREG;
        stream = std::make_shared<FileStream>(create_shared_file(file, open), can_write_file(), can_read(open), (open & SCE_O_WRONLY) && (open & SCE_O_APPEND));
    }

    const std::shared_ptr<FileStream> &get_stream() const {
        return stream;
    }

    bool is_regular_file() const {
        return file_info.file_mode & SCE_SO_IFREG;
    }

    // Check if the file is writable
    bool can_write_file() const {
        if (!is_regular_file())
            return false;

        return can_write(file_info.open_mode);
    }

    // File operations
    FILE *get_file_pointer() const {
        return stream->get();
    }

    // File functions
    SceOff read(void *input_data, const int element_size, const SceSize element_count) const {
        return stream->read(input_data, element_size, element_count);
    }
    SceOff write(const void *data, const SceSize size, const int count) const {
        return stream->write(data, size, count);
    }
    int truncate(const SceSize size) const {
        return stream->truncate(size);
    }
    bool seek(const SceOff offset, const SceIoSeekMode seek_mode) const {
        return stream->seek(offset, seek_mode);
    }
    SceOff tell() const {
        return stream->tell();
    }
};

// Class for implementing Directory structure; path names are wide for Windows, normal for else
class DirStats : public VitaStats {
    // Shared directory pointer
    DirPtr dir_ptr;
    std::shared_ptr<std::atomic<uint32_t>> read = std::make_shared<std::atomic<uint32_t>>(0); // entries so far
    // names an overlay adds to the folder, told after its own
    GameOverlay::Names added;
    std::shared_ptr<std::atomic<size_t>> added_read = std::make_shared<std::atomic<size_t>>(0);

public:
    DirStats(const char *vita, const std::string &t, const fs::path &file, DirPtr ptr, GameOverlay::Names added = nullptr)
        : added(std::move(added)) {
        dir_ptr = std::move(ptr);

        file_info.vita_loc = vita;
        file_info.translated = t;
        file_info.sys_loc = file;
        file_info.open_mode = SCE_O_RDONLY;
        file_info.file_mode = SCE_SO_IFDIR | SCE_SO_IROTH;
        file_info.access_mode = SCE_S_IFDIR | SCE_S_IRUSR;
    }

    // The next name in the folder, none at its end
    std::optional<std::string> next_name() const {
        if (const auto entry = get_system_dir_ptr(dir_ptr)) {
            read->fetch_add(1);
            return get_file_in_dir(entry);
        }
        if (!added)
            return std::nullopt;
        const size_t place = added_read->fetch_add(1);
        if (place >= added->size())
            return std::nullopt;
        read->fetch_add(1);
        return (*added)[place];
    }

    uint32_t entries_read() const {
        return read->load();
    }

    bool is_directory() const {
        return file_info.file_mode & SCE_SO_IFDIR;
    }
};

typedef std::map<SceUID, TtyType> TtyFiles;
typedef std::map<SceUID, FileStats> StdFiles;
typedef std::map<SceUID, DirStats> DirEntries;

struct IOState {
    struct DevicePaths {
        std::string app0;
        std::string savedata0;
        std::string savedata1; // the save of another title while the game has it mounted, else empty
        std::string addcont0;
    } device_paths;

    std::string addcont;
    std::string content_id;
    std::string savedata;
    std::string title_id;
    std::string app_path;

    // what lies over the files of the game, null for most games; it does not change while the game runs
    std::shared_ptr<const GameOverlay> overlay;

    std::string user_id;
    std::string user_name;

    bool redirect_stdio;

    SceUID next_fd = 0;
    TtyFiles tty_files;
    StdFiles std_files;
    DirEntries dir_entries;

    // HLE async I/O: results of operations executed at submit time, and stored I/O priorities
    async_io::AsyncOpTable async_ops;
    async_io::PriorityTable priorities;

    // the files of the game by their names in lower case, filled at the first name that is not found as it is written
    std::mutex cache_mutex;
    std::unordered_map<std::string, std::string> cachemap;
    std::unordered_set<std::string> indexed_roots;
    bool case_isens_find_enabled = false;

    std::mutex overlay_mutex;
    // guards the three tables of descriptors and next_fd, never held during an access to the storage
    mutable std::mutex file_mutex;
    SceUID next_overlay_id = 1;
    // overlay in the order they should be applied
    std::vector<FiosOverlay> overlays;
};
