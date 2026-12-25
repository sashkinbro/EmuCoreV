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

#include <ctrl/ctrl.h>
#include <ctrl/functions.h>
#include <ctrl/state.h>

#include <cheat/functions.h>
#include <config/state.h>
#include <display/functions.h>
#include <display/state.h>
#include <emucorev/input_state.h>
#include <kernel/state.h>
#include <kernel/input_read_continuation.h>
#include <util/log.h>

#if ECV_ORACLE
#include <ecv_lab_input.h> // oracle: lab input injection (debug builds only)
#endif

static int reserve_port(CtrlState &state) {
    for (int i = 0; i < SCE_CTRL_MAX_WIRELESS_NUM; i++) {
        if (state.free_ports[i]) {
            state.free_ports[i] = false;
            return i;
        }
    }

    // No free port found.
    return -1;
}

SceCtrlExternalInputMode get_type_of_controller(CtrlState &state, int port) {
    for (const auto &[guid, controller] : state.controllers) {
        if (controller.port == port) {
            return controller.controller->dualshock ? SCE_CTRL_TYPE_DS4 : SCE_CTRL_TYPE_DS3;
        }
    }
    return SCE_CTRL_TYPE_DS3;
}

void latch_gamepad_button(CtrlState &state, hostio::PadId gamepad, uint8_t button) {
    if (button >= 64)
        return;
    const std::lock_guard<std::mutex> guard(state.mutex);
    const auto it = state.controllers.find(gamepad);
    if (it != state.controllers.end())
        it->second.latched_buttons |= uint64_t{ 1 } << button;
}

void refresh_controllers(CtrlState &state, EmuEnvState &emuenv) {
    // Remove disconnected controllers
    const std::lock_guard lock(state.mutex);
    for (ControllerList::iterator controller = state.controllers.begin(); controller != state.controllers.end();) {
        if (controller->second.controller->connected()) {
            ++controller;
        } else {
            state.free_ports[controller->second.port] = true;
            controller = state.controllers.erase(controller);
            state.controllers_num--;
        }
    }

    // Add new controllers
    for (const GamepadPtr &gamepad : hostio::pads()) {
        if (state.controllers_num >= SCE_CTRL_MAX_WIRELESS_NUM) {
            break;
        }

        // Keyed by the device id: two identical pads share everything else.
        if (!state.controllers.contains(gamepad->id) && gamepad->connected()) {
            // Reserve the port only once the pad is usable, so no failure path leaks it.
            Controller new_controller;
            new_controller.port = reserve_port(state);
            if (new_controller.port == -1) { // Port not available
                break;
            }
            new_controller.controller = gamepad;
            new_controller.name = gamepad->name.c_str();
            // The shell reports no pad sensors or lights: the built-in device sensors serve motion.
            new_controller.has_gyro = false;
            new_controller.has_accel = false;
            new_controller.has_led = false;

            state.controllers.emplace(gamepad->id, new_controller);
            state.controllers_num++;
        }
    }
    state.has_motion_support = false;
}

static void apply_keyboard(uint32_t *buttons, float axes[4], bool ext, EmuEnvState &emuenv) {
    const auto &kb = emuenv.ctrl.keyboard_state;
    const uint32_t kb_buttons = ext ? kb.buttons_ext : kb.buttons;

    *buttons |= kb_buttons;
    axes[0] += kb.axes[0];
    axes[1] += kb.axes[1];
    axes[2] += kb.axes[2];
    axes[3] += kb.axes[3];
}

static std::array<ControllerBinding, 13> get_controller_bindings(EmuEnvState &emuenv) {
    return { {
        { emuenv.cfg.controller_binds[hostio::BUTTON_BACK], SCE_CTRL_SELECT },
        { emuenv.cfg.controller_binds[hostio::BUTTON_START], SCE_CTRL_START },
        { emuenv.cfg.controller_binds[hostio::BUTTON_DPAD_UP], SCE_CTRL_UP },
        { emuenv.cfg.controller_binds[hostio::BUTTON_DPAD_RIGHT], SCE_CTRL_RIGHT },
        { emuenv.cfg.controller_binds[hostio::BUTTON_DPAD_DOWN], SCE_CTRL_DOWN },
        { emuenv.cfg.controller_binds[hostio::BUTTON_DPAD_LEFT], SCE_CTRL_LEFT },
        { emuenv.cfg.controller_binds[hostio::BUTTON_LEFT_SHOULDER], SCE_CTRL_L },
        { emuenv.cfg.controller_binds[hostio::BUTTON_RIGHT_SHOULDER], SCE_CTRL_R },
        { emuenv.cfg.controller_binds[hostio::BUTTON_NORTH], SCE_CTRL_TRIANGLE },
        { emuenv.cfg.controller_binds[hostio::BUTTON_EAST], SCE_CTRL_CIRCLE },
        { emuenv.cfg.controller_binds[hostio::BUTTON_SOUTH], SCE_CTRL_CROSS },
        { emuenv.cfg.controller_binds[hostio::BUTTON_WEST], SCE_CTRL_SQUARE },
        { emuenv.cfg.controller_binds[hostio::BUTTON_GUIDE], SCE_CTRL_PSBUTTON },
    } };
}

