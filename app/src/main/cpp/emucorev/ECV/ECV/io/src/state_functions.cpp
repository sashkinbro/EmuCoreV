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

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <io.h>
#else
#define _FILE_OFFSET_BITS 64
#include <cstdio>
#include <sys/types.h>
#include <unistd.h>
#endif

#include <io/state.h>
#include <io/io.h>
#include <util/log.h>
#include <util/touch_pages.h>

static const uint32_t page_size = []() -> uint32_t {
#ifdef _WIN32
    SYSTEM_INFO system_info = {};
    GetSystemInfo(&system_info);
    return system_info.dwPageSize;
#else
    return static_cast<uint32_t>(sysconf(_SC_PAGESIZE));
#endif
}();

SceOff FileStats::read(void *input_data, const int element_size, const SceSize element_count) const {
    if (!wrapped_file)
        return -1;

    if (element_size == 0 || element_count == 0)
        return 0;

    // we are filling this buffer this data, why would we have to touch some parts before ?
    // that's because host io does not work well with memory trapping and read-only buffer
    // so rewrite 1 byte of every page with its own value to trigger all possible pagefaults in this range
    // todo: call a mem function to check this instead
    // a guest may pass a null or a tiny buffer which the pre-touch loop below would write to and then die on
    if (!input_data || reinterpret_cast<uintptr_t>(input_data) < 0x1000) {
        LOG_ERROR("FileStats::read called with an unusable buffer {} (element_size {}, count {}) - failing the read instead of faulting",
            input_data, element_size, element_count);
        return -1;
    }

    // 64-bit: a guest size near 4 GiB overflowed the int product (B046)
    const uint64_t total = static_cast<uint64_t>(element_size) * element_count;
    volatile uint8_t *input_addr = reinterpret_cast<volatile uint8_t *>(input_data);
    for (uint64_t i = 0; i < total; i += page_size)
        input_addr[i] = input_addr[i];
    input_addr[total - 1] = input_addr[total - 1];

    return fread(input_data, element_size, element_count, wrapped_file.get());
}

SceOff FileStats::write(const void *data, const SceSize size, const int count) const {
    if (!wrapped_file || !can_write_file())
        return SCE_ERROR_ERRNO_EBADFD;

    touch_pages_for_reading(data, static_cast<size_t>(size) * count);
    return fwrite(data, size, count, get_file_pointer());
}

int FileStats::truncate(const SceSize size) const {
    if (!wrapped_file || !can_write_file())
        return SCE_ERROR_ERRNO_EBADFD;
#ifdef _WIN32
    return _chsize_s(_fileno(get_file_pointer()), size);
#else
    return ftruncate(fileno(get_file_pointer()), size);
#endif
}

bool FileStats::seek(const SceOff offset, const SceIoSeekMode seek_mode) const {
    if (!wrapped_file)
        return false;

    auto base = SEEK_SET;
    switch (seek_mode) {
    case SCE_SEEK_SET:
        base = SEEK_SET;
        break;
    case SCE_SEEK_CUR:
        base = SEEK_CUR;
        break;
    case SCE_SEEK_END:
        base = SEEK_END;
        break;
    default:
        return false;
    }

#ifdef _WIN32
    return _fseeki64(wrapped_file.get(), offset, base) == 0;
#else
    return fseeko(wrapped_file.get(), offset, base) == 0;
#endif
}

SceOff FileStats::tell() const {
    if (!wrapped_file)
        return -1;

#ifdef _WIN32
    return _ftelli64(wrapped_file.get());
#else
    return ftello(wrapped_file.get());
#endif
}
