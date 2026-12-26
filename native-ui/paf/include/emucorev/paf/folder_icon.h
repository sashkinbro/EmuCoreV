// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace emucorev::paf {

// One application icon (straight-alpha RGBA rows); an empty image leaves its place in the folder empty.
struct FolderIconImage {
    std::uint32_t width = 0, height = 0;
    std::span<const std::uint8_t> rgba;
};

constexpr std::uint32_t kFolderIconSize = 512;

// The picture on a folder's glass bubble: its applications as small discs, placed 3-4-3 like the bubbles of a Home page.
// Everything between the discs is transparent. Returns kFolderIconSize squared straight-alpha RGBA.
// Layout measured on two folder bubbles of a real Vita, in bubble diameters: 0.326 between columns, 0.275 between rows,
// discs 0.244 wide; the outer discs of the middle row are cut by the bubble's edge.
std::vector<std::uint8_t> compose_folder_icon(std::span<const FolderIconImage> icons);

} // namespace emucorev::paf
