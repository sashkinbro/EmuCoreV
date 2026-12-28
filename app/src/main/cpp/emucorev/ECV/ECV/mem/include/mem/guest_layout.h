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

#include <mem/util.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <string_view>

// Where the console puts the memory of a program. It is the same at every start: a game whose program has a fixed place finds its heap,
// its stacks and its libraries at the same addresses on every console, and cheat codes are written for these addresses.
// Measured on the console with the lab programs twin47 (blocks of every kind and size), twin48 (a program with a fixed place, three
// sizes of it), twin49 (threads, libraries), twin50 (the graphics library, every system module).
namespace guest_layout {

// All that belongs to the program lies from here on, each block in the lowest place that fits. Below it is only what the emulator itself needs.
constexpr Address program_start = 0x81000000U;
// where the emulator goes on when it needs more than the room below the program: far above everything a program can have
constexpr Address spare_start = 0xA0000000U;

constexpr uint32_t page = 0x1000;

// A block begins at a multiple of the highest power of two that is not above its size, at most a megabyte.
constexpr uint32_t alignment_of(uint32_t size) {
    return std::clamp<uint32_t>(std::bit_floor(size), page, 0x100000);
}

// A stack has a page below it that belongs to nobody.
constexpr uint32_t stack_guard_size = page;

// Memory the system takes in every program after its libraries are loaded and before they start, in this order. The first block is
// given back at once; the last one lies at the END of the lowest place that fits.
constexpr uint32_t start_scratch = 0x8000;
constexpr uint32_t start_block = 0x8000;
constexpr uint32_t start_last_block = 0x4000;

struct SystemModule {
    std::string_view file;
    uint32_t code;
    uint32_t data;
};

// The system modules that lie in the memory of the program. All others are shared by the programs of the console and lie elsewhere.
constexpr std::array system_modules = {
    SystemModule{ "adhoc_matching", 0x3E48, 0x4C },
    SystemModule{ "apputil", 0x9F64, 0x70 },
    SystemModule{ "apputil_ext", 0xE98, 0x18 },
    SystemModule{ "avcdec_for_player", 0x1A64, 0x100 },
    SystemModule{ "bgapputil", 0x3B0, 0 },
    SystemModule{ "incoming_dialog", 0x574, 0 },
    SystemModule{ "libSceBeisobmf", 0xBE18, 0xC },
    SystemModule{ "libSceBemp2sys", 0x11BD0, 0x6D8 },
    SystemModule{ "libSceDtcpIp", 0x93D0, 0x2C5 },
    SystemModule{ "libSceJson", 0x6230, 0x49 },
    SystemModule{ "libSceMp4Rec", 0x32148, 0xF4 },
    SystemModule{ "libSceMusicExport", 0x1E24, 0xC },
    SystemModule{ "libSceNearDialogUtil", 0x5760, 0x26C },
    SystemModule{ "libSceNearUtil", 0x492C, 0x164 },
    SystemModule{ "libSceScreenShot", 0x27B4, 0 },
    SystemModule{ "libSceShutterSound", 0x3D8, 0 },
    SystemModule{ "libSceSqlite", 0x5D020, 0xCAC },
    SystemModule{ "libSceTelephonyUtil", 0x474, 0 },
    SystemModule{ "libSceTeleportClient", 0xE924, 0x9B8 },
    SystemModule{ "libSceTeleportServer", 0x430, 0 },
    SystemModule{ "libSceVideoExport", 0x25E8, 0x2B0 },
    SystemModule{ "libSceVideoSearchEmpr", 0x52578, 0x13C0 },
    SystemModule{ "libSceXml", 0xEC54, 0xB4 },
    SystemModule{ "libatrac", 0x355C, 0x1038 },
    SystemModule{ "libclipboard", 0x3F4, 0x4 },
    SystemModule{ "libfiber", 0x1CC0, 0x10 },
    SystemModule{ "libfios2", 0x2B12C, 0x523D },
    SystemModule{ "libhandwriting", 0x11307, 0x29D08 },
    SystemModule{ "libime", 0x2C28, 0x2A0 },
    SystemModule{ "libipmi_nongame", 0xBD3C, 0x30 },
    SystemModule{ "liblocation", 0x33D0, 0x40 },
    SystemModule{ "liblocation_extension", 0x904, 0x830 },
    SystemModule{ "libmln", 0x913C4, 0x240 },
    SystemModule{ "libmlnapplib", 0x2B58, 0x7B0 },
    SystemModule{ "libmlndownloader", 0x62C0, 0x99D },
    SystemModule{ "libnaac", 0x37FF4, 0x16708 },
    SystemModule{ "libngs", 0xC364, 0x3D0 },
    SystemModule{ "libpgf", 0x5CB4, 0xFE8 },
    SystemModule{ "librudp", 0x144C4, 0x8E8 },
    SystemModule{ "libsas", 0x17244, 0x38 },
    SystemModule{ "libsceavplayer", 0x149FC, 0x6C },
    SystemModule{ "libscemp4", 0xFD20, 0x28 },
    SystemModule{ "libsystemgesture", 0x308C, 0xBF0 },
    SystemModule{ "libvoice", 0x83C4, 0x9300 },
    SystemModule{ "libvoiceqos", 0x2C14, 0x1468 },
    SystemModule{ "mail_api_for_local_libc", 0x296C, 0x49 },
    SystemModule{ "notification_util", 0xB58, 0x28 },
    SystemModule{ "np_activity_sdk", 0xA6C, 0x4 },
    SystemModule{ "np_basic", 0x6470, 0x688 },
    SystemModule{ "np_commerce2", 0x2583C, 0x2B8 },
    SystemModule{ "np_matching2", 0x37B70, 0xC18 },
    SystemModule{ "np_message", 0x6FB1C, 0x3BD0 },
    SystemModule{ "np_party", 0x1530, 0x58 },
    SystemModule{ "np_ranking", 0x4BA4, 0x188 },
    SystemModule{ "np_signaling", 0xA828, 0x3B8 },
    SystemModule{ "np_sns_facebook", 0x4824, 0x50 },
    SystemModule{ "np_trophy", 0x125AC, 0x30 },
    SystemModule{ "np_tus", 0x60EC, 0x188 },
    SystemModule{ "pspnet_adhoc", 0x8F80, 0x323C },
    SystemModule{ "trigger_util", 0x31AC, 0x8C4 },
};

constexpr const SystemModule *find_system_module(std::string_view file) {
    for (const SystemModule &module : system_modules)
        if (module.file == file)
            return &module;
    return nullptr;
}

enum class ModulePlace {
    Program, // the program itself: the place its file names
    WithProgram, // a library in the memory of the program
    Apart, // a module the programs of the console share, or one only the emulator has
};

// `path`: with the device, "vs0:sys/external/libngs.suprx"
constexpr ModulePlace place_of_library(std::string_view path) {
    if (path.starts_with("os0:"))
        return ModulePlace::Apart;
    if (!path.starts_with("vs0:"))
        return ModulePlace::WithProgram;
    const size_t name = path.find_last_of('/') + 1;
    return find_system_module(path.substr(name, path.find_last_of('.') - name)) ? ModulePlace::WithProgram : ModulePlace::Apart;
}

} // namespace guest_layout
