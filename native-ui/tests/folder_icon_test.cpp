// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
#include <emucorev/paf/folder_icon.h>

#include <array>
#include <cstdio>
#include <cstdlib>

using namespace emucorev::paf;

namespace {
void require(bool ok, const char* what) {
    if (!ok) { std::puts(what); std::exit(1); }
}
std::array<int, 4> pixel(const std::vector<std::uint8_t>& image, float x, float y) {
    // x, y in bubble diameters from the centre
    const int px = static_cast<int>((.5f + x * .94f) * kFolderIconSize), py = static_cast<int>((.5f + y * .94f) * kFolderIconSize);
    const auto* p = image.data() + (static_cast<std::size_t>(py) * kFolderIconSize + static_cast<std::size_t>(px)) * 4;
    return {p[0], p[1], p[2], p[3]};
}
}

int main() {
    const auto empty = compose_folder_icon({});
    require(empty.size() == std::size_t{kFolderIconSize} * kFolderIconSize * 4, "Size of an empty folder's picture");
    for (std::size_t i = 3; i < empty.size(); i += 4) require(empty[i] == 0, "An empty folder is clear glass");

    // Ten 4x4 icons, each of one colour (red = slot * 20).
    std::array<std::vector<std::uint8_t>, 11> data;
    std::array<FolderIconImage, 11> icons;
    for (std::size_t i = 0; i < icons.size(); ++i) {
        for (int p = 0; p < 16; ++p) data[i].insert(data[i].end(), {std::uint8_t(i * 20), 10, 200, 255});
        icons[i] = {4, 4, data[i]};
    }
    icons[7] = {}; // its image has not come yet
    const auto image = compose_folder_icon(icons);
    constexpr std::array<std::array<float, 2>, 10> places{{{-.326f, -.275f}, {0, -.275f}, {.326f, -.275f},
        {-.489f, 0}, {-.163f, 0}, {.163f, 0}, {.489f, 0}, {-.326f, .275f}, {0, .275f}, {.326f, .275f}}};
    for (std::size_t i = 0; i < places.size(); ++i) {
        const auto c = pixel(image, places[i][0], places[i][1]);
        if (i == 7) require(c[3] == 0, "A missing icon leaves its place empty");
        else require(c == std::array<int, 4>{int(i * 20), 10, 200, 255}, "Slot order and places are those of a Home page");
    }
    require(pixel(image, -.163f, -.1375f)[3] == 0 && pixel(image, 0, 0)[3] == 0, "Clear glass between the discs");
    require(pixel(image, 0, -.275f + .115f)[3] == 255 && pixel(image, 0, -.275f + .130f)[3] == 0, "Disc radius");
    std::puts("PASS folder_icon_test");
}
