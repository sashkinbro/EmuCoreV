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

#include <cstdint>
#include <span>
#include <string_view>

// Corrections of mistakes in the code of a game itself. The place for a game that is wrong on its own and only gets away with it
// on the console; a mistake of the emulator is repaired in the emulator, never here.
// A correction is laid over only if every one of its places still holds the bytes it was written for, so another version, a
// translation or a game that is already patched stays as it is.
namespace title_fixes {
struct Place {
    uint32_t offset; // in the first segment of eboot.bin
    std::string_view was; // hex, two digits a byte
    std::string_view now;
};

struct Fix {
    std::string_view title_id;
    std::span<const Place> places;
};

// Silent Hill: Book of Memories. The logos at the start are drawn by a thread of their own under the lock for drawing. When the
// loading is done, the main thread waits for the thread of the loading picture only, and switches the lock off even if the logos
// are still on. The console loads longer than the logos last; a phone does not, two threads drew into one scene and the game
// stopped with "Error with sceGxmDraw". Both places that end the loading now wait for the logos too, and the logos do not start
// the loading picture any more once the loading is over.
// The pictures of that screen are loaded once at the start and marked as loaded; the mark goes away when the screen is shown for
// the first time. Now it may never be shown before they are released, so the release takes the mark away too: without that the
// next loading drew pictures that are gone ("Texture was selected for rendering without being cached").
inline constexpr Place SILENT_HILL_US[] = {
    { 0x19715C, "007849f62851c8f26a1101220a7078b9",
        "0cc849f62851c8f26a111a4309707ab9" },
    { 0x19709C, "4ef21420c8f27810",
        "49f62850c8f26a10" },
    { 0x197516, "80b98df080fb8df03dfb4af27c70c8f2be10a5f041fb4af2c479c8f2be195ff005080ee08df06ffb49f69910c3f6b9705ff020410a1c031c43ec102be1f02dfcdae7",
        "10e08df080fb8df03dfb29734af27c79c8f2be194846a5f03ffb09f148095ff005080ee029790843ebd08df06cfb49f69910c3f6b970002140ec101be1f02dfcdae7" },
};
inline constexpr Place SILENT_HILL_EU[] = {
    { 0x1975D8, "00784af62451c8f26a1101220a7078b9",
        "0cc84af62451c8f26a111a4309707ab9" },
    { 0x197518, "4ff21420c8f27810",
        "4af62450c8f26a10" },
    { 0x197992, "80b98ef02ef98ef0ebf84bf27c70c8f2be10a6f0eff84bf2c479c8f2be195ff005080ee08ef01df949f69910c3f6b9705ff020410a1c031c43ec102be2f07ff9dae7",
        "10e08ef02ef98ef0ebf829734bf27c79c8f2be194846a6f0edf809f148095ff005080ee029790843ebd08ef01af949f69910c3f6b970002140ec101be2f07ff9dae7" },
};

inline constexpr Fix FIXES[] = {
    { "PCSE00011", SILENT_HILL_US },
    { "PCSB00115", SILENT_HILL_EU },
};

constexpr uint8_t hex_byte(std::string_view text, size_t index) {
    const auto digit = [](char c) { return static_cast<uint8_t>(c <= '9' ? c - '0' : c - 'a' + 10); };
    return static_cast<uint8_t>(digit(text[index * 2]) << 4 | digit(text[index * 2 + 1]));
}

constexpr bool holds(std::span<const uint8_t> code, const Place &place) {
    const size_t size = place.was.size() / 2;
    if (place.offset > code.size() || code.size() - place.offset < size)
        return false;
    for (size_t i = 0; i < size; i++) {
        if (code[place.offset + i] != hex_byte(place.was, i))
            return false;
    }
    return true;
}

// All places of the correction or none. Returns how many places were changed.
constexpr size_t apply(std::string_view title_id, std::span<uint8_t> code) {
    for (const Fix &fix : FIXES) {
        if (fix.title_id != title_id)
            continue;
        for (const Place &place : fix.places) {
            if (!holds(code, place))
                return 0;
        }
        for (const Place &place : fix.places) {
            for (size_t i = 0; i < place.now.size() / 2; i++)
                code[place.offset + i] = hex_byte(place.now, i);
        }
        return fix.places.size();
    }
    return 0;
}
} // namespace title_fixes
