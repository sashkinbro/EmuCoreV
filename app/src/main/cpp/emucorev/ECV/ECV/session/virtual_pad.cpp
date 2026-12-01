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

#include "virtual_pad.h"

#include "session.h"

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_joystick.h>
#include <SDL3/SDL_log.h>
#include <ctrl/functions.h>

static int virtual_joystick_id = -1;
static SDL_Joystick *virtual_joystick = nullptr;

static bool refresh_overlay_controllers() {
    auto *emuenv = ecv::session().emuenv();
    auto *controller = ecv::session().controller();
    if (!emuenv || !controller || !controller->has_active_session() || !SDL_WasInit(SDL_INIT_GAMEPAD))
        return false;

    refresh_controllers(emuenv->ctrl, *emuenv);
    return true;
}

void detach_overlay_virtual_controller() {
    if (virtual_joystick)
        SDL_CloseJoystick(virtual_joystick);
    if (virtual_joystick_id >= 0)
        SDL_DetachVirtualJoystick(virtual_joystick_id);
    virtual_joystick = nullptr;
    virtual_joystick_id = -1;
    refresh_overlay_controllers();
}

bool attach_overlay_virtual_controller() {
    if (virtual_joystick)
        return refresh_overlay_controllers();

    detach_overlay_virtual_controller();

    if (!SDL_WasInit(SDL_INIT_GAMEPAD))
        return false;
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "EmuCoreV Virtual Controller";

    virtual_joystick_id = SDL_AttachVirtualJoystick(&desc);
    if (virtual_joystick_id == 0) {
        SDL_Log("Could not create overlay virtual controller: %s", SDL_GetError());
        return false;
    }

    virtual_joystick = SDL_OpenJoystick(virtual_joystick_id);
    if (!virtual_joystick) {
        SDL_Log("Could not create virtual joystick: %s", SDL_GetError());
        detach_overlay_virtual_controller();
        return false;
    }

    return refresh_overlay_controllers();
}

bool overlay_virtual_controller_attached() {
    if (!virtual_joystick)
        return false;
    // An in-process relaunch (LoadExec, e.g. picking a game in the God of War Collection) resets
    // the ctrl runtime while our SDL joystick stays open: then the pad is no longer in the
    // controller list and every overlay press was ignored until the overlay was toggled. Report
    // "not attached" so the overlay re-attaches (which refreshes the controller list).
    auto *emuenv = ecv::session().emuenv();
    if (!emuenv)
        return true;
    const std::lock_guard lock(emuenv->ctrl.mutex);
    return emuenv->ctrl.controllers.contains(static_cast<SDL_JoystickID>(virtual_joystick_id));
}

void set_overlay_virtual_axis(int axis, int16_t value) {
    if (!virtual_joystick)
        return;

    SDL_SetJoystickVirtualAxis(virtual_joystick, axis, value);
}

void set_overlay_virtual_button(int button, bool value) {
    if (!virtual_joystick)
        return;

    if (button == -SDL_GAMEPAD_AXIS_LEFT_TRIGGER || button == -SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
        // l2/r2
        SDL_SetJoystickVirtualAxis(virtual_joystick, -button, value ? SDL_MAX_SINT16 : SDL_MIN_SINT16);
    else if (button >= 0 && button < SDL_GAMEPAD_BUTTON_COUNT)
        SDL_SetJoystickVirtualButton(virtual_joystick, button, value);
}
