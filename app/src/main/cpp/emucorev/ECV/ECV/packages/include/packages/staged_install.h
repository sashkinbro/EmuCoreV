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
 * @file staged_install.h
 * @brief The one way content gets to its place: whole beside it first, then exchanged by a rename
 *
 * Whatever stops an install (a full storage, the end of the process), the folder that was installed before stays
 * complete. What a killed install leaves beside it ("<name>.install-*", ".patch-*", ".backup-*") the app puts right at
 * its next start (InstallLeftovers.kt).
 */

#pragma once

#include <util/fs.h>
#include <util/log.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace staged_install {

// "<name>.<kind>-<random>" beside the place the content goes to
inline fs::path beside(const fs::path &output_path, const char *kind) {
    return output_path.parent_path() / (output_path.filename().string() + "." + kind + "-" + fs::unique_path().string());
}

// Removes a folder at the end of the scope unless it was given away.
struct Cleanup {
    fs::path path;
    bool active = true;

    explicit Cleanup(fs::path path)
        : path(std::move(path)) {}
    Cleanup(const Cleanup &) = delete;
    Cleanup &operator=(const Cleanup &) = delete;
    ~Cleanup() {
        if (active) {
            boost::system::error_code error;
            fs::remove_all(path, error);
        }
    }
    void release() {
        active = false;
    }
};

// The patches of an application whose merge was stopped ("<title>.merge-<random>", see merge_patch).
inline std::vector<fs::path> pending_merges(const fs::path &app_path) {
    std::vector<fs::path> found;
    const std::string prefix = app_path.filename().string() + ".merge-";
    boost::system::error_code error;
    for (fs::directory_iterator it(app_path.parent_path(), error), end; !error && it != end; it.increment(error)) {
        boost::system::error_code type_error;
        if (it->path().filename().string().starts_with(prefix) && fs::is_directory(it->path(), type_error))
            found.push_back(it->path());
    }
    return found;
}

// Puts a complete folder in the place of what is there now.
inline bool commit(const fs::path &staging_path, const fs::path &output_path) {
    const fs::path backup_path = beside(output_path, "backup");
    bool moved_existing = false;

    // what is left of a patch belongs to the folder that goes, not to the new one
    for (const fs::path &merge_path : pending_merges(output_path)) {
        boost::system::error_code error;
        fs::remove_all(merge_path, error);
    }

    try {
        if (fs::exists(output_path)) {
            fs::rename(output_path, backup_path);
            moved_existing = true;
        }
        fs::rename(staging_path, output_path);
    } catch (const fs::filesystem_error &error) {
        LOG_ERROR("Unable to commit staged install at {}: {}", output_path, error.what());
        if (moved_existing && !fs::exists(output_path)) {
            try {
                fs::rename(backup_path, output_path);
            } catch (const fs::filesystem_error &restore_error) {
                LOG_CRITICAL("Unable to restore previous install at {}: {}", output_path, restore_error.what());
            }
        }
        return false;
    }

    if (moved_existing) {
        boost::system::error_code error;
        fs::remove_all(backup_path, error);
        if (error)
            LOG_WARN("Installed content but could not remove backup {}: {}", backup_path, error.message());
    }
    return true;
}

// An incremental update lists every file of the update, but the unchanged ones are left out: an entry with this
// mark and no data (measured on 9 updates of PCSA00107 and 6 of PCSF00570). Such a package is one step of a chain and
// cannot be installed by itself; the content server has the whole update beside it (GuestGamePatches.kt takes that one).
inline bool is_left_out_entry(uint32_t entry_type, uint64_t data_size) {
    return data_size == 0 && (entry_type & 0x7000) == 0x7000;
}

// --- Putting a patch on an application ---
// The core runs a patch from the folder of the application, so its files take the places of those there. They are moved,
// not copied: until 30 Dec 2026 the whole application was copied first, gigabytes for a patch of a few megabytes.
// "<title>.merge-<random>" is a whole patch on its way in. From the moment it has that name the patch will be put on: a
// merge that was stopped (Android ends the process) goes on where it was, at the next start or the next install.

