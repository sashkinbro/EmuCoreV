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

// printf of the guest. Its types are those of a 32-bit machine (long, size_t and pointers have four bytes), so the host's own
// printf only gets one finished conversion at a time. Where the values come from is the caller's business:
//   uint32_t Args::word(); uint64_t Args::dword(); double Args::real(); const char *Args::text(uint32_t address);

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace guest_format {

enum class End {
    Always, // as in C: the last place is for the zero
    IfRoom, // sceClib: a text that fills the buffer has no zero at its end (measured, program twin2)
};

namespace detail {
struct Out {
    char *to;
    size_t room;
    size_t length = 0;
    size_t uncounted = 0; // written, and missing in the length the console returns
    void put(const char *from, const size_t size) {
        if (to && length < room)
            std::memcpy(to + length, from, std::min(size, room - length));
        length += size;
    }
    void fill(const char c, size_t count) {
        if (to && length < room)
            std::memset(to + length, c, std::min(count, room - length));
        length += count;
    }
};

struct Spec {
    bool left = false, zero = false, plus = false, space = false, hash = false;
    size_t width = 0;
    int precision = -1;
};

inline void padded(Out &out, const Spec &spec, const char *text, const size_t size) {
    const size_t pad = spec.width > size ? spec.width - size : 0;
    if (!spec.left)
        out.fill(spec.zero ? '0' : ' ', pad);
    out.put(text, size);
    if (spec.left)
        out.fill(' ', pad);
}

inline void number(Out &out, const Spec &spec, uint64_t value, const unsigned base, const bool upper, const char *sign, const bool pointer = false) {
    char digits[24];
    size_t count = 0;
    const char *const set = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    const bool nothing = value == 0;
    for (; value; value /= base)
        digits[sizeof(digits) - ++count] = set[value % base];
    size_t least = spec.precision < 0 ? 1 : static_cast<size_t>(spec.precision);
    if (spec.hash && base == 8)
        least = std::max(least, count + 1);
    const char *const lead = pointer || (spec.hash && base == 16 && !nothing) ? (upper ? "0X" : "0x") : sign;
    const size_t lead_size = std::strlen(lead);
    size_t zeros = least > count ? least - count : 0;
    if (spec.zero && !spec.left && spec.precision < 0 && spec.width > lead_size + count + zeros)
        zeros = spec.width - lead_size - count;
    const size_t size = lead_size + zeros + count;
    const size_t pad = spec.width > size ? spec.width - size : 0;
    if (!spec.left)
        out.fill(' ', pad);
    out.put(lead, lead_size);
    out.fill('0', zeros);
    out.put(digits + sizeof(digits) - count, count);
    if (spec.left)
        out.fill(' ', pad);
}

// The console rounds the exact middle away from zero ("%.0f" of 2.5 is 3), the host to the even neighbour.
inline double past_the_middle(const double value, const int precision) {
    constexpr int more = 25; // digits: what is left of a double shows in the first 17
    if (!std::isfinite(value) || std::abs(value) > 1e15 || precision > 60)
        return value;
    char text[128];
    const int size = std::snprintf(text, sizeof(text), "%.*f", precision + more, value);
    const char *const rest = text + size - more;
    return *rest == '5' && std::strspn(rest + 1, "0") == more - 1 ? std::nextafter(value, value < 0 ? -HUGE_VAL : HUGE_VAL) : value;
}

inline void real(Out &out, const Spec &spec, const char conversion, double value) {
    if (conversion == 'f' || conversion == 'F')
        value = past_the_middle(value, spec.precision < 0 ? 6 : spec.precision);
    char format[16];
    char *f = format;
    *f++ = '%';
    if (spec.left)
        *f++ = '-';
    if (spec.zero)
        *f++ = '0';
    if (spec.plus)
        *f++ = '+';
    if (spec.space)
        *f++ = ' ';
    if (spec.hash)
        *f++ = '#';
    *f++ = '*';
    *f++ = '.';
    *f++ = '*';
    *f++ = conversion;
    *f = 0;
    // 309 digits before the point at most, and room for a width and a precision nobody asks for
    char text[1024];
    const int width = static_cast<int>(std::min<size_t>(spec.width, 500));
    int size = std::snprintf(text, sizeof(text), format, width, std::min(spec.precision < 0 ? -1 : spec.precision, 500), value);
    if (conversion == 'a' && spec.precision < 0 && size > 0) {
        // the shortest form ("0x1p+0"); some hosts write all the digits of the fraction
        const std::string_view all(text, static_cast<size_t>(size));
        const size_t point = all.find('.'), power = all.find('p');
        if (point != all.npos && power != all.npos) {
            const size_t last = all.find_last_not_of('0', power - 1);
            const int digits = last <= point ? 0 : static_cast<int>(last - point);
            size = std::snprintf(text, sizeof(text), format, width, digits, value);
        }
    }
    if (size > 0)
        out.put(text, std::min(static_cast<size_t>(size), sizeof(text) - 1));
}
} // namespace detail

// Returns the length of the whole text, whether it had room or not. Every rule here was measured on the console (programs
// twin2 and twin18), but for its "%e" of 12345.678, which is 2.345678e+03 there.
template <typename Args>
int format(char *to, const size_t room, const char *from, Args &&args, const End end = End::Always) {
    detail::Out out{ to, end == End::Always && room ? room - 1 : room };
    const auto count_of = [&](bool &negative) {
        negative = false;
        if (*from == '*') {
            from++;
            const auto value = static_cast<int32_t>(args.word());
            negative = value < 0;
            return negative ? 0u - static_cast<uint32_t>(value) : static_cast<uint32_t>(value);
        }
        uint32_t value = 0;
        for (; *from >= '0' && *from <= '9'; from++)
            value = value * 10 + static_cast<uint32_t>(*from - '0');
        return value;
    };

    while (*from) {
        if (*from != '%') {
            const char *const start = from;
            while (*from && *from != '%')
                from++;
            out.put(start, static_cast<size_t>(from - start));
            continue;
        }
        from++;
        detail::Spec spec;
        enum { Int,
            Char,
            Short,
            Long64 } size = Int;
        constexpr uint32_t most = 1 << 20; // a width that is not one: no game waits for a megabyte of blanks
        // flags, sizes and lengths are taken in any order ("%z %q" is "%q")
        for (bool more = true; more;) {
            bool negative = false;
            switch (*from) {
            case '-': spec.left = true; from++; break;
            case '0': spec.zero = true; from++; break;
            case '+': spec.plus = true; from++; break;
            case ' ': spec.space = true; from++; break;
            case '#': spec.hash = true; from++; break;
            case 'h': size = size == Short ? Char : Short; from++; break;
            case 'l':
                size = from[1] == 'l' ? Long64 : size;
                from += from[1] == 'l' ? 2 : 1;
                break;
            case 'j': size = Long64; from++; break;
            case 'z':
            case 't':
            case 'L': from++; break;
            case '.': {
                from++;
                const uint32_t precision = std::min(count_of(negative), most);
                spec.precision = negative ? -1 : static_cast<int>(precision);
                break;
            }
            case '*':
            case '1':
            case '2':
            case '3':
            case '4':
            case '5':
            case '6':
            case '7':
            case '8':
            case '9':
                spec.width = std::min(count_of(negative), most);
                spec.left |= negative;
                break;
            default: more = false; break;
            }
        }

        switch (*from) {
        case 0: // the format ends within a conversion: nothing comes of it
            continue;
        case 'd':
        case 'i': {
            int64_t value = size == Long64 ? static_cast<int64_t>(args.dword()) : static_cast<int32_t>(args.word());
            if (size == Short)
                value = static_cast<int16_t>(value);
            else if (size == Char)
                value = static_cast<int8_t>(value);
            detail::Spec plain = spec;
            plain.hash = false;
            detail::number(out, plain, value < 0 ? 0 - static_cast<uint64_t>(value) : static_cast<uint64_t>(value), 10, false, value < 0 ? "-" : spec.plus ? "+" : spec.space ? " " : "");
            break;
        }
        case 'u':
        case 'x':
        case 'X':
        case 'o': {
            uint64_t value = size == Long64 ? args.dword() : args.word();
            if (size == Short)
                value = static_cast<uint16_t>(value);
            else if (size == Char)
                value = static_cast<uint8_t>(value);
            detail::number(out, spec, value, *from == 'u' ? 10 : *from == 'o' ? 8 : 16, *from == 'X', "");
            break;
        }
        case 'e':
        case 'E':
        case 'f':
        case 'F':
        case 'g':
        case 'a':
            detail::real(out, spec, *from, args.real());
            break;
        case 'c': {
            const char c = static_cast<char>(args.word());
            detail::padded(out, spec, &c, 1);
            break;
        }
        case 's': {
            const char *const text = args.text(args.word());
            if (!text) {
                const size_t before = out.length;
                detail::padded(out, spec, "(null)", 6);
                out.uncounted += out.length - before;
                break;
            }
            detail::padded(out, spec, text, spec.precision < 0 ? std::strlen(text) : strnlen(text, static_cast<size_t>(spec.precision)));
            break;
        }
        case 'p': // measured: 0x1234, 0x0
            detail::number(out, spec, args.word(), 16, false, "", true);
            break;
        case 'n': // the place is taken, nothing is written there
            args.word();
            break;
        case '%':
            out.put("%", 1);
            break;
        default: // no conversion: the letter itself ("%C" is "C", also "%G")
            out.put(from, 1);
            break;
        }
        from++;
    }
    if (to && room && (out.length < room || end == End::Always))
        to[std::min(out.length, room - 1)] = 0;
    return static_cast<int>(out.length - out.uncounted);
}

} // namespace guest_format
