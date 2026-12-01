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

#include <emuenv/state.h>

constexpr int kAndroidImeCompletionEvent = 0x494d4544;

bool is_ime_dialog_active(const EmuEnvState &emuenv);
bool is_any_ime_active(const EmuEnvState &emuenv);
void finish_ime_dialog(EmuEnvState &emuenv);
void cancel_ime_dialog(EmuEnvState &emuenv);
bool submit_current_ime(EmuEnvState &emuenv, bool finish_keyboard = true);
bool dismiss_current_ime(EmuEnvState &emuenv);
