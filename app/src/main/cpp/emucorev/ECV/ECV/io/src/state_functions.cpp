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
#include <util/host_pieces.h>

#include <cerrno>

SceOff FileStream::read(void *input_data, const int element_size, const SceSize element_count) const {
    if (!file)
        return -1;

    if (element_size == 0 || element_count == 0)
        return 0;

    // a guest may pass a null or a tiny buffer
    if (!input_data || reinterpret_cast<uintptr_t>(input_data) < 0x1000) {
        LOG_ERROR("FileStream::read called with an unusable buffer {} (element_size {}, count {}) - failing the read instead of faulting",
            input_data, element_size, element_count);
        return -1;
    }

    // 64-bit: a guest size near 4 GiB overflowed the int product (B046)
    const uint64_t total = static_cast<uint64_t>(element_size) * element_count;
    const size_t done = host_pieces::read(input_data, total, [this](uint8_t *to, const size_t size) { return fread(to, 1, size, file.get()); });
    return static_cast<SceOff>(done / element_size);
}

SceOff FileStream::read_at(void *input_data, const SceSize size, const SceOff offset) const {
    if (!file || offset < 0)
        return -1;
#ifdef _WIN32
    const SceOff previous = tell();
    if (previous < 0 || !seek(offset, SCE_SEEK_SET))
        return -1;
    const SceOff done = read(input_data, 1, size);
    seek(previous, SCE_SEEK_SET);
    return done;
#else
    if (size == 0)
        return 0;
    if (!input_data || reinterpret_cast<uintptr_t>(input_data) < 0x1000) {
        LOG_ERROR("FileStream::read_at called with an unusable buffer {} (size {}) - failing the read instead of faulting", input_data, size);
        return -1;
    }
    // what the guest wrote through the stream may still wait in it
    if (writable)
        fflush(file.get());
    const int descriptor = fileno(file.get());
    off64_t place = offset;
    bool failed = false;
    const size_t done = host_pieces::read(input_data, size, [&](uint8_t *to, const size_t wanted) {
        size_t got = 0;
        while (got < wanted) {
            const ssize_t part = pread64(descriptor, to + got, wanted - got, place);
            if (part < 0 && errno == EINTR)
                continue;
            if (part <= 0) {
                failed = part < 0;
                break;
            }
            got += static_cast<size_t>(part);
            place += part;
        }
        return got;
    });
    return failed && done == 0 ? -1 : static_cast<SceOff>(done);
#endif
}

SceOff FileStream::write(const void *data, const SceSize size, const int count) const {
    if (!file || !writable)
        return SCE_ERROR_ERRNO_EBADF;

    if (!data || size == 0 || count <= 0)
        return 0;
    if (!append)
        return write_here(data, static_cast<size_t>(size) * count) / size;
    const SceOff position = tell();
    if (position < 0 || !seek(0, SCE_SEEK_END))
        return -1;
    const SceOff done = write_here(data, static_cast<size_t>(size) * count);
    seek(position, SCE_SEEK_SET);
    return done / size;
}

SceOff FileStream::write_here(const void *data, const size_t size) const {
    if (!file || !writable)
        return SCE_ERROR_ERRNO_EBADF;
    if (!data || size == 0)
        return 0;
    return static_cast<SceOff>(host_pieces::write(data, size, [this](const uint8_t *from, const size_t bytes) { return fwrite(from, 1, bytes, file.get()); }));
}

int FileStream::truncate(const SceSize size) const {
    if (!file || !writable)
        return SCE_ERROR_ERRNO_EBADF;
#ifdef _WIN32
    return _chsize_s(_fileno(file.get()), size);
#else
    return ftruncate(fileno(file.get()), size);
#endif
}

bool FileStream::seek(const SceOff offset, const SceIoSeekMode seek_mode) const {
    if (!file)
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
    return _fseeki64(file.get(), offset, base) == 0;
#else
    return fseeko(file.get(), offset, base) == 0;
#endif
}

SceOff FileStream::tell() const {
    if (!file)
        return -1;

#ifdef _WIN32
    return _ftelli64(file.get());
#else
    return ftello(file.get());
#endif
}
