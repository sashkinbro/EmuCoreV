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

// One-shot "compile once, everybody else waits" slot (no emulator dependencies, unit tested on the host).
// The first thread to acquire() an empty slot becomes its owner and must call finish() or fail().
// Every other thread blocks on a condition variable (no spinning) until the owner is done and then
// receives the result, a failure included, so a failed compilation can never leave waiters hanging.

#include <condition_variable>
#include <cstdint>
#include <exception>
#include <mutex>

namespace renderer {

template <typename T>
class CompileGate {
public:
    enum class Status {
        Owner, // the caller must compile and then call finish() or fail()
        Ready, // value is valid
        Failed // permanently failed, value is not valid
    };

    struct Acquired {
        Status status;
        T value;
    };

    Acquired acquire() {
        return acquire(0, [](uint64_t) {});
    }

    // self: identifies the caller to later waiters if it becomes the owner (0: nobody they can help).
    // on_wait(owner): called before each wait for another thread's compilation, with the slot locked: the owner cannot finish
    // during the call (keep it short)
    template <typename OnWait>
    Acquired acquire(uint64_t self, OnWait &&on_wait) {
        std::unique_lock<std::mutex> lock(mutex_);
        while (state_ == State::Compiling) {
            on_wait(owner_);
            cv_.wait(lock);
        }
        switch (state_) {
        case State::Ready:
            return { Status::Ready, value_ };
        case State::Failed:
            return { Status::Failed, T() };
        default:
            state_ = State::Compiling;
            owner_ = self;
            return { Status::Owner, T() };
        }
    }

    // The owner is done: publish the result and wake every waiter.
    void finish(const T &value) {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            value_ = value;
            state_ = State::Ready;
        }
        cv_.notify_all();
    }

    // The owner failed. permanent: this and every later acquire() reports Failed.
    // Otherwise the slot becomes empty again: one of the woken waiters becomes the next owner and retries.
    void fail(bool permanent) {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            state_ = permanent ? State::Failed : State::Empty;
            value_ = T();
        }
        cv_.notify_all();
    }

    // Non blocking: the value if the slot is ready.
    bool try_get(T &out) {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (state_ != State::Ready)
            return false;
        out = value_;
        return true;
    }

private:
    enum class State {
        Empty,
        Compiling,
        Ready,
        Failed
    };

    std::mutex mutex_;
    std::condition_variable cv_;
    State state_ = State::Empty;
    uint64_t owner_ = 0; // Compiling: the owner's `self`
    T value_ = T();
};

// The caller owns the gate (Status::Owner): make() is run and the gate is released whatever happens, or every waiter would block for
// good. A value that is false or an exception (handed to on_error) leaves the slot empty: the next one who needs it tries again.
template <typename T, typename Make, typename OnError>
T fill_gate(CompileGate<T> &gate, Make &&make, OnError &&on_error) {
    T value = T();
    try {
        value = make();
    } catch (const std::exception &e) {
        value = T();
        on_error(e);
    }
    if (value)
        gate.finish(value);
    else
        gate.fail(false);
    return value;
}

} // namespace renderer
