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

#undef st_atime
#undef st_ctime
#undef st_mtime

#include <io/VitaIoDevice.h>
#include <io/state.h>
#include <io/types.h>

#include <util/fs.h>

#include <string>
#include <vector>

struct IOState;

inline SceUID invalid_fd = -1;

void init_device_paths(IOState &io);

// savedata1: is the save of another title, which a game mounts to take something over from it. False if that title has no save.
bool mount_savedata(IOState &io, const fs::path &vita_fs_path, const std::string &title_id);
// False if none is mounted.
bool unmount_savedata(IOState &io);
// Looks for the files a player laid over the game (ux0:rePatch, ux0:reAddcont). After the paths of the devices are known.
void init_game_overlay(IOState &io, const fs::path &vita_fs_path);
// A file of the game as the game sees it: from the overlay when that has it.
bool read_game_file(const IOState &io, std::vector<uint8_t> &buf, const fs::path &vita_fs_path, const fs::path &vfs_file_path);
bool init_savedata_app_path(IOState &io, const fs::path &vita_fs_path);
bool init(IOState &io, const fs::path &cache_path, const fs::path &log_path, const fs::path &vita_fs_path, bool redirect_stdio);
void io_deinit(IOState &io);

bool find_case_isens_path(IOState &io, VitaIoDevice &device, const fs::path &translated_path, const fs::path &system_path);
// The drives of the console do not tell upper from lower case, the storage of the phone does: the path as it is written on the disk.
// A name nobody has yet stays as asked for, inside the folder that is there.
fs::path path_on_disk(const IOState &io, const fs::path &path);
fs::path find_in_cache(IOState &io, const std::string &system_path);

fs::path expand_path(IOState &io, const char *path, const fs::path &vita_fs_path);
std::string translate_path(const char *path, VitaIoDevice &device, const IOState::DevicePaths &device_paths);

/**
 * @brief Copy all files from a source path to the corresponding path in the emulated PS Vita filesystem
 * and delete the source path
 *
 * @param src_path Path from the host filesystem
 * @param vita_fs_path Vita emulated filesystem
 * @param app_title_id App title ID (`PCSXXXXXX`)
 * @param app_category Content type ID as specified by `param.sfo` file
 * @return true Success
 * @return false Error
 */

// make_folders: for the emulator's own writers. A game gets "no such file" for a new file in a folder that is not there, as on the console.
SceUID open_file(IOState &io, const char *path, const int flags, const fs::path &vita_fs_path, const char *export_name, bool make_folders = false);
int read_file(void *data, IOState &io, SceUID fd, SceSize size, const char *export_name);
int read_file_at(void *data, IOState &io, SceUID fd, SceSize size, SceOff offset, const char *export_name);
int write_file_at(SceUID fd, const void *data, SceSize size, SceOff offset, IOState &io, const char *export_name);
int write_file(SceUID fd, const void *data, SceSize size, const IOState &io, const char *export_name);
int truncate_file(SceUID fd, unsigned long long length, const IOState &io, const char *export_name);
SceOff seek_file(SceUID fd, SceOff offset, SceIoSeekMode whence, IOState &io, const char *export_name);
SceOff tell_file(IOState &io, const SceUID fd, const char *export_name);
int stat_file(IOState &io, const char *file, SceIoStat *statp, const fs::path &vita_fs_path, const char *export_name, SceUID fd = invalid_fd);
int stat_file_by_fd(IOState &io, const SceUID fd, SceIoStat *statp, const fs::path &vita_fs_path, const char *export_name);
// what: SceIoChangeStat, the parts of `stat` that are written
int change_stat(IOState &io, const char *file, const SceIoStat *stat, uint32_t what, const fs::path &vita_fs_path, const char *export_name, SceUID fd = invalid_fd);
int close_file(IOState &io, SceUID fd, const char *export_name);
// Everything written so far goes to the drive.
int sync_device(IOState &io, const char *device, const char *export_name);
int remove_file(IOState &io, const char *file, const fs::path &vita_fs_path, const char *export_name);
int rename(IOState &io, const char *old_name, const char *new_name, const fs::path &vita_fs_path, const char *export_name);

SceUID open_dir(IOState &io, const char *path, const fs::path &vita_fs_path, const char *export_name);
SceUID read_dir(IOState &io, SceUID fd, SceIoDirent *dent, const fs::path &vita_fs_path, const char *export_name);
int create_dir(IOState &io, const char *dir, int mode, const fs::path &vita_fs_path, const char *export_name, const bool recursive = false);
int close_dir(IOState &io, SceUID fd, const char *export_name);
// sceIoRmdir refuses a directory that is not empty; the save data library removes one with all that is in it.
int remove_dir(IOState &io, const char *dir, const fs::path &vita_fs_path, const char *export_name, bool with_contents = false);

// SceFios functions
SceUID create_overlay(IOState &io, SceFiosProcessOverlay *fios_overlay);
std::string resolve_path(IOState &io, const char *input, const SceUInt32 min_order = 0, const SceUInt32 max_order = 0x7F);
