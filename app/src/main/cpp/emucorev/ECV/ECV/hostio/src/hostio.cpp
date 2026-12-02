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

#include <hostio/hostio.h>

#include <algorithm>
#include <map>

namespace hostio {

namespace {

std::mutex pads_mutex;
std::map<PadId, GamepadPtr> pad_table;

std::mutex outputs_mutex;
Outputs outputs;

std::mutex events_mutex;
std::condition_variable events_changed;
std::deque<Event> events;
// A launch loop that stalls must not let the queue grow without bound: motion, finger and button events are dropped first.
constexpr size_t max_queued_events = 4096;
// Guarded by events_mutex: true while a Session::run is alive, the only time a quit request has a launch to end.
bool quit_scope_open = false;

} // namespace

bool Gamepad::rumble(uint16_t low, uint16_t high) const {
    if (!can_rumble)
        return false;
    std::function<void(PadId, float, float, int)> hook;
    {
        const std::lock_guard lock(outputs_mutex);
        hook = outputs.rumble;
    }
    if (!hook)
        return false;
    // The motors run for the shell's longest pulse; the guest re-sends its state, a zero state stops them.
    hook(id, static_cast<float>(low) / 65535.0f, static_cast<float>(high) / 65535.0f, 5000);
    return true;
}

void pad_added(PadId id, const std::string &name, bool can_rumble, bool dualshock) {
    {
        const std::lock_guard lock(pads_mutex);
        if (pad_table.contains(id))
            return;
        pad_table.emplace(id, std::make_shared<Gamepad>(id, name, can_rumble, dualshock));
    }
    Event event;
    event.type = EventType::PadAdded;
    event.pad = id;
    post(std::move(event));
}

void pad_removed(PadId id) {
    {
        const std::lock_guard lock(pads_mutex);
        const auto it = pad_table.find(id);
        if (it == pad_table.end())
            return;
        it->second->alive.store(false, std::memory_order_release);
        pad_table.erase(it);
    }
    Event event;
    event.type = EventType::PadRemoved;
    event.pad = id;
    post(std::move(event));
}

void pad_button(PadId id, int button, bool down) {
    if (button < 0 || button >= BUTTON_COUNT)
        return;
    const auto target = pad(id);
    if (!target)
        return;
    if (down)
        target->buttons.fetch_or(1u << button, std::memory_order_relaxed);
    else
        target->buttons.fetch_and(~(1u << button), std::memory_order_relaxed);
    if (down) {
        Event event;
        event.type = EventType::PadButtonDown;
        event.pad = id;
        event.code = button;
        post(std::move(event));
    }
}

void pad_axis(PadId id, int axis, int16_t value) {
    if (axis < 0 || axis >= AXIS_COUNT)
        return;
    if (const auto target = pad(id))
        target->axes[axis].store(value, std::memory_order_relaxed);
}

GamepadPtr pad(PadId id) {
    const std::lock_guard lock(pads_mutex);
    const auto it = pad_table.find(id);
    return it == pad_table.end() ? nullptr : it->second;
}

std::vector<GamepadPtr> pads() {
    const std::lock_guard lock(pads_mutex);
    std::vector<GamepadPtr> result;
    result.reserve(pad_table.size());
    for (const auto &entry : pad_table)
        result.push_back(entry.second);
    return result;
}

void set_outputs(Outputs value) {
    const std::lock_guard lock(outputs_mutex);
    outputs = std::move(value);
}

void phone_vibrate(float strength, int length_ms) {
    std::function<void(float, int)> hook;
    {
        const std::lock_guard lock(outputs_mutex);
        hook = outputs.phone_vibrate;
    }
    if (hook)
        hook(strength, length_ms);
}

void post(Event event) {
    {
        const std::lock_guard lock(events_mutex);
        if (events.size() >= max_queued_events
            && (event.type == EventType::Sensor || event.type == EventType::Finger
                || event.type == EventType::PadButtonDown))
            return;
        events.push_back(std::move(event));
    }
    events_changed.notify_one();
}

bool wait_event(Event &event, std::chrono::milliseconds timeout) {
    std::unique_lock lock(events_mutex);
    if (!events_changed.wait_for(lock, timeout, [] { return !events.empty(); }))
        return false;
    event = std::move(events.front());
    events.pop_front();
    return true;
}

void open_quit_scope() {
    const std::lock_guard lock(events_mutex);
    quit_scope_open = true;
}

bool request_quit() {
    {
        const std::lock_guard lock(events_mutex);
        if (!quit_scope_open)
            return false;
        Event quit;
        quit.type = EventType::Quit;
        events.push_back(std::move(quit));
    }
    events_changed.notify_one();
    return true;
}

void close_quit_scope() {
    const std::lock_guard lock(events_mutex);
    quit_scope_open = false;
    // Whatever is still queued (a second quit among it) was meant for the run that just ended.
    events.clear();
}

void clear_events() {
    const std::lock_guard lock(events_mutex);
    // A quit request that arrived before the loop started still ends this launch.
    std::erase_if(events, [](const Event &event) { return event.type != EventType::Quit; });
}

} // namespace hostio
