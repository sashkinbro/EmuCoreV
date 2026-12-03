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

#include <ngs/firmware_presets.h>

namespace ngs {

namespace {

// The module presets exactly as the firmware NGS module registers them (os0:kd/ngs.skprx, embedded in
// bootimage.skprx; recovered by running its module registration code), in firmware order. Preset 0 is
// the module default: firmware VoiceInit with SCE_NGS_VOICE_INIT_PRESET copies it into the voice's module
// parameters before it applies the caller's preset, and the rack init runs that VoiceInit (flags 7, no
// preset) for every voice. Each block starts with its SceNgsParamsDescriptor {struct id, size}.


// compressor (0x5CE1) preset 0 "-6dB 5:1 peak compression"
constexpr uint32_t compressor_preset0[] = {
    0x01015CE1, 0x00000028, 0x3E4CCCCD, 0xC0C00000, 0x3D4CCCCD, 0x3E4CCCCD,
    0x00000000, 0x00000001, 0x00000001, 0x40400000,
};
constexpr FirmwarePreset compressor_presets[] = {
    { "-6dB 5:1 peak compression", compressor_preset0, sizeof(compressor_preset0) },
};

// distortion (0x5CE2) preset 0 "Overdrive"
constexpr uint32_t distortion_preset0[] = {
    0x01015CE2, 0x00000020, 0x40000000, 0x3F800000, 0x3F800000, 0x00000000,
    0x00000000, 0x3F800000,
};
constexpr FirmwarePreset distortion_presets[] = {
    { "Overdrive", distortion_preset0, sizeof(distortion_preset0) },
};

// envelope (0x5CE3) preset 0 "Basic Envelope"
constexpr uint32_t envelope_preset0[] = {
    0x01015CE3, 0x00000048, 0x00000100, 0x3F800000, 0x00000001, 0x00000100,
    0x3F800000, 0x00000001, 0x00000100, 0x3F800000, 0x00000001, 0x00000100,
    0x3F800000, 0x00000001, 0x00000040, 0x00000001, 0x00000000, 0xFFFFFFFF,
};
constexpr FirmwarePreset envelope_presets[] = {
    { "Basic Envelope", envelope_preset0, sizeof(envelope_preset0) },
};

// filter (0x5CE4) preset 0 "Low pass 1 pole"
constexpr uint32_t filter_preset0[] = {
    0x01015CE4, 0x00000018, 0x00000009, 0x43C80000, 0x3F800000, 0x00000000,
};
// filter (0x5CE4) preset 1 "Low pass 2 pole"
constexpr uint32_t filter_preset1[] = {
    0x01015CE4, 0x00000018, 0x00000001, 0x459C4000, 0x402D3F7D, 0x00000000,
};
constexpr FirmwarePreset filter_presets[] = {
    { "Low pass 1 pole", filter_preset0, sizeof(filter_preset0) },
    { "Low pass 2 pole", filter_preset1, sizeof(filter_preset1) },
};

// pauser (0x5CE5) preset 0 "32 sample lead in/out"
constexpr uint32_t pauser_preset0[] = {
    0x01015CE5, 0x00000010, 0x00000020, 0x00000020,
};
constexpr FirmwarePreset pauser_presets[] = {
    { "32 sample lead in/out", pauser_preset0, sizeof(pauser_preset0) },
};

// player (0x5CE6) preset 0 "None initialized state."
constexpr uint32_t player_preset0[] = {
    0x01015CE6, 0x00000054, 0x00000000, 0x00000000, 0xFFFFFFFF, 0x00000000,
    0x00000000, 0xFFFFFFFF, 0x00000000, 0x00000000, 0xFFFFFFFF, 0x00000000,
    0x00000000, 0xFFFFFFFF, 0xBF800000, 0xBF800000, 0x00000000, 0x00000000,
    0x00000000, 0xFFFFFFFF, 0x00000000,
};
constexpr FirmwarePreset player_presets[] = {
    { "None initialized state.", player_preset0, sizeof(player_preset0) },
};

// reverb (0x5CE7) preset 0 "default"
constexpr uint32_t reverb_preset0[] = {
    0x01015CE7, 0x0000004C, 0x00000000, 0x00000000, 0x3F800000, 0x3F000000,
    0xC3FA0000, 0x3CA3D70A, 0x00000000, 0x3D23D70A, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 1 "generic"
constexpr uint32_t reverb_preset1[] = {
    0x01015CE7, 0x0000004C, 0x00000000, 0xC2C80000, 0x3FBEB852, 0x3F547AE1,
    0xC522A000, 0x3BE56042, 0x43480000, 0x3C343958, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 2 "padded cell"
constexpr uint32_t reverb_preset2[] = {
    0x01015CE7, 0x0000004C, 0x00000000, 0xC5BB8000, 0x3E2E147B, 0x3DCCCCCD,
    0xC4968000, 0x3A83126F, 0x434F0000, 0x3B03126F, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 3 "preset room"
constexpr uint32_t reverb_preset3[] = {
    0x01015CE7, 0x0000004C, 0x00000000, 0xC3E30000, 0x3ECCCCCD, 0x3F547AE1,
    0xC4CDC000, 0x3B03126F, 0x42540000, 0x3B449BA6, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 4 "bathroom"
constexpr uint32_t reverb_preset4[] = {
    0x01015CE7, 0x0000004C, 0x00000000, 0xC4960000, 0x3FBEB852, 0x3F0A3D71,
    0xC3B90000, 0x3BE56042, 0x4480C000, 0x3C343958, 0x42C80000, 0x42700000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 5 "living room"
constexpr uint32_t reverb_preset5[] = {
    0x01015CE7, 0x0000004C, 0x00000000, 0xC5BB8000, 0x3F000000, 0x3DCCCCCD,
    0xC4AC0000, 0x3B449BA6, 0xC48A0000, 0x3B83126F, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 6 "stone room"
constexpr uint32_t reverb_preset6[] = {
    0x01015CE7, 0x0000004C, 0x00000000, 0xC3960000, 0x4013D70A, 0x3F23D70A,
    0xC431C000, 0x3C449BA6, 0x42A60000, 0x3C8B4396, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 7 "auditorium"
constexpr uint32_t reverb_preset7[] = {
    0x01015CE7, 0x0000004C, 0x00000000, 0xC3EE0000, 0x408A3D71, 0x3F170A3D,
    0xC4454000, 0x3CA3D70A, 0xC3908000, 0x3CF5C28F, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 8 "concert hall"
constexpr uint32_t reverb_preset8[] = {
    0x01015CE7, 0x0000004C, 0x00000000, 0xC3FA0000, 0x407AE148, 0x3F333333,
    0xC499C000, 0x3CA3D70A, 0xC0000000, 0x3CED9168, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 9 "cave"
constexpr uint32_t reverb_preset9[] = {
    0x01015CE7, 0x0000004C, 0x00000000, 0x00000000, 0x403A3D71, 0x3FA66666,
    0xC4168000, 0x3C75C28F, 0xC3970000, 0x3CB43958, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 10 "arena"
constexpr uint32_t reverb_preset10[] = {
    0x01015CE7, 0x0000004C, 0x00000000, 0xC42E8000, 0x40E7AE14, 0x3EA8F5C3,
    0xC491C000, 0x3CA3D70A, 0x41800000, 0x3CF5C28F, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 11 "hangar"
constexpr uint32_t reverb_preset11[] = {
    0x01015CE7, 0x0000004C, 0x00000000, 0xC47A0000, 0x4120CCCD, 0x3E6B851F,
    0xC4168000, 0x3CA3D70A, 0x43460000, 0x3CF5C28F, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 12 "carpeted hallway"
constexpr uint32_t reverb_preset12[] = {
    0x01015CE7, 0x0000004C, 0x00000000, 0xC57A0000, 0x3E99999A, 0x3DCCCCCD,
    0xC4E4E000, 0x3B03126F, 0xC4CBC000, 0x3CF5C28F, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 13 "hallway"
constexpr uint32_t reverb_preset13[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC3960000, 0x3FBEB852, 0x3F170A3D,
    0xC4986000, 0x3BE56042, 0x43CD8000, 0x3C343958, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 14 "stone corridor"
constexpr uint32_t reverb_preset14[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC36D0000, 0x402CCCCD, 0x3F4A3D71,
    0xC497C000, 0x3C54FDF4, 0x43C58000, 0x3CA3D70A, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 15 "alley"
constexpr uint32_t reverb_preset15[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC3870000, 0x3FBEB852, 0x3F5C28F6,
    0xC4968000, 0x3BE56042, 0xC0800000, 0x3C343958, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 16 "forest"
constexpr uint32_t reverb_preset16[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC54E4000, 0x3FBEB852, 0x3F0A3D71,
    0xC5200000, 0x3E25E354, 0xC4194000, 0x3DB43958, 0x429E0000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 17 "city"
constexpr uint32_t reverb_preset17[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC4480000, 0x3FBEB852, 0x3F2B851F,
    0xC50E1000, 0x3BE56042, 0xC50A9000, 0x3C343958, 0x42480000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 18 "mountains"
constexpr uint32_t reverb_preset18[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC51C4000, 0x3FBEB852, 0x3E570A3D,
    0xC52DC000, 0x3E99999A, 0xC4FBC000, 0x3DCCCCCD, 0x41D80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 19 "quarry"
constexpr uint32_t reverb_preset19[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC47A0000, 0x3FBEB852, 0x3F547AE1,
    0xC61C4000, 0x3D79DB23, 0x43FA0000, 0x3CCCCCCD, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 20 "plain"
constexpr uint32_t reverb_preset20[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC4FA0000, 0x3FBEB852, 0x3F000000,
    0xC51A2000, 0x3E374BC7, 0xC51D2000, 0x3DCCCCCD, 0x41A80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 21 "parking lot"
constexpr uint32_t reverb_preset21[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0x00000000, 0x3FD33333, 0x3FC00000,
    0xC4AA6000, 0x3C03126F, 0xC4902000, 0x3C449BA6, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 22 "sewer pipe"
constexpr uint32_t reverb_preset22[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC47A0000, 0x4033D70A, 0x3E0F5C29,
    0x43D68000, 0x3C656042, 0x44220000, 0x3CAC0831, 0x42A00000, 0x42700000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 23 "underwater"
constexpr uint32_t reverb_preset23[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC57A0000, 0x3FBEB852, 0x3DCCCCCD,
    0xC3E08000, 0x3BE56042, 0x44D48000, 0x3C343958, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 24 "small room"
constexpr uint32_t reverb_preset24[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC4160000, 0x3F8CCCCD, 0x3F547AE1,
    0xC3C80000, 0x3BA3D70A, 0x43FA0000, 0x3C23D70A, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 25 "medium room"
constexpr uint32_t reverb_preset25[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC4160000, 0x3FA66666, 0x3F547AE1,
    0xC47A0000, 0x3C23D70A, 0xC3480000, 0x3CA3D70A, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 26 "large room"
constexpr uint32_t reverb_preset26[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC4160000, 0x3FC00000, 0x3F547AE1,
    0xC4C80000, 0x3CA3D70A, 0xC47A0000, 0x3D23D70A, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 27 "medium hall"
constexpr uint32_t reverb_preset27[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC4160000, 0x3FE66666, 0x3F333333,
    0xC4A28000, 0x3C75C28F, 0xC4480000, 0x3CF5C28F, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 28 "large hall"
constexpr uint32_t reverb_preset28[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC4160000, 0x3FE66666, 0x3F333333,
    0xC4FA0000, 0x3CF5C28F, 0xC4AF0000, 0x3D75C28F, 0x42C80000, 0x42C80000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
// reverb (0x5CE7) preset 29 "plate"
constexpr uint32_t reverb_preset29[] = {
    0x01015CE7, 0x0000004C, 0xC47A0000, 0xC3480000, 0x3FA66666, 0x3F666666,
    0x00000000, 0x3B03126F, 0x00000000, 0x3C23D70A, 0x42C80000, 0x42960000,
    0x459C4000, 0x00000000, 0x00000001, 0x42C80000, 0x42A00000, 0x00000000,
    0xC61C4000,
};
constexpr FirmwarePreset reverb_presets[] = {
    { "default", reverb_preset0, sizeof(reverb_preset0) },
    { "generic", reverb_preset1, sizeof(reverb_preset1) },
    { "padded cell", reverb_preset2, sizeof(reverb_preset2) },
    { "preset room", reverb_preset3, sizeof(reverb_preset3) },
    { "bathroom", reverb_preset4, sizeof(reverb_preset4) },
    { "living room", reverb_preset5, sizeof(reverb_preset5) },
    { "stone room", reverb_preset6, sizeof(reverb_preset6) },
    { "auditorium", reverb_preset7, sizeof(reverb_preset7) },
    { "concert hall", reverb_preset8, sizeof(reverb_preset8) },
    { "cave", reverb_preset9, sizeof(reverb_preset9) },
    { "arena", reverb_preset10, sizeof(reverb_preset10) },
    { "hangar", reverb_preset11, sizeof(reverb_preset11) },
    { "carpeted hallway", reverb_preset12, sizeof(reverb_preset12) },
    { "hallway", reverb_preset13, sizeof(reverb_preset13) },
    { "stone corridor", reverb_preset14, sizeof(reverb_preset14) },
    { "alley", reverb_preset15, sizeof(reverb_preset15) },
    { "forest", reverb_preset16, sizeof(reverb_preset16) },
    { "city", reverb_preset17, sizeof(reverb_preset17) },
    { "mountains", reverb_preset18, sizeof(reverb_preset18) },
    { "quarry", reverb_preset19, sizeof(reverb_preset19) },
    { "plain", reverb_preset20, sizeof(reverb_preset20) },
    { "parking lot", reverb_preset21, sizeof(reverb_preset21) },
    { "sewer pipe", reverb_preset22, sizeof(reverb_preset22) },
    { "underwater", reverb_preset23, sizeof(reverb_preset23) },
    { "small room", reverb_preset24, sizeof(reverb_preset24) },
    { "medium room", reverb_preset25, sizeof(reverb_preset25) },
    { "large room", reverb_preset26, sizeof(reverb_preset26) },
    { "medium hall", reverb_preset27, sizeof(reverb_preset27) },
    { "large hall", reverb_preset28, sizeof(reverb_preset28) },
    { "plate", reverb_preset29, sizeof(reverb_preset29) },
};

// generator (0x5CE8) preset 0 "All Off"
constexpr uint32_t generator_preset0[] = {
    0x01015CE8, 0x00000020, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000,
};
constexpr FirmwarePreset generator_presets[] = {
    { "All Off", generator_preset0, sizeof(generator_preset0) },
};

// mixer (0x5CE9) preset 0 "Full volume mix"
constexpr uint32_t mixer_preset0[] = {
    0x01015CE9, 0x00000018, 0x3F800000, 0x3F800000, 0x00000020, 0x00000020,
};
constexpr FirmwarePreset mixer_presets[] = {
    { "Full volume mix", mixer_preset0, sizeof(mixer_preset0) },
};

// pitch_shift (0x5CEA) preset 0 "Default"
constexpr uint32_t pitch_shift_preset0[] = {
    0x01015CEA, 0x0000000C, 0x00000000,
};
constexpr FirmwarePreset pitch_shift_presets[] = {
    { "Default", pitch_shift_preset0, sizeof(pitch_shift_preset0) },
};

// delay (0x5CEB) preset 0 "Default Delay"
constexpr uint32_t delay_preset0[] = {
    0x01015CEB, 0x00000080, 0x00000000, 0x3CA3D70A, 0x42C80000, 0x3ECCCCCD,
    0x00000000, 0x00000001, 0x45BB8000, 0x00000000, 0x00000000, 0x43960000,
    0x3E99999A, 0x00000000, 0x00000001, 0x457A0000, 0x00000000, 0x00000000,
    0x43FA0000, 0x3E4CCCCD, 0x00000000, 0x00000001, 0x44FA0000, 0x00000000,
    0x00000000, 0x44480000, 0x3DCCCCCD, 0x3F451EB8, 0x00000001, 0x447A0000,
    0x00000000, 0x3C23D70A,
};
// delay (0x5CEB) preset 1 "Mono Chorus"
constexpr uint32_t delay_preset1[] = {
    0x01015CEB, 0x00000080, 0x3F000000, 0x3F333333, 0x42200000, 0x3E2AAAC1,
    0x00000000, 0x00000000, 0x447A0000, 0x00000000, 0x3F99999A, 0x42200000,
    0x3E2AAAC1, 0x00000000, 0x00000000, 0x447A0000, 0x42F00000, 0x3F99999A,
    0x42200000, 0x3E2AAAC1, 0x00000000, 0x00000000, 0x447A0000, 0x43700000,
    0x3F99999A, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x447A0000,
    0x00000000, 0x00000000,
};
// delay (0x5CEB) preset 2 "Stereo Chorus Left"
constexpr uint32_t delay_preset2[] = {
    0x01015CEB, 0x00000080, 0x3F000000, 0x3F666666, 0x42200000, 0x3EAAAA9F,
    0x00000000, 0x00000000, 0x447A0000, 0x00000000, 0x3F99999A, 0x42200000,
    0x3E2AAAC1, 0x00000000, 0x00000000, 0x447A0000, 0x42F00000, 0x3F99999A,
    0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x447A0000, 0x43700000,
    0x3F99999A, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x447A0000,
    0x00000000, 0x00000000,
};
// delay (0x5CEB) preset 3 "Stereo Chorus Right"
constexpr uint32_t delay_preset3[] = {
    0x01015CEB, 0x00000080, 0x3F000000, 0x3F666666, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x447A0000, 0x00000000, 0x3F99999A, 0x42200000,
    0x3E2AAAC1, 0x00000000, 0x00000000, 0x447A0000, 0x42F00000, 0x3F99999A,
    0x42200000, 0x3EAAAA9F, 0x00000000, 0x00000000, 0x447A0000, 0x43700000,
    0x3F99999A, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x447A0000,
    0x00000000, 0x00000000,
};
// delay (0x5CEB) preset 4 "Flanger Mono/Left"
constexpr uint32_t delay_preset4[] = {
    0x01015CEB, 0x00000080, 0x00000000, 0x3DCCCCCD, 0x41200000, 0x3F000000,
    0x00000000, 0x00000000, 0x447A0000, 0x00000000, 0x41100000, 0x41200000,
    0x3F000000, 0x00000000, 0x00000000, 0x447A0000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x447A0000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x447A0000,
    0x00000000, 0x00000000,
};
// delay (0x5CEB) preset 5 "Flanger Right"
constexpr uint32_t delay_preset5[] = {
    0x01015CEB, 0x00000080, 0x00000000, 0x3DCCCCCD, 0x41200000, 0x3F000000,
    0x00000000, 0x00000000, 0x447A0000, 0x43340000, 0x41100000, 0x41200000,
    0x3F000000, 0x00000000, 0x00000000, 0x447A0000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x447A0000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x447A0000,
    0x00000000, 0x00000000,
};
constexpr FirmwarePreset delay_presets[] = {
    { "Default Delay", delay_preset0, sizeof(delay_preset0) },
    { "Mono Chorus", delay_preset1, sizeof(delay_preset1) },
    { "Stereo Chorus Left", delay_preset2, sizeof(delay_preset2) },
    { "Stereo Chorus Right", delay_preset3, sizeof(delay_preset3) },
    { "Flanger Mono/Left", delay_preset4, sizeof(delay_preset4) },
    { "Flanger Right", delay_preset5, sizeof(delay_preset5) },
};

// equalizer (0x5CEC) preset 0 "Single low pass filter"
constexpr uint32_t equalizer_preset0[] = {
    0x01015CEC, 0x00000048, 0x00000009, 0x43C80000, 0x3F800000, 0x00000000,
    0x00000000, 0x43C80000, 0x3F800000, 0x00000000, 0x00000000, 0x43C80000,
    0x3F800000, 0x00000000, 0x00000000, 0x43C80000, 0x3F800000, 0x00000000,
};
// equalizer (0x5CEC) preset 1 "4 band EQ"
constexpr uint32_t equalizer_preset1[] = {
    0x01015CEC, 0x00000048, 0x00000008, 0x42A00000, 0x3F800000, 0x00000000,
    0x00000006, 0x442F0000, 0x3F800000, 0x00000000, 0x00000006, 0x44FA0000,
    0x3F800000, 0x00000000, 0x00000007, 0x45FA0000, 0x3F800000, 0x00000000,
};
constexpr FirmwarePreset equalizer_presets[] = {
    { "Single low pass filter", equalizer_preset0, sizeof(equalizer_preset0) },
    { "4 band EQ", equalizer_preset1, sizeof(equalizer_preset1) },
};


// atrac9 (0x5CAA) preset 0 "None initialized state."
constexpr uint32_t atrac9_preset0[] = {
    0x01015CAA, 0x00000060, 0x00000000, 0xFFFFFFFF, 0x0001FFFF, 0x00000000,
    0x00000000, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000, 0xFFFFFFFF,
    0xFFFFFFFF, 0x00000000, 0x00000000, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000,
    0xBF800000, 0xBF800000, 0x00000000, 0x00000000, 0x00FFFFFF, 0x00000000,
};
constexpr FirmwarePreset atrac9_presets[] = {
    { "None initialized state.", atrac9_preset0, sizeof(atrac9_preset0) },
};

constexpr FirmwareModulePresets modules[] = {
    { 0x5CE0, nullptr, 0 },
    { 0x5CE1, compressor_presets, 1 },
    { 0x5CE2, distortion_presets, 1 },
    { 0x5CE3, envelope_presets, 1 },
    { 0x5CE4, filter_presets, 2 },
    { 0x5CE5, pauser_presets, 1 },
    { 0x5CE6, player_presets, 1 },
    { 0x5CE7, reverb_presets, 30 },
    { 0x5CE8, generator_presets, 1 },
    { 0x5CE9, mixer_presets, 1 },
    { 0x5CEA, pitch_shift_presets, 1 },
    { 0x5CEB, delay_presets, 6 },
    { 0x5CEC, equalizer_presets, 2 },
    { 0x5CED, nullptr, 0 },
    { 0x5CAA, atrac9_presets, 1 },
};

} // namespace

const FirmwareModulePresets *firmware_module_presets(const uint32_t module_id) {
    for (const auto &module : modules) {
        if (module.module_id == module_id)
            return &module;
    }
    return nullptr;
}

const FirmwareVoicePreset *firmware_default_voice_preset(const BussType type) {
    // Voice preset 0 ("Basic Playback") of the firmware voice definitions (ngs.skprx rack init and its
    // per-definition getters): everything but the source is bypassed on the 6-module voices; the
    // 10-module voices also keep their mixer (module 2) running. Bypass lists in firmware order.
    static constexpr uint32_t six_module_voice[] = { 1, 2, 3, 4, 5 };
    static constexpr uint32_t ten_module_voice[] = { 1, 4, 5, 3, 6, 7, 8, 9 };
    static constexpr FirmwareVoicePreset six = { "Basic Playback", six_module_voice, 5 };
    static constexpr FirmwareVoicePreset ten = { "Basic Playback", ten_module_voice, 8 };
    switch (type) {
    case BussType::BUSS_SIMPLE:
    case BussType::BUSS_SIMPLE_ATRAC9:
    case BussType::BUSS_SCREAM:
    case BussType::BUSS_SCREAM_ATRAC9:
        return &six;
    case BussType::BUSS_ATRAC9:
    case BussType::BUSS_NORMAL_PLAYER:
        return &ten;
    default:
        return nullptr;
    }
}

const FirmwarePreset *firmware_default_module_preset(const uint32_t module_id) {
    const FirmwareModulePresets *module = firmware_module_presets(module_id);
    return (module && module->count) ? &module->presets[0] : nullptr;
}

} // namespace ngs
