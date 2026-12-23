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

#include <cpu/import_code.h>
#include <gxm/types.h>
#include <renderer/gxm_types.h>

#include <cstddef>

// The imports the JIT writes into the game's code. They are functions of libgxm and SceLibKernel that run in user mode on the console,
// and their effect is that of the exports of the same name. SceGxmContext starts with its GxmContextState.
inline const ImportBody *import_body(uint32_t nid) {
    using Op = ImportStep::Op;
    switch (nid) {
#define IMPORT_BODY(name, nid, ...)                    \
    case nid: {                                        \
        static constexpr ImportBody code{ __VA_ARGS__ }; \
        return &code;                                  \
    }
        IMPORT_BODY(sceGxmPrecomputedFragmentStateGetDefaultUniformBuffer, 0xCECB584A, { { { Op::load32, offsetof(SceGxmPrecomputedFragmentState, uniform_buffers) }, { Op::load32, SCE_GXM_DEFAULT_UNIFORM_BUFFER_CONTAINER_INDEX * 4 } } }, 2)
        IMPORT_BODY(sceGxmPrecomputedVertexStateGetDefaultUniformBuffer, 0xBE5A68EF, { { { Op::load32, offsetof(SceGxmPrecomputedVertexState, uniform_buffers) }, { Op::load32, SCE_GXM_DEFAULT_UNIFORM_BUFFER_CONTAINER_INDEX * 4 } } }, 2)
        IMPORT_BODY(sceGxmProgramGetDefaultUniformBufferSize, 0x8FA3F9C3, { { { Op::load32, offsetof(SceGxmProgram, default_uniform_buffer_count) }, { Op::shift_left, 2 } } }, 2)
        IMPORT_BODY(sceGxmProgramGetParameterCount, 0xD5D5FCCD, { { { Op::load32, offsetof(SceGxmProgram, parameter_count) } } }, 1)
        IMPORT_BODY(sceGxmProgramGetSize, 0xBF5E2090, { { { Op::load32, offsetof(SceGxmProgram, size) } } }, 1)
        IMPORT_BODY(sceGxmProgramGetType, 0x04BB3C59, { { { Op::load32, offsetof(SceGxmProgram, program_flags) }, { Op::bit_and, SCE_GXM_PROGRAM_FLAG_FRAGMENT } } }, 2)
        IMPORT_BODY(sceGxmProgramParameterGetArraySize, 0xDBA8D061, { { { Op::load32, offsetof(SceGxmProgramParameter, array_size) } } }, 1)
        IMPORT_BODY(sceGxmProgramParameterGetCategory, 0x1997DC17, { { { Op::load8, 4 }, { Op::bit_and, 0xF } } }, 2)
        IMPORT_BODY(sceGxmProgramParameterGetComponentCount, 0xBD2998D1, { { { Op::load8, 5 }, { Op::bit_and, 0xF } } }, 2)
        IMPORT_BODY(sceGxmProgramParameterGetContainerIndex, 0xBB58267D, { { { Op::load8, 5 }, { Op::shift_right, 4 } } }, 2)
        IMPORT_BODY(sceGxmProgramParameterGetResourceIndex, 0x5C79D59A, { { { Op::load32, offsetof(SceGxmProgramParameter, resource_index) } } }, 1)
        IMPORT_BODY(sceGxmProgramParameterGetSemanticIndex, 0xB85CC13E, { { { Op::load8, offsetof(SceGxmProgramParameter, semantic_index) }, { Op::bit_and, 0xF } } }, 2)
        IMPORT_BODY(sceGxmProgramParameterGetType, 0x7B9023C3, { { { Op::load8, 4 }, { Op::shift_right, 4 } } }, 2)
        IMPORT_BODY(sceGxmVertexProgramGetProgram, 0xBC52320E, { { { Op::load32, offsetof(SceGxmVertexProgram, program) } } }, 1)
        IMPORT_BODY(sceGxmFragmentProgramGetProgram, 0xE0E3B3F8, { { { Op::load32, offsetof(SceGxmFragmentProgram, program) } } }, 1)
        IMPORT_BODY(sceGxmSetPrecomputedVertexState, 0xB7626A93, { { { Op::store_arg1, offsetof(GxmContextState, precomputed_vertex_state) } } }, 1, false)
        IMPORT_BODY(sceGxmSetPrecomputedFragmentState, 0xF8952750, { { { Op::store_arg1, offsetof(GxmContextState, precomputed_fragment_state) } } }, 1, false)
        IMPORT_BODY(sceKernelGetThreadId, 0x0FB972F9, { { { Op::thread_id } } }, 1)
#undef IMPORT_BODY
    default:
        return nullptr;
    }
}
