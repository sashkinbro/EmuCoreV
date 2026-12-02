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
 * @file pkg_staging.h
 * @brief Disk-space and leftover-staging helpers of the `.pkg` installer (header-only, host-testable)
 */

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace pkg_staging {

// A package install keeps three copies of its data at once: the package itself, the extracted (still PFS
// encrypted) tree and the decrypted tree. The package is already on disk, so the install needs two more.
constexpr uint64_t kSlackBytes = 64ull * 1024 * 1024;

inline uint64_t required_bytes(uint64_t data_size) {
    return 2 * data_size + kSlackBytes;
}

enum class SpaceCheck { Enough, NotEnough, Unknown };

// available == 0 is treated as "the file system did not say" (some Android storage layers report 0), never as a full disk.
inline SpaceCheck check_space(uint64_t available_bytes, uint64_t data_size) {
    if (available_bytes == 0)
        return SpaceCheck::Unknown;
    return available_bytes >= required_bytes(data_size) ? SpaceCheck::Enough : SpaceCheck::NotEnough;
}

// An install killed with the app (Android ends background processes) leaves its "<name>.pkg-<random>" staging
// directory and the "<name>.pkg-<random>_dec" decrypt directory behind: gigabytes each, so the next attempt
// finds even less room. Removes them; ".backup-" and ".patch-" siblings are never touched (a backup can be the
// only copy of the previous install). Returns the number of directories removed.
inline size_t remove_stale_staging(const std::filesystem::path &parent, const std::string &name) {
    namespace stdfs = std::filesystem;
    std::error_code error;
    if (!stdfs::is_directory(parent, error))
        return 0;
    const std::string prefix = name + ".pkg-";
    std::vector<stdfs::path> stale;
    for (stdfs::directory_iterator it(parent, error), end; !error && it != end; it.increment(error)) {
        const std::string entry = it->path().filename().string();
        std::error_code type_error;
        if (entry.size() > prefix.size() && entry.compare(0, prefix.size(), prefix) == 0 && it->is_directory(type_error))
            stale.push_back(it->path());
    }
    size_t removed = 0;
    for (const auto &path : stale) {
        std::error_code remove_error;
        stdfs::remove_all(path, remove_error);
        if (!remove_error)
            removed++;
    }
    return removed;
}

} // namespace pkg_staging
