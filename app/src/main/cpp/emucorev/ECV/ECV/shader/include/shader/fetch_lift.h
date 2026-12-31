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

// Fetch multiply lift (programmable blending turned into fixed-function blending).
//
// A fragment program that reads the colour it is about to overwrite (framebuffer fetch) needs, on a GPU without rasterization order
// attachment access, a self-dependency between every pair of overlapping primitives: the renderer draws such a draw one primitive at a
// time. Many fetching programs only scale the old colour by a value that is the same for every fragment of the draw (a fade: o = dst * k).
// That is exactly the fixed-function blend  o = src * 0 + dst * src  with src = k, which the GPU orders by itself.
//
// FetchLiftModule proves that per draw by interpreting the translated SPIR-V of the program: values that come from the fetched colour are
// tracked symbolically (dst channel c times a known factor), everything uniform for the draw (the renderer's block, the guest uniform
// buffers, constants) is computed exactly, and everything else (varyings, textures, ...) is an unknown. The lift holds when every written
// output channel c ends as  dst_c * F_c  with F_c known; any other use of the fetched colour (a branch on it, a store elsewhere, a product
// with an unknown, ...) refuses it. The dst colour is assumed to lie in [0, 1] (unsigned normalised attachment), which the caller checks.
//
// More programs do an ordinary blend by themselves: o = s + dst * f, with s and f different in every fragment (textures, varyings). Such a
// draw is a blend with two sources (ONE, SRC1), fed by the variant of fetch_blend.h that outputs s and f. This holds when s >= 0 and f lies
// in [0, 1] for every fragment of the draw; the analysis proves it with bounds for the unknown values.
//
// Where the light of a scene comes from the vertices, nothing bounds it, though it never is negative. Such a draw is blended on trust: the
// variant checks every fragment itself and writes a word when the blend unit would have drawn another colour (fetch_blend.h). From then on
// the program reads the colour again.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace shader {

// Where the interpreted program reads draw-uniform data from (what the GPU will read for this draw). A module remembers its answers by the
// exact data read, so the caller should give a buffer the same address in every draw (the program only adds an offset to it and looks at its
// two low bits).
struct FetchLiftIo {
    // a uniform block (descriptor set, binding): size bytes at offset
    std::function<bool(uint32_t set, uint32_t binding, uint32_t offset, uint32_t size, void *out)> read_block;
    // a physical storage buffer address as the shader computes it
    std::function<bool(uint64_t address, uint32_t size, void *out)> read_memory;
    // a specialization constant: false keeps its default value
    std::function<bool(uint32_t spec_id, uint32_t &value)> spec_constant;
    // the texture at (descriptor set, binding) can only be sampled as values in [0, 1]
    std::function<bool(uint32_t set, uint32_t binding)> unit_texture;
    // inputs (bit n: location n) within [0, 1]: the vertex colours
    uint32_t unit_inputs = 0;
    // false: the block holds renderer state that is the same for most draws (a program refused because of a decision on it stays refused,
    // which can only miss a lift); true: it is the draw's own data like the memory (the refusal is for this draw only)
    bool block_decides_per_draw = true;
    // with block_decides_per_draw = false: from this offset on the block is the draw's own data all the same (its constants)
    uint32_t block_draw_data = ~0u;
    // the caller can draw a program that watches its bounds itself: Unproven is an answer and no refusal
    bool can_watch = false;
};

// How a fetching draw is drawn without reading the colour
enum class FetchLift : uint8_t {
    None, // it reads the colour
    Scale, // Hints::fetch_as_one, dst * src
    Blend, // Hints::fetch_as_blend, src0 + dst * src1
    Watched, // Hints::fetch_as_blend with fetch_watched, the same on trust
    Add, // Hints::fetch_as_zero, src + dst on a float attachment (fetch_add.h)
    Mix, // Hints::fetch_as_blend with fetch_slope, src0 + dst * src1 on a float attachment (fetch_blend.h)
};

// What a program that reads the colour does with it, as far as a half float surface is concerned
enum class FloatFetch : uint8_t {
    Unknown, // not looked at yet
    Other,
    Adds, // o = dst + s (fetch_add.h)
    Mixes, // o = dst * f + s (fetch_blend.h, make_fetch_slope)
};

enum class FetchLiftStatus : uint8_t {
    Lift, // factor[] holds F_c of every written channel
    Blend, // every written channel is s + dst * f with s >= 0 and f in [0, 1]
    Unproven, // every written channel is s + dst * f, but nothing is known about s and f (FetchLiftIo::can_watch)
    Refused, // this program never lifts (its fetched colour is used in another way)
    RefusedForDraw, // the program lifts in general but not with the values of this draw
};

struct FetchLiftResult {
    FetchLiftStatus status = FetchLiftStatus::Refused;
    float factor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    // for the log: the channel that refused and its bounds (s from, to, f from, to), where it had some
    uint8_t refused_channel = 0;
    float refused_bounds[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
};

class FetchLiftModule {
public:
    // words: the translated fragment program (with its fetch read from the float subpass input). False: the module cannot be analysed.
    static std::unique_ptr<FetchLiftModule> parse(const uint32_t *words, size_t word_count);
    virtual ~FetchLiftModule() = default;

    // write_mask: bit c = channel c of the colour attachment is written
    virtual FetchLiftResult evaluate(const FetchLiftIo &io, uint32_t write_mask) = 0;

    // For a device that has no use for Blend: how many answers in a row were of that kind. After `idle_limit` the program is not worth asking.
    static constexpr uint32_t idle_limit = 256;
    uint32_t idle_answers = 0;

    // the program can be turned into its two-source variant (make_fetch_blend)
    virtual bool can_blend() = 0;
    // the same for the variant that watches its bounds
    virtual bool can_watch() = 0;
    uint32_t watch_word = 0; // renderer/fetch_watch.h, 0: none yet
};

} // namespace shader
