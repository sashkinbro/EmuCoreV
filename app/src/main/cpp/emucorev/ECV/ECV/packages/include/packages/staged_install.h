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

#include <string>
#include <utility>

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

// Puts a complete folder in the place of what is there now.
inline bool commit(const fs::path &staging_path, const fs::path &output_path) {
    const fs::path backup_path = beside(output_path, "backup");
    bool moved_existing = false;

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

// The core runs a patch from the folder of the application, so it is merged into a copy of that.
inline bool merge_patch(const fs::path &app_path, const fs::path &patch_path) {
    const fs::path staging_path = beside(app_path, "patch");
    boost::system::error_code error;
    if (!fs::create_directory(staging_path, error)) {
        LOG_ERROR("Unable to create temporary patched app directory {}", staging_path);
        return false;
    }
    Cleanup cleanup{ staging_path };

    if (!fs_utils::copy_directory_contents(app_path, staging_path)) {
        LOG_ERROR("Unable to copy installed app to patch staging directory {}", staging_path);
        return false;
    }
    if (!fs_utils::copy_directory_contents(patch_path, staging_path)) {
        LOG_ERROR("Unable to merge patch contents into staging directory {}", staging_path);
        return false;
    }
    if (!commit(staging_path, app_path))
        return false;
    cleanup.release();
    return true;
}

} // namespace staged_install
