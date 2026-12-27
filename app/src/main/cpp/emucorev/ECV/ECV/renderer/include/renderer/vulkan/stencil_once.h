// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
#pragma once

// Draws that colour a pixel once at the most, however many of their primitives cover it: the stencil value the first of them leaves behind
// fails the test of the others. Deferred lighting draws every light this way (mark the pixels the light volume reaches, then draw the volume
// where they are marked and take the mark away). A program that reads the colour it overwrites then never meets a colour of its own draw, so
// such a draw needs the draws before it to be finished, but not its own primitives one after another.

#include <gxm/types.h>

#include <array>
#include <cstdint>

namespace renderer::vulkan {

struct StencilFace {
    SceGxmStencilFunc func;
    SceGxmStencilOp stencil_fail, depth_fail, depth_pass;
    uint8_t compare_mask, write_mask, ref;
};

inline bool stencil_passes(const StencilFace &face, const uint8_t stored) {
    const uint8_t ref = face.ref & face.compare_mask, value = stored & face.compare_mask;
    switch (face.func) {
    case SCE_GXM_STENCIL_FUNC_NEVER: return false;
    case SCE_GXM_STENCIL_FUNC_LESS: return ref < value;
    case SCE_GXM_STENCIL_FUNC_EQUAL: return ref == value;
    case SCE_GXM_STENCIL_FUNC_LESS_EQUAL: return ref <= value;
    case SCE_GXM_STENCIL_FUNC_GREATER: return ref > value;
    case SCE_GXM_STENCIL_FUNC_NOT_EQUAL: return ref != value;
    case SCE_GXM_STENCIL_FUNC_GREATER_EQUAL: return ref >= value;
    default: return true;
    }
}

inline uint8_t stencil_after(const StencilFace &face, const SceGxmStencilOp op, const uint8_t stored) {
    uint8_t value = stored;
    switch (op) {
    case SCE_GXM_STENCIL_OP_ZERO: value = 0; break;
    case SCE_GXM_STENCIL_OP_REPLACE: value = face.ref; break;
    case SCE_GXM_STENCIL_OP_INCR: value = stored == 0xFF ? stored : static_cast<uint8_t>(stored + 1); break;
    case SCE_GXM_STENCIL_OP_DECR: value = stored == 0 ? stored : static_cast<uint8_t>(stored - 1); break;
    case SCE_GXM_STENCIL_OP_INVERT: value = static_cast<uint8_t>(~stored); break;
    case SCE_GXM_STENCIL_OP_INCR_WRAP: value = static_cast<uint8_t>(stored + 1); break;
    case SCE_GXM_STENCIL_OP_DECR_WRAP: value = static_cast<uint8_t>(stored - 1); break;
    default: break;
    }
    return static_cast<uint8_t>((stored & ~face.write_mask) | (value & face.write_mask));
}

// faces: the states the primitives of the draw are tested with (one, or the front and the back one)
inline bool stencil_colours_once(const StencilFace *faces, const uint32_t count) {
    // what can be stored in a pixel that has been coloured; every value is followed until nothing new appears
    std::array<bool, 256> seen{};
    std::array<uint8_t, 256> open;
    uint32_t left = 0;
    const auto reach = [&](const uint8_t value) {
        if (!seen[value]) {
            seen[value] = true;
            open[left++] = value;
        }
    };
    for (uint32_t f = 0; f < count; f++) {
        for (uint32_t stored = 0; stored < 256; stored++) {
            if (stencil_passes(faces[f], static_cast<uint8_t>(stored)))
                reach(stencil_after(faces[f], faces[f].depth_pass, static_cast<uint8_t>(stored)));
        }
    }
    while (left != 0) {
        const uint8_t stored = open[--left];
        for (uint32_t f = 0; f < count; f++) {
            if (stencil_passes(faces[f], stored))
                return false;
            reach(stencil_after(faces[f], faces[f].stencil_fail, stored));
        }
    }
    return true;
}

// The same, with the last answer kept: the lights of a scene are drawn with one state
class StencilOnce {
public:
    // record: GxmRecordState
    template <typename Record>
    bool operator()(const Record &record) {
        const auto face_of = [](const auto &op, const auto &values) {
            return StencilFace{ op.func, op.stencil_fail, op.depth_fail, op.depth_pass, values.compare_mask, values.write_mask, values.ref };
        };
        const StencilFace faces[2] = { face_of(record.front_stencil_state_op, record.front_stencil_state_values), face_of(record.back_stencil_state_op, record.back_stencil_state_values) };
        const uint32_t count = record.two_sided == SCE_GXM_TWO_SIDED_ENABLED ? 2 : 1;
        std::array<uint64_t, 5> key{ count };
        for (uint32_t f = 0; f < count; f++) {
            const StencilFace &face = faces[f];
            key[1 + 2 * f] = static_cast<uint64_t>(face.func) << 32 | static_cast<uint32_t>(face.stencil_fail);
            key[2 + 2 * f] = static_cast<uint64_t>(face.depth_pass) << 32 | face.compare_mask << 16 | face.write_mask << 8 | face.ref;
        }
        if (key != last_key) {
            last_key = key;
            last_answer = stencil_colours_once(faces, count);
        }
        return last_answer;
    }

private:
    std::array<uint64_t, 5> last_key{};
    bool last_answer = false;
};

} // namespace renderer::vulkan
