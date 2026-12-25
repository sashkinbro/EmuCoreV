// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

#pragma once

// The rules of a reader-writer lock, measured on a real console:
//  - The readers have no names: the lock counts them, and any thread may give a read back.
//  - A new reader waits while a thread waits for writing, also a reader that already reads.
//  - A reader that asks for writing waits like everybody else (it waits for itself, too).
//  - The writer has the lock for itself; its own reading is an error and never waits. Writing again needs the recursive attribute.
//  - A read is given back only while the lock is read, a write only by the thread that writes.
//  - The write of a thread that ends is given back, its reads are not.
//  - Waiting threads are served in the order of their queue; a writer that has to wait holds back everybody behind it.

enum class RWLockState {
    Unlocked,
    ReadLocked,
    WriteLocked,
};

enum class RWLockAnswer {
    Done,
    Wait, // the thread has to wait (a try fails)
    WriteAgain, // the writer writes again without the recursive attribute
    ReadInWrite, // the writer asks for reading
    ReadBackInWrite, // a read is given back while the lock is written
    NoReader, // a read is given back that nobody has
    NotTheWriter, // a write is given back by another thread
};

template <typename Thread>
struct RWLockCore {
    int readers = 0;
    int writes = 0; // how many times the writer has it
    Thread writer{};

    RWLockState state() const {
        return writes > 0 ? RWLockState::WriteLocked : readers > 0 ? RWLockState::ReadLocked
                                                                   : RWLockState::Unlocked;
    }

    RWLockAnswer lock_as(const Thread &thread, bool is_write, bool recursive_attr, bool writer_waits) {
        if (writes > 0 && writer == thread) {
            if (!is_write)
                return RWLockAnswer::ReadInWrite;
            if (!recursive_attr)
                return RWLockAnswer::WriteAgain;
            ++writes;
            return RWLockAnswer::Done;
        }
        if (writes > 0 || (is_write ? readers > 0 : writer_waits))
            return RWLockAnswer::Wait;
        take(thread, is_write);
        return RWLockAnswer::Done;
    }

    RWLockAnswer unlock_as(const Thread &thread, bool is_write) {
        if (is_write) {
            if (writes == 0 || !(writer == thread))
                return RWLockAnswer::NotTheWriter;
            if (--writes == 0)
                writer = Thread{};
            return RWLockAnswer::Done;
        }
        if (writes > 0)
            return RWLockAnswer::ReadBackInWrite;
        if (readers == 0)
            return RWLockAnswer::NoReader;
        --readers;
        return RWLockAnswer::Done;
    }

    void take(const Thread &thread, bool is_write) {
        if (is_write) {
            writer = thread;
            writes = 1;
        } else {
            ++readers;
        }
    }

    void reset() {
        readers = writes = 0;
        writer = Thread{};
    }

    // One pass over the queue in its order: serve() for each waiting thread, wake the ones it accepts (they have the lock then).
    struct Pass {
        bool blocked = false;
    };
    bool serve(Pass &pass, const Thread &thread, bool is_write) {
        if (pass.blocked)
            return false;
        if (writes > 0 || (is_write && readers > 0)) {
            pass.blocked = true;
            return false;
        }
        take(thread, is_write);
        pass.blocked = is_write;
        return true;
    }
};

// The save state keeps a list of (thread, count) for a lock: the writer with its count in the upper half, or the readers. Older
// states name the readers one by one, and a writer may have reads of its own there.
constexpr int rwlock_saved_writes(int writes) {
    return writes << 16;
}
constexpr int rwlock_loaded_writes(int saved, RWLockState saved_state) {
    return (saved >> 16) != 0 ? saved >> 16 : saved_state == RWLockState::WriteLocked ? saved
                                                                                      : 0;
}
