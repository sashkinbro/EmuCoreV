// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

#pragma once

#include <cstdint>

// Escaping of addresses, after libhttp.suprx (sceHttpUriEscape, sceHttpUriUnescape). `out` may be null: then only the size is told.
namespace http::uri {

constexpr uint32_t NO_ROOM = 0x80431022;
constexpr uint32_t INVALID_VALUE = 0x804311FE;
constexpr uint32_t NOT_ESCAPED = 0x80433060;
constexpr uint32_t SDK_NEW_CHARACTERS = 0x02500000; // from here on '~' is a plain character and '*' is not

inline bool plain(const unsigned char c, const uint32_t sdk) {
    if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '.' || c == '_')
        return true;
    return c == (sdk >= SDK_NEW_CHARACTERS ? '~' : '*');
}

inline int digit(const char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

// Writes as far as there is room, like the console. `needed` counts the closing zero.
inline uint32_t escape(char *out, uint32_t *needed, const uint32_t room, const char *in, const uint32_t sdk) {
    if (!in || (!out && !needed))
        return INVALID_VALUE;
    uint32_t size = 0;
    const auto put = [&](const char c) { if (out) *out++ = c; };
    for (; *in; ++in) {
        const auto c = static_cast<unsigned char>(*in);
        const bool as_it_is = plain(c, sdk);
        size += as_it_is ? 1 : 3;
        if (out && size > room)
            return NO_ROOM;
        if (as_it_is) {
            put(*in);
        } else {
            put('%');
            put("0123456789ABCDEF"[c >> 4]);
            put("0123456789ABCDEF"[c & 15]);
        }
    }
    ++size;
    if (out && size > room)
        return NO_ROOM;
    put('\0');
    if (needed)
        *needed = size;
    return 0;
}

// '+' stays '+'.
inline uint32_t unescape(char *out, uint32_t *needed, const uint32_t room, const char *in, const uint32_t sdk) {
    if (!in || (!out && !needed))
        return INVALID_VALUE;
    for (const char *c = in; *c; ++c) {
        if (*c == '%') {
            if (digit(c[1]) < 0 || digit(c[2]) < 0)
                return NOT_ESCAPED;
            c += 2;
        } else if (sdk < SDK_NEW_CHARACTERS && *c != '+' && !plain(static_cast<unsigned char>(*c), sdk)) {
            return NOT_ESCAPED;
        }
    }
    uint32_t size = 0;
    const auto put = [&](const char c) { if (out) *out++ = c; };
    for (; *in; ++in) {
        ++size;
        if (out && size > room)
            return NO_ROOM;
        if (*in == '%') {
            put(static_cast<char>(digit(in[1]) << 4 | digit(in[2])));
            in += 2;
        } else {
            put(*in);
        }
    }
    ++size;
    if (out && size > room)
        return NO_ROOM;
    put('\0');
    if (needed)
        *needed = size;
    return 0;
}

} // namespace http::uri
