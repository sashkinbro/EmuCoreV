// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string_view>

namespace emucorev::paf {

// Reconstructed opaque-bubble material for normalized RGBA images at 1x.
// Retains the reviewed half-precision rounding boundaries of the original
// material, without an instruction interpreter or translated register arrays.
std::string_view opaque_bubble_fragment_shader() noexcept;
std::string_view opaque_bubble_vertex_shader() noexcept;
// A clear glass bubble (a Home folder): the icon where its image is opaque, else only the reflections, added to what is
// behind the bubble. Premultiplied output, same inputs as the opaque material.
std::string_view glass_bubble_fragment_shader() noexcept;

} // namespace emucorev::paf
