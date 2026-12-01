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

// Touch and rear-contact commands from the UI thread. They never wait on the save-state operation mutex:
// they are queued and applied in order by whoever can take it without waiting.
void submit_touch_mode(int mode);
void submit_rear_touch_contact(int slot, bool pressed, float x, float y);
void submit_clear_touch_contacts();
// Called by the launch loop each iteration; takes the mutex only when something is queued.
void apply_pending_touch_commands();
