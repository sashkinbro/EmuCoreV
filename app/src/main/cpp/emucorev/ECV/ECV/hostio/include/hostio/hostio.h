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

// What the Android shell hands to the core: gamepads, fingers, text input, sensors and the session wake-ups.
// The shell (Kotlin, through JNI) writes; the launch loop and the guest-facing modules read. Nothing here
// depends on JNI or on a platform library.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace hostio {

// Gamepad button and axis numbers. They are stored in the configuration (controller_binds / controller_axis_binds)
// and by the Kotlin settings, so the values never change.
enum Button : int {
    BUTTON_SOUTH = 0,
    BUTTON_EAST = 1,
    BUTTON_WEST = 2,
    BUTTON_NORTH = 3,
    BUTTON_BACK = 4,
    BUTTON_GUIDE = 5,
    BUTTON_START = 6,
    BUTTON_LEFT_STICK = 7,
    BUTTON_RIGHT_STICK = 8,
    BUTTON_LEFT_SHOULDER = 9,
    BUTTON_RIGHT_SHOULDER = 10,
    BUTTON_DPAD_UP = 11,
    BUTTON_DPAD_DOWN = 12,
    BUTTON_DPAD_LEFT = 13,
    BUTTON_DPAD_RIGHT = 14,
    BUTTON_COUNT = 15,
};

enum Axis : int {
    AXIS_LEFTX = 0,
    AXIS_LEFTY = 1,
    AXIS_RIGHTX = 2,
    AXIS_RIGHTY = 3,
    AXIS_LEFT_TRIGGER = 4,
    AXIS_RIGHT_TRIGGER = 5,
    AXIS_COUNT = 6,
};

using PadId = int32_t; // Android InputDevice id (the on-screen overlay pad uses overlay_pad_id)
constexpr PadId overlay_pad_id = 0x7ffff001;

// A connected gamepad. Sticks are -32768..32767, triggers 0..32767.
class Gamepad {
public:
    Gamepad(PadId id, std::string name, bool can_rumble, bool dualshock)
        : id(id)
        , name(std::move(name))
        , can_rumble(can_rumble)
        , dualshock(dualshock) {}

    const PadId id;
    const std::string name;
    const bool can_rumble;
    const bool dualshock; // DualShock 4 / DualSense: reported to the guest as a DS4

    bool button(int b) const { return b >= 0 && b < BUTTON_COUNT && (buttons.load(std::memory_order_relaxed) >> b & 1u) != 0; }
    int16_t axis(int a) const { return a >= 0 && a < AXIS_COUNT ? axes[a].load(std::memory_order_relaxed) : int16_t{ 0 }; }
    bool connected() const { return alive.load(std::memory_order_acquire); }
    // Starts (or with 0/0 stops) the motors for the shell's rumble duration; false when this pad has none.
    bool rumble(uint16_t low, uint16_t high) const;

    std::atomic<uint32_t> buttons{ 0 };
    std::atomic<int16_t> axes[AXIS_COUNT] = {};
    std::atomic<bool> alive{ true };
};
using GamepadPtr = std::shared_ptr<Gamepad>;

// Registry written by the shell.
void pad_added(PadId id, const std::string &name, bool can_rumble, bool dualshock);
void pad_removed(PadId id);
void pad_button(PadId id, int button, bool down);
void pad_axis(PadId id, int axis, int16_t value);
GamepadPtr pad(PadId id);
std::vector<GamepadPtr> pads();

// Outputs implemented by the shell.
struct Outputs {
    std::function<void(PadId, float low, float high, int length_ms)> rumble;
    std::function<void(float strength, int length_ms)> phone_vibrate; // strength 0 stops
};
void set_outputs(Outputs outputs);
void phone_vibrate(float strength, int length_ms);

// A finger on the touch screen, normalised to 0..1.
enum FingerType : uint32_t { FINGER_DOWN = 1, FINGER_UP, FINGER_MOTION, FINGER_CANCELED };
using TouchID = int64_t;
using FingerID = int64_t;
struct TouchFingerEvent {
    uint32_t type = 0;
    TouchID touchID = 0;
    FingerID fingerID = 0;
    float x = 0.f;
    float y = 0.f;
    float pressure = 0.f;
};

// A finger on a gamepad's touchpad (only for pads that report one; the Android pads of the shell report none).
enum TouchpadType : uint32_t { TOUCHPAD_DOWN = 1, TOUCHPAD_UP, TOUCHPAD_MOTION };
struct GamepadTouchpadEvent {
    uint32_t type = 0;
    PadId which = 0;
    int32_t touchpad = 0;
    int32_t finger = 0;
    float x = 0.f;
    float y = 0.f;
    float pressure = 0.f;
};

enum SensorType : int32_t { SENSOR_ACCEL = 1, SENSOR_GYRO = 2 };
struct SensorEvent {
    SensorType type = SENSOR_ACCEL;
    uint64_t timestamp = 0; // host_clock ticks at delivery, ns
    uint64_t sensor_timestamp = 0; // the sensor's own clock, ns
    float data[3] = {};
};
constexpr float standard_gravity = 9.80665f;

enum class EventType {
    Quit, // the shell wants the launch to end
    Wake, // wakes the launch loop (pause menu of the resident shell)
    ImeCompletion, // the keyboard finished: submit what was typed
    ImeKey, // a key that edits the guest text field (code = Android key code)
    ImeText, // committed text
    ImeEditing, // composing text
    Finger,
    PadAdded,
    PadRemoved,
    PadButtonDown, // code = button
    Sensor,
};

struct Event {
    EventType type = EventType::Wake;
    PadId pad = 0;
    int code = 0;
    std::string text;
    TouchFingerEvent finger;
    SensorEvent sensor;
};

// Thread-safe queue consumed by the launch loop.
void post(Event event);
// Waits up to timeout for an event; false on timeout.
bool wait_event(Event &event, std::chrono::milliseconds timeout);
// Drops everything queued except a quit request (a new launch starts clean).
void clear_events();
// A quit request ends the launch it was made for and no later one: it is accepted only while a run is alive
// (open_quit_scope .. close_quit_scope), and closing the scope drops what is still queued, so a quit that
// arrives after the loop ended can never stop the next game.
void open_quit_scope();
bool request_quit(); // false when no run is alive (nothing was queued)
void close_quit_scope();

// Device accelerometer and gyroscope. Samples arrive as Sensor events while sampling runs.
bool device_sensors_present();
void sensors_start();
void sensors_stop();

// The game surface of the shell's SurfaceView. The window handle stays valid while a reference returned by
// window_acquire() is alive, also after the shell destroyed the surface.
void window_created(void *jni_env, void *jni_surface); // surfaceCreated: takes the native window of the Surface
void window_resized(int width, int height); // surfaceChanged: size in pixels
void window_destroyed(); // surfaceDestroyed
bool window_present();
int window_width();
int window_height();
// ANativeWindow* reference owner; empty when there is no surface.
std::shared_ptr<void> window_acquire();

} // namespace hostio
