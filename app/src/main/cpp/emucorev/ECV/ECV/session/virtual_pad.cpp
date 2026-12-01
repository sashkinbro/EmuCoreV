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

#include <ctrl/functions.h>
#include <hostio/hostio.h>

#include <algorithm>

static bool refresh_overlay_controllers() {
    auto *emuenv = ecv::session().emuenv();
    auto *controller = ecv::session().controller();
    if (!emuenv || !controller || !controller->has_active_session())
        return false;

    refresh_controllers(emuenv->ctrl, *emuenv);
    return true;
}

void detach_overlay_virtual_controller() {
    hostio::pad_removed(hostio::overlay_pad_id);
    refresh_overlay_controllers();
}

bool attach_overlay_virtual_controller() {
    if (hostio::pad(hostio::overlay_pad_id))
        return refresh_overlay_controllers();

    hostio::pad_added(hostio::overlay_pad_id, "EmuCoreV Virtual Controller", false, false);
    return refresh_overlay_controllers();
}

bool overlay_virtual_controller_attached() {
    if (!hostio::pad(hostio::overlay_pad_id))
        return false;
    // An in-process relaunch (LoadExec, e.g. picking a game in the God of War Collection) resets
    // the ctrl runtime while the overlay pad stays registered: then the pad is no longer in the
    // controller list and every overlay press was ignored until the overlay was toggled. Report
    // "not attached" so the overlay re-attaches (which refreshes the controller list).
    auto *emuenv = ecv::session().emuenv();
    if (!emuenv)
        return true;
    const std::lock_guard lock(emuenv->ctrl.mutex);
    return emuenv->ctrl.controllers.contains(hostio::overlay_pad_id);
}

void set_overlay_virtual_axis(int axis, int16_t value) {
    if (axis < 0 || axis >= hostio::AXIS_COUNT)
        return;
    if (axis == hostio::AXIS_LEFT_TRIGGER || axis == hostio::AXIS_RIGHT_TRIGGER) {
        // The overlay sends the raw joystick range (released = minimum); a trigger is 0..32767.
        value = static_cast<int16_t>((static_cast<int32_t>(value) + 32768) / 2);
    }
    hostio::pad_axis(hostio::overlay_pad_id, axis, value);
}

void set_overlay_virtual_button(int button, bool value) {
    if (button == -hostio::AXIS_LEFT_TRIGGER || button == -hostio::AXIS_RIGHT_TRIGGER)
        // l2/r2
        hostio::pad_axis(hostio::overlay_pad_id, -button, value ? 32767 : 0);
    else if (button >= 0 && button < hostio::BUTTON_COUNT)
        hostio::pad_button(hostio::overlay_pad_id, button, value);
}
