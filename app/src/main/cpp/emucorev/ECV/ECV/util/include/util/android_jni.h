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

#ifdef __ANDROID__

#include <android/asset_manager.h>
#include <jni.h>

// JNI access for native threads: the JavaVM and the Android context the shell registered.
namespace ecv::android_jni {

// Registers the context native callbacks resolve (an Activity while a session runs, the Application otherwise).
void set_context(JNIEnv *env, jobject context);

// The calling thread's JNIEnv, attaching it to the VM when needed (detached again at thread exit).
// Null until a context was registered.
JNIEnv *env();

// The asset manager of the registered context (valid while a context is registered); null when none.
AAssetManager *asset_manager();

// A new local reference to the registered context (release with DeleteLocalRef); null when none.
jobject context();

// A shell class by its dotted name (global reference, cached). The shell's classes are not visible to FindClass on a
// native thread: they are resolved through the context's class loader. Null when the class cannot be loaded.
jclass app_class(JNIEnv *env, const char *dotted_name);

// Shows a long Android toast (posted to the UI thread by the shell).
void show_toast(const char *message);

} // namespace ecv::android_jni

#endif
