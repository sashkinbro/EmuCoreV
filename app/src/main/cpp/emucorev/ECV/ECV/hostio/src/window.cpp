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

#ifdef __ANDROID__
#include <android/native_window.h>
#include <android/native_window_jni.h>
#endif

namespace hostio {

namespace {

std::mutex window_mutex;
// Surfaces the shell created and not yet destroyed. A finished game activity can report its destruction after the next one
// reported its creation (the process hosts one at a time, but the callbacks are not ordered across activities): a single flag
// would then say "no surface" for the whole next session.
int live_surfaces = 0;
std::shared_ptr<void> window;
std::atomic<int> width{ 0 };
std::atomic<int> height{ 0 };

} // namespace

void window_created([[maybe_unused]] void *jni_env, [[maybe_unused]] void *jni_surface) {
    const std::lock_guard lock(window_mutex);
    ++live_surfaces;
#ifdef __ANDROID__
    ANativeWindow *native = ANativeWindow_fromSurface(static_cast<JNIEnv *>(jni_env), static_cast<jobject>(jni_surface));
    if (native)
        window = std::shared_ptr<void>(native, [](void *w) { ANativeWindow_release(static_cast<ANativeWindow *>(w)); });
#endif
}

void window_resized(int w, int h) {
    width.store(w, std::memory_order_release);
    height.store(h, std::memory_order_release);
}

void window_destroyed() {
    const std::lock_guard lock(window_mutex);
    if (live_surfaces > 0)
        --live_surfaces;
    if (live_surfaces == 0) {
        window.reset();
        width.store(0, std::memory_order_release);
        height.store(0, std::memory_order_release);
    }
}

bool window_present() {
    const std::lock_guard lock(window_mutex);
    return live_surfaces > 0;
}

// The shell reports the size after the surface; a report that got lost must not leave the picture without a window to go to.
static int size_of([[maybe_unused]] const std::atomic<int> &reported, [[maybe_unused]] const bool wide) {
    const int known = reported.load(std::memory_order_acquire);
#ifdef __ANDROID__
    if (known <= 0) {
        const std::lock_guard lock(window_mutex);
        if (window && live_surfaces > 0) {
            auto *native = static_cast<ANativeWindow *>(window.get());
            return std::max(wide ? ANativeWindow_getWidth(native) : ANativeWindow_getHeight(native), 0);
        }
    }
#endif
    return known;
}

int window_width() {
    return size_of(width, true);
}

int window_height() {
    return size_of(height, false);
}

std::shared_ptr<void> window_acquire() {
    const std::lock_guard lock(window_mutex);
    return window;
}

} // namespace hostio