std::array<ControllerBinding, 15> get_controller_bindings_ext(EmuEnvState &emuenv) {
    return { {
        { emuenv.cfg.controller_binds[hostio::BUTTON_BACK], SCE_CTRL_SELECT },
        { emuenv.cfg.controller_binds[hostio::BUTTON_LEFT_STICK], SCE_CTRL_L3 },
        { emuenv.cfg.controller_binds[hostio::BUTTON_RIGHT_STICK], SCE_CTRL_R3 },
        { emuenv.cfg.controller_binds[hostio::BUTTON_START], SCE_CTRL_START },
        { emuenv.cfg.controller_binds[hostio::BUTTON_DPAD_UP], SCE_CTRL_UP },
        { emuenv.cfg.controller_binds[hostio::BUTTON_DPAD_RIGHT], SCE_CTRL_RIGHT },
        { emuenv.cfg.controller_binds[hostio::BUTTON_DPAD_DOWN], SCE_CTRL_DOWN },
        { emuenv.cfg.controller_binds[hostio::BUTTON_DPAD_LEFT], SCE_CTRL_LEFT },
        { emuenv.cfg.controller_binds[hostio::BUTTON_LEFT_SHOULDER], SCE_CTRL_L1 },
        { emuenv.cfg.controller_binds[hostio::BUTTON_RIGHT_SHOULDER], SCE_CTRL_R1 },
        { emuenv.cfg.controller_binds[hostio::BUTTON_NORTH], SCE_CTRL_TRIANGLE },
        { emuenv.cfg.controller_binds[hostio::BUTTON_EAST], SCE_CTRL_CIRCLE },
        { emuenv.cfg.controller_binds[hostio::BUTTON_SOUTH], SCE_CTRL_CROSS },
        { emuenv.cfg.controller_binds[hostio::BUTTON_WEST], SCE_CTRL_SQUARE },
        { emuenv.cfg.controller_binds[hostio::BUTTON_GUIDE], SCE_CTRL_PSBUTTON },
    } };
}

static float axis_to_axis(int16_t axis) {
    const auto unsigned_axis = static_cast<float>(axis - INT16_MIN);
    assert(unsigned_axis >= 0);
    assert(unsigned_axis <= UINT16_MAX);

    const auto f = unsigned_axis / UINT16_MAX;

    const auto output = std::clamp(((f * 2) - 1), -1.0f, 1.f);

    return output;
}

static uint8_t float_to_byte(float f) {
    const auto clamped_f = std::clamp(f, -1.0f, 1.0f);
    const auto mapped = (clamped_f * 0.5f) + 0.5f;

    return static_cast<uint8_t>(mapped * 255);
}

static bool gamepad_button_down(const hostio::Gamepad &controller, int button, uint64_t latched) {
    return controller.button(button)
        || (button >= 0 && button < 64 && (latched & (uint64_t{ 1 } << button)) != 0);
}

static void apply_controller(EmuEnvState &emuenv, uint32_t *buttons, float axes[4], Controller &pad, bool ext) {
    const hostio::Gamepad &controller = *pad.controller;
    const uint64_t latched = pad.latched_buttons;
    pad.latched_buttons = 0;
    const auto &axis_binds = emuenv.cfg.controller_axis_binds;

    if (ext) {
        for (const auto &binding : get_controller_bindings_ext(emuenv)) {
            if (gamepad_button_down(controller, binding.controller, latched)) {
                *buttons |= binding.button;
            }
        }

        if (controller.axis(axis_binds[4]) > 0x3FFF) {
            *buttons |= SCE_CTRL_L2;
        }
        if (controller.axis(axis_binds[5]) > 0x3FFF) {
            *buttons |= SCE_CTRL_R2;
        }
    } else {
        for (const auto &binding : get_controller_bindings(emuenv)) {
            if (gamepad_button_down(controller, binding.controller, latched)) {
                *buttons |= binding.button;
            }
        }
    }

    axes[0] += axis_to_axis(controller.axis(axis_binds[0]));
    axes[1] += axis_to_axis(controller.axis(axis_binds[1]));
    axes[2] += axis_to_axis(controller.axis(axis_binds[2]));
    axes[3] += axis_to_axis(controller.axis(axis_binds[3]));
}