inline std::mutex &merge_mutex() {
    static std::mutex mutex;
    return mutex;
}

// Moves what is still in the folder of a patch into the application. The param.sfo goes last: it carries the version.
inline bool finish_merge(const fs::path &app_path, const fs::path &merge_path) {
    try {
        const fs::path last = "sce_sys/param.sfo";
        std::vector<fs::path> files;
        for (const auto &entry : fs::recursive_directory_iterator(merge_path)) {
            const fs::path name = entry.path().lexically_relative(merge_path);
            if (fs::is_directory(entry.path()))
                fs::create_directories(app_path / name);
            else if (name != last)
                files.push_back(name);
        }
        if (fs::exists(merge_path / last))
            files.push_back(last);
        for (const fs::path &name : files)
            fs::rename(merge_path / name, app_path / name);
        fs::remove_all(merge_path);
        return true;
    } catch (const fs::filesystem_error &error) {
        LOG_ERROR("Unable to put the patch {} on {}: {}", merge_path, app_path, error.what());
        return false;
    }
}

// Goes on with every merge that was stopped; for the start of the core. Returns how many were finished.
inline size_t finish_stopped_merges(const fs::path &apps_path) {
    const std::lock_guard<std::mutex> lock(merge_mutex());
    std::vector<fs::path> stopped;
    boost::system::error_code error;
    for (fs::directory_iterator it(apps_path, error), end; !error && it != end; it.increment(error)) {
        if (it->path().filename().string().find(".merge-") != std::string::npos)
            stopped.push_back(it->path());
    }
    size_t finished = 0;
    for (const fs::path &merge_path : stopped) {
        const std::string name = merge_path.filename().string();
        const fs::path app_path = apps_path / name.substr(0, name.find(".merge-"));
        boost::system::error_code ignored;
        if (!fs::is_directory(app_path, ignored)) {
            fs::remove_all(merge_path, ignored); // the application was deleted since
        } else if (finish_merge(app_path, merge_path)) {
            LOG_INFO("The patch of {} that was stopped is put on now", app_path.filename());
            finished++;
        }
    }
    return finished;
}

inline bool merge_patch(const fs::path &app_path, const fs::path &patch_path) {
    const std::lock_guard<std::mutex> lock(merge_mutex());
    boost::system::error_code error;
    if (!fs::is_directory(app_path, error)) {
        LOG_ERROR("There is no application at {} for the patch", app_path);
        return false;
    }
    for (const fs::path &before : pending_merges(app_path)) {
        if (!finish_merge(app_path, before))
            return false;
    }
    try {
        for (const auto &entry : fs::recursive_directory_iterator(patch_path)) {
            const fs::path there = app_path / entry.path().lexically_relative(patch_path);
            if (fs::exists(there) && fs::is_directory(there) != fs::is_directory(entry.path())) {
                LOG_ERROR("The patch does not fit the application at {}", there);
                return false;
            }
        }
    } catch (const fs::filesystem_error &walk_error) {
        LOG_ERROR("Unable to read the patch {}: {}", patch_path, walk_error.what());
        return false;
    }

    const fs::path merge_path = beside(app_path, "merge");
    fs::rename(patch_path, merge_path, error);
    if (error) { // it lies on another file system
        const fs::path copy_path = beside(app_path, "patch");
        Cleanup cleanup{ copy_path };
        if (!fs_utils::copy_directory_contents(patch_path, copy_path)) {
            LOG_ERROR("Unable to copy the patch {} beside the application", patch_path);
            return false;
        }
        fs::rename(copy_path, merge_path, error);
        if (error) {
            LOG_ERROR("Unable to place the patch {}: {}", merge_path, error.message());
            return false;
        }
        cleanup.release();
    }
    return finish_merge(app_path, merge_path);
}

} // namespace staged_install
