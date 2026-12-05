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

#include <gxm/functions.h>

#include <algorithm>

namespace gxm {
bool is_stream_instancing(SceGxmIndexSource source) {
    return (source == SCE_GXM_INDEX_SOURCE_EACH_INSTANCE_16BIT) || (source == SCE_GXM_INDEX_SOURCE_EACH_INSTANCE_32BIT);
}

template <typename Index>
static Index max_index_value(const Index *indices, size_t count) {
    Index highest = 0;
    // Only the value matters. A value reduction can use a vector maximum without tracking the winning position.
    for (size_t i = 0; i < count; ++i)
        highest = std::max(highest, indices[i]);
    return highest;
}

uint32_t max_draw_index(const void *indices, SceGxmIndexFormat format, size_t count) {
    if (!indices || !count)
        return 0;
    if (format == SCE_GXM_INDEX_FORMAT_U16)
        return max_index_value(static_cast<const uint16_t *>(indices), count);
    return max_index_value(static_cast<const uint32_t *>(indices), count);
}
} // namespace gxm