static void retrieve_ctrl_data(EmuEnvState &emuenv, int port, bool is_v2, bool negative, bool from_ext_function, SceUInt32 &buttons, SceUInt8 &lx, SceUInt8 &ly, SceUInt8 &rx, SceUInt8 &ry) {
    std::lock_guard<std::mutex> guard(emuenv.ctrl.mutex);

    if (port == 0) {
        port++;
    }
    CtrlState &state = emuenv.ctrl;

    std::array<float, 4> axes{};
    axes.fill(0);

    const auto reset_axes = [&]() {
        // Re-center joysticks to (128,128). Range is (0-255,0-255).
        SceCtrlPadInputMode mode = from_ext_function ? state.input_mode_ext : state.input_mode;
        if (mode == SCE_CTRL_MODE_DIGITAL) {
            lx = 0x80;
            ly = 0x80;
            rx = 0x80;
            ry = 0x80;
        } else {
            lx = float_to_byte(axes[0]);
            ly = float_to_byte(axes[1]);
            rx = float_to_byte(axes[2]);
            ry = float_to_byte(axes[3]);
        }
        if (negative)
            buttons ^= ~0;
    };

    if (state.input_intercepted() || emuenv.drop_inputs) {
        cheat::set_buttons(emuenv.cheat, 0);
        reset_axes();
        return;
    }

    if (emuenv.cfg.current_config.pstv_mode) {
        if (port == 1) {
            apply_keyboard(&buttons, axes.data(), is_v2, emuenv);
        }
        emucorev::input_state::apply_pad_state(port - 1, buttons, axes.data());
        for (auto &[_, controller] : state.controllers) {
            if (controller.port + 1 == port) {
                // sceCtrl ports are 1-based and the controller index is 0-based. Need to convert.
                apply_controller(emuenv, &buttons, axes.data(), controller, is_v2);
            }
        }
    } else if (port == 1) {
        // If not in PSTV mode, every controller input is considered as a port 1 input
        apply_keyboard(&buttons, axes.data(), is_v2, emuenv);
        emucorev::input_state::apply_all_pad_states(buttons, axes.data());
        for (auto &[_, controller] : state.controllers) {
            apply_controller(emuenv, &buttons, axes.data(), controller, is_v2);
        }
    }
#if ECV_ORACLE
    if (port == 1)
        ecv::oracle::lab_input::apply_ctrl(is_v2, buttons, axes.data());
#endif

    // Hand the pad over in positive logic, the cheat engine needs it to evaluate `$C2` codes.
    if (port == 1)
        cheat::set_buttons(emuenv.cheat, buttons);

    reset_axes();
}

int ctrl_get(const SceUID thread_id, EmuEnvState &emuenv, int port, SceCtrlData2 *pData, SceUInt32 count, bool negative, bool is_peek, bool is_v2, bool from_ext) {
    const char *const export_name = "sceCtrl*Buffer*";
    // measured, program twin3
    if (port < 0 || port >= static_cast<int>(std::size(emuenv.ctrl.last_vcount)) || !pData || count == 0 || count > 64)
        return RET_ERROR(SCE_CTRL_ERROR_INVALID_ARG);
    if (port > 1 && !emuenv.cfg.current_config.pstv_mode)
        return RET_ERROR(is_v2 ? SCE_CTRL_ERROR_NO_DEVICE : SCE_CTRL_ERROR_INVALID_ARG);

    memset(pData, 0, sizeof(SceCtrlData2) * count);

    CtrlState &state = emuenv.ctrl;

    int nb_returned_data = 1;
    if (is_peek) {
        nb_returned_data = count;
    } else {
        const uint64_t current_vcount = emuenv.display.vblank_count.load();
        if (current_vcount <= state.last_vcount[port] && !input_read_resuming_after_vblank()) {
            // sceCtrlRead is blocking, wait for the next vsync for the buffer to be updated
            auto thread = emuenv.kernel.get_thread(thread_id);

            wait_vblank(emuenv.display, thread, state.last_vcount[port] + 1, false);
        }
        uint64_t vblank_count = emuenv.display.vblank_count.load();
        nb_returned_data = std::min<int32_t>(count, vblank_count - state.last_vcount[port]);
        state.last_vcount[port] = vblank_count;
        if ((count > 0) && (nb_returned_data < 1))
            nb_returned_data = 1;
    }

    std::chrono::time_point<std::chrono::steady_clock> ts = std::chrono::steady_clock::now();
    uint64_t timestamp = std::chrono::duration_cast<std::chrono::microseconds>(ts.time_since_epoch()).count();
    pData->timeStamp = timestamp;
    retrieve_ctrl_data(emuenv, port, is_v2, negative, from_ext, pData->buttons, pData->lx, pData->ly, pData->rx, pData->ry);

    for (int i = 1; i < nb_returned_data; i++) {
        memcpy(&pData[i], &pData[0], sizeof(SceCtrlData2));

        // update the timestamp, 1 vsync = 1/60 sec = 16 667 us earlier
        pData[i].timeStamp -= i * 16667ULL;
    }

    return nb_returned_data;
}
