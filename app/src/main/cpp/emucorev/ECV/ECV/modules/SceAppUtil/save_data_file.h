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

#pragma once

#include <emuenv/state.h>
#include <io/functions.h>
#include <io/io.h>

#include <cstdint>
#include <string>

namespace app_util {

// The host I/O layer as save_data_write (save_data_write.h) needs it: one open, no truncation on open.
struct HostFile {
    EmuEnvState &emuenv;
    const char *export_name;
    const std::string &path;
    SceUID fd = -1;

    bool open() {
        fd = open_file(emuenv.io, path.c_str(), SCE_O_WRONLY | SCE_O_CREAT, emuenv.vita_fs_path, export_name, true);
        return fd >= 0;
    }
    bool seek(std::uint64_t offset) {
        return seek_file(fd, static_cast<SceOff>(offset), SCE_SEEK_SET, emuenv.io, export_name) >= 0;
    }
    bool write(const void *data, std::uint64_t size) {
        return write_file(fd, data, static_cast<SceSize>(size), emuenv.io, export_name) == static_cast<int>(size);
    }
    bool truncate(std::uint64_t length) {
        return truncate_file(fd, length, emuenv.io, export_name) >= 0;
    }
    bool close() {
        return close_file(emuenv.io, fd, export_name) >= 0;
    }
};

} // namespace app_util
