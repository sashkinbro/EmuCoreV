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

#include "jni_util.h"

#include <session/touch_commands.h>
#include <session/virtual_pad.h>

#include <jni.h>

extern "C" {

JNIEXPORT void JNICALL
ECV_NativeBridge_overlay_InputOverlay_attachController(JNIEnv *env, jobject thiz) {
    attach_overlay_virtual_controller();
}

JNIEXPORT jboolean JNICALL
ECV_NativeBridge_overlay_InputOverlay_isControllerAttached(JNIEnv *env, jobject thiz) {
    return overlay_virtual_controller_attached() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
ECV_NativeBridge_overlay_InputOverlay_detachController(JNIEnv *env, jobject thiz) {
    detach_overlay_virtual_controller();
}

JNIEXPORT void JNICALL
ECV_NativeBridge_overlay_InputOverlay_setAxis(JNIEnv *env, jobject thiz, jint axis, jshort value) {
    set_overlay_virtual_axis(axis, value);
}

JNIEXPORT void JNICALL
ECV_NativeBridge_overlay_InputOverlay_setButton(JNIEnv *env, jobject thiz, jint button, jboolean value) {
    set_overlay_virtual_button(button, value == JNI_TRUE);
}

JNIEXPORT void JNICALL
ECV_NativeBridge_overlay_InputOverlay_setTouchState(JNIEnv *env, jobject thiz, jint mode) {
    submit_touch_mode(static_cast<int>(mode));
}

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_input_RearTouchNative_setContact(JNIEnv *, jobject, jint slot, jboolean pressed, jfloat x, jfloat y) {
    submit_rear_touch_contact(static_cast<int>(slot), pressed == JNI_TRUE, x, y);
}

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_input_RearTouchNative_clearContacts(JNIEnv *, jobject) {
    submit_clear_touch_contacts();
}

} // extern "C"
