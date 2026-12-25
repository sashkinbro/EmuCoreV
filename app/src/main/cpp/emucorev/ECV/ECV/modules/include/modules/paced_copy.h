// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

#pragma once

#include <util/copy_pace.h>

#include <cstring>
#include <thread>

// memcpy for a guest thread: a large copy reaches its end no earlier than on the console (util/copy_pace.h). The thread keeps
// its core while it waits, as a copying thread does there.
inline void paced_copy(void *destination, const void *source, const size_t size) {
    if (size < copy_pace::large) {
        std::memcpy(destination, source, size);
        return;
    }
    // every guest thread has its own host thread
    static thread_local copy_pace::CopyPace pace;
    pace.begin(copy_pace::Clock::now());
    for (size_t offset = 0; offset < size; offset += copy_pace::slice) {
        if (const auto wait = pace.before(offset, copy_pace::Clock::now()); wait.count() > 0)
            std::this_thread::sleep_for(wait);
        std::memmove(static_cast<char *>(destination) + offset, static_cast<const char *>(source) + offset, std::min<size_t>(copy_pace::slice, size - offset));
    }
}

// memmove the same way (the console needs as long for it). Data moved up over itself has to go from the end: at once, as before.
inline void paced_move(void *destination, const void *source, const size_t size) {
    const auto to = reinterpret_cast<uintptr_t>(destination), from = reinterpret_cast<uintptr_t>(source);
    if (to > from && to - from < size)
        std::memmove(destination, source, size);
    else
        paced_copy(destination, source, size);
}
