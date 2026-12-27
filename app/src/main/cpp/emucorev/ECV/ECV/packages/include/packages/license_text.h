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

#include <cctype>
#include <string>
#include <string_view>

// A license often comes as a text file with its zRIF key instead of the 512 bytes of a .rif: with a byte order mark, spaces and line ends
// around it, broken into lines, or behind a label such as "zRIF:".
namespace license_text {

constexpr size_t LONGEST_FILE = 4096; // a key has about 90-700 characters

inline bool of_a_key(const char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '/' || c == '=';
}

/// The key in the text of a file, or nothing. Whether the key is a right one is for validate_zrif to say.
inline std::string find_key(std::string_view text) {
    if (text.size() > LONGEST_FILE)
        return {};
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20 && c != '\r' && c != '\n' && c != '\t')
            return {}; // not a text
    }
    std::string longest, word;
    bool line_ended = false;
    const auto end_word = [&] {
        if (word.size() > longest.size())
            longest = word;
        word.clear();
    };
    for (const char c : text) {
        if (of_a_key(c)) {
            // a long key goes on in the next line, a label does not
            if (line_ended && word.size() < 32)
                end_word();
            line_ended = false;
            word += c;
        } else if (c == '\n' || c == '\r') {
            line_ended = true;
        } else {
            end_word();
            line_ended = false;
        }
    }
    end_word();
    return longest.size() >= 32 ? longest : std::string{};
}

} // namespace license_text
