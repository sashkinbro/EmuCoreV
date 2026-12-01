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

#include <jni.h>

#include <string>

std::string jstring_to_string(JNIEnv *env, jstring str);

// Connects the pad rumble and the phone vibrator of the core to the shell (idempotent).
void install_host_outputs();

class ScopedJniCallback {
public:
    ScopedJniCallback(JNIEnv *env, jobject callback_obj, const char *method_name, const char *method_sig);
    ~ScopedJniCallback();

    void call_progress(int percent, const char *status) const;

private:
    JNIEnv *env_ = nullptr;
    JavaVM *java_vm_ = nullptr;
    jobject callback_ = nullptr;
    jmethodID method_ = nullptr;
};
