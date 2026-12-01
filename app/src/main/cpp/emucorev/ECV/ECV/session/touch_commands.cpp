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

#include "touch_commands.h"

#include "session.h"

#include <emucorev/savestate/operation_mutex.h>
#include <ctrl/state.h>
#include <touch/functions.h>

#include <atomic>
#include <mutex>
#include <vector>

// Touch/rear-contact JNI calls come from the UI thread. They must never wait on the save-state operation mutex
// (a save/load can hold it for seconds): commands go into a small queue and are applied, in order, by whoever
// can take the mutex without waiting (the JNI caller via try_lock, otherwise the launch loop).
namespace {
struct PendingTouchCommand {
    enum class Kind { SetMode, Contact, Clear } kind;
    int a = 0; // mode or slot
    bool pressed = false;
    float x = 0.f;
    float y = 0.f;
};
constexpr size_t kMaxPendingTouchCommands = 512;
std::mutex pending_touch_mutex; // guards only the vector; never held across the save-state mutex
std::vector<PendingTouchCommand> pending_touch_commands;
std::atomic<bool> pending_touch_flag{ false };

void enqueue_touch_command(const PendingTouchCommand &command) {
    const std::lock_guard lock(pending_touch_mutex);
    auto &queue = pending_touch_commands;
    if (command.kind == PendingTouchCommand::Kind::Contact) {
        // Coalesce with the newest earlier command of the same slot (stop at a barrier).
        for (auto it = queue.rbegin(); it != queue.rend(); ++it) {
            if (it->kind != PendingTouchCommand::Kind::Contact)
                break;
            if (it->a != command.a)
                continue;
            if (it->pressed && command.pressed) {
                *it = command; // newer position replaces the pending one
                return;
            }
            if (!it->pressed && !command.pressed)
                return; // double release
            break;
        }
        if (command.pressed && queue.size() >= kMaxPendingTouchCommands)
            return; // overload: drop a press, never a release or clear
    } else if (command.kind == PendingTouchCommand::Kind::Clear) {
        // Pending contacts before a clear are moot; a pending mode change is not.
        std::erase_if(queue, [](const PendingTouchCommand &c) { return c.kind == PendingTouchCommand::Kind::Contact; });
    }
    queue.push_back(command);
    pending_touch_flag.store(true, std::memory_order_release);
}

// Caller owns save_state_operation_mutex().
void apply_pending_touch_commands_locked() {
    std::vector<PendingTouchCommand> commands;
    {
        const std::lock_guard lock(pending_touch_mutex);
        commands.swap(pending_touch_commands);
        pending_touch_flag.store(false, std::memory_order_release);
    }
    auto *emuenv = ecv::session().emuenv();
    if (!emuenv)
        return; // no core: nothing stored, nothing to clear
    for (const auto &command : commands) {
        switch (command.kind) {
        case PendingTouchCommand::Kind::SetMode:
            set_touch_mode(emuenv->touch, command.a);
            break;
        case PendingTouchCommand::Kind::Clear:
            clear_touch_contacts(emuenv->touch);
            break;
        case PendingTouchCommand::Kind::Contact: {
            // A release is always applied so a contact can never stay stuck down; only new presses are gated.
            if (command.pressed) {
                auto *controller = ecv::session().controller();
                if (!controller || !controller->is_running())
                    continue;
                if (emuenv->drop_inputs || emuenv->ctrl.input_intercepted())
                    continue;
            }
            set_rear_touch_contact(emuenv->touch, command.a, command.pressed, command.x, command.y);
            break;
        }
        }
    }
}

void submit_touch_command(const PendingTouchCommand &command) {
    enqueue_touch_command(command);
    std::unique_lock lock(emucorev::savestate::save_state_operation_mutex(), std::try_to_lock);
    if (lock.owns_lock())
        apply_pending_touch_commands_locked();
}
} // namespace

// Called by the launch loop each iteration; takes the mutex only when something is queued.
void apply_pending_touch_commands() {
    if (!pending_touch_flag.load(std::memory_order_acquire))
        return;
    const std::lock_guard operation(emucorev::savestate::save_state_operation_mutex());
    apply_pending_touch_commands_locked();
}

void submit_touch_mode(int mode) {
    submit_touch_command({ PendingTouchCommand::Kind::SetMode, mode });
}

void submit_rear_touch_contact(int slot, bool pressed, float x, float y) {
    submit_touch_command({ PendingTouchCommand::Kind::Contact, slot, pressed, x, y });
}

void submit_clear_touch_contacts() {
    submit_touch_command({ PendingTouchCommand::Kind::Clear });
}
