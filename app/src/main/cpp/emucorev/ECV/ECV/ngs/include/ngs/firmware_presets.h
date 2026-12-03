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

#include <ngs/common.h>

#include <cstddef>
#include <cstdint>

namespace ngs {

struct FirmwarePreset {
    const char *name;
    const uint32_t *data; // starts with SceNgsParamsDescriptor {id, size}
    size_t size; // bytes
};

struct FirmwareModulePresets {
    uint32_t module_id;
    const FirmwarePreset *presets;
    uint32_t count;
};

// Every module the firmware NGS registers, with its presets (possibly none); nullptr for an unknown id.
const FirmwareModulePresets *firmware_module_presets(uint32_t module_id);

// The module's firmware preset 0 (its default parameters), or nullptr when it has no presets.
const FirmwarePreset *firmware_default_module_preset(uint32_t module_id);

// The default voice preset of a voice definition: firmware rack init builds the definition's voice
// presets (name + modules to bypass, no parameter data) and VoiceInit without a caller preset applies
// the first one. Only the definitions that play a source have them; nullptr for the others.
struct FirmwareVoicePreset {
    const char *name;
    const uint32_t *bypassed_modules; // module indices within the voice
    uint32_t bypassed_count;
};
const FirmwareVoicePreset *firmware_default_voice_preset(BussType type);

} // namespace ngs
