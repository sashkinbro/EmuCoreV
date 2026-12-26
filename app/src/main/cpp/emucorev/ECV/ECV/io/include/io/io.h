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

constexpr int SCE_ERROR_ERRNO_ENOENT = 0x80010002; // Associated file or directory does not exist
constexpr int SCE_ERROR_ERRNO_EACCES = 0x8001000D; // Permission denied
constexpr int SCE_ERROR_ERRNO_EEXIST = 0x80010011; // File exists
constexpr int SCE_ERROR_ERRNO_ENODEV = 0x80010013; // There is no such device
constexpr int SCE_ERROR_ERRNO_ENOTDIR = 0x80010014; // Not a directory
constexpr int SCE_ERROR_ERRNO_EISDIR = 0x80010015; // Is a directory
constexpr int SCE_ERROR_ERRNO_ENOTEMPTY = 0x8001005A; // Directory not empty
constexpr int SCE_ERROR_ERRNO_ENOSPC = 0x8001001C; // No space left on the storage
constexpr int SCE_ERROR_ERRNO_EROFS = 0x8001001E; // Read-only file system
constexpr int SCE_ERROR_ERRNO_EMFILE = 0x80010018; // Too many files are open
constexpr int SCE_ERROR_ERRNO_EBADF = 0x80010009; // No such file descriptor
constexpr int SCE_ERROR_ERRNO_ENOTSUP = 0x80010030; // The file does not know this command
constexpr int SCE_ERROR_ERRNO_EOPNOTSUPP = 0x8001005F; // Operation not supported
#ifndef SCE_ERROR_ERRNO_EINVAL // also defined by kernel/types.h
#define SCE_ERROR_ERRNO_EINVAL 0x80010016 // Invalid argument
#endif
