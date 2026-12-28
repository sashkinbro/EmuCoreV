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

#pragma once

#include <kernel/types.h>
#include <module/bridge.h>
#include <util/types.h>

struct CPUState;
struct EmuEnvState;
struct KernelState;

void init_libraries(EmuEnvState &emuenv);
void init_exported_vars(EmuEnvState &emuenv);
void call_import(EmuEnvState &emuenv, CPUState &cpu, uint32_t nid, SceUID thread_id);
// The JIT does the calls of simple imports itself (cpu/import_code.h). Not enabled: every import goes through call_import.
void init_import_code(EmuEnvState &emuenv, bool enabled);

// Returns true if the NID has an HLE (C++) implementation in nids.inc.
// Used to determine if an LLE export should be overridden with HLE dispatch.
bool has_hle_implementation(uint32_t nid);

/**
 * \brief Loads a dynamic module into memory if it wasn't already loaded. If it was, find it and return it.
 * \param emuenv PlayStation Vita emulated environment
 * \param module_path Full path of module file (with device)
 * \return UID of the loaded module object or SCE_ERROR on failure
 */
SceUID load_module(EmuEnvState &emuenv, const std::string &module_path);
int unload_module(EmuEnvState &emuenv, SceUID module_id);
// Makes a module known to the `$B2` cheat codes, which count the modules in the order they come.
void register_cheat_module(EmuEnvState &emuenv, const SceKernelModuleInfo &info);
// `main` first, the others in the order they were loaded
void register_cheat_modules(EmuEnvState &emuenv, const SceKernelModuleInfo &main);
// the modules are those of a save now
void register_cheat_modules_again(EmuEnvState &emuenv);

// A system module that is only C++ here still takes the memory it takes on the console, or all that comes later lies elsewhere.
void take_room_of_module(EmuEnvState &emuenv, SceSysmoduleModuleId module_id);
void give_back_room_of_module(EmuEnvState &emuenv, SceSysmoduleModuleId module_id);

uint32_t start_module(EmuEnvState &emuenv, const SceKernelModuleInfo &module, SceSize args = 0, Ptr<const void> argp = Ptr<const void>{});
uint32_t stop_module(EmuEnvState &emuenv, const SceKernelModuleInfo &module, SceSize args = 0, Ptr<const void> argp = Ptr<const void>{});

/**
 * \brief Loads and run a system module
 * \param emuenv PlayStation Vita emulated environment
 * \param module_id System Module ID of the module to load
 * \return False on failure, true on success
 */
bool load_sys_module(EmuEnvState &emuenv, SceSysmoduleModuleId module_id);
int unload_sys_module(EmuEnvState &emuenv, SceSysmoduleModuleId module_id);
bool load_sys_module_internal_with_arg(EmuEnvState &emuenv, SceSysmoduleInternalModuleId module_id, SceSize args, Ptr<void> argp, int *retcode);

void load_taihen_plugins_for_title(EmuEnvState &emuenv, const std::string &titleid);

Ptr<void> create_vtable(const std::vector<uint32_t> &nids, MemState &mem);
Ptr<void> get_client_vtable(KernelState &kernel, MemState &mem);
