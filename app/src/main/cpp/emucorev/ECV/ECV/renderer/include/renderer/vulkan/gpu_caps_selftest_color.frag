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

// The framebuffer-fetch self-test shader for a surface WITHOUT the raw attachment (R8G8B8A8_UNORM, most guest surfaces): one input
// attachment, one output, the same blend as gpu_caps_selftest.frag. Compiled into gpu_caps_selftest_spv.h (fetch_frag_color).
#version 450
layout(input_attachment_index = 0, set = 0, binding = 0) uniform subpassInput last_frag_data;
layout(location = 0) flat in vec4 v_color;
layout(location = 0) out vec4 out_color;
void main() {
    out_color = subpassLoad(last_frag_data) * 0.75 + v_color * 0.25;
}
