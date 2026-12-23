// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

#pragma once

#include <gxm/types.h>

#include <algorithm>
#include <cstdint>

namespace shader {

// The formats to assume before the game draws: 8 bits, with as many components as the program declares its samplers with (the compiler
// of the console allocates that many registers for a read, so a game binds textures that have them)
inline void declared_texture_formats(const SceGxmProgram &program, SceGxmTextureFormat *formats) {
    std::fill_n(formats, SCE_GXM_MAX_TEXTURE_UNITS, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);
    const SceGxmProgramParameter *parameters = program.program_parameters();
    for (uint32_t i = 0; parameters && i < program.parameter_count; i++) {
        const SceGxmProgramParameter &parameter = parameters[i];
        if (parameter.category != SCE_GXM_PARAMETER_CATEGORY_SAMPLER || parameter.resource_index < 0)
            continue;
        const SceGxmTextureFormat format = parameter.component_count == 1 ? SCE_GXM_TEXTURE_FORMAT_U8_R
            : parameter.component_count == 2                              ? SCE_GXM_TEXTURE_FORMAT_U8U8_GR
                                                                          : SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR;
        const uint32_t first = static_cast<uint32_t>(parameter.resource_index);
        const uint32_t end = std::min<uint32_t>(SCE_GXM_MAX_TEXTURE_UNITS, first + std::clamp<uint32_t>(parameter.array_size, 1u, SCE_GXM_MAX_TEXTURE_UNITS));
        for (uint32_t unit = first; unit < end; unit++)
            formats[unit] = format;
    }
}

} // namespace shader
