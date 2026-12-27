// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.vita

import android.view.Surface

/**
 * The shell's side of the native core: what the Android UI saw (surface, gamepads, fingers, text) goes in, the
 * session's run loop comes out. The native functions are in native_host.cpp / main_android.cpp; the two callbacks at
 * the end are called by the core on its own threads (keep their signatures in sync with native_host.cpp).
 */
object HostBridge {
    /** Runs one session on the calling thread; returns when it ended. args: e.g. {"-r", "PCSE00000"}. */
    @JvmStatic external fun runMain(args: Array<String>): Int

    /** Debug builds: the front camera probe the lab runs instead of a session. */
    @JvmStatic external fun runFrontCameraProbe(): Int

    /** How many sessions this process started. */
    @JvmStatic external fun sessionRunCount(): Int

    /** Asks the running session to end (also a session that has not started its loop yet). */
    @JvmStatic external fun requestQuit(): Boolean

    /** The app went to the background (true) or came back; the audio output follows. */
    @JvmStatic external fun setBackground(background: Boolean)

    @JvmStatic external fun updateBattery(present: Boolean, plugged: Int, status: Int, level: Int, scale: Int)

    @JvmStatic external fun surfaceCreated(surface: Surface)
    @JvmStatic external fun surfaceChanged(width: Int, height: Int)
    @JvmStatic external fun surfaceDestroyed()

    /** Pictures the running game has handed over; negative without a game or while a system dialog covers it. */
    @JvmStatic external fun gamePictures(): Long

    /** The core makes its swapchain on a new Vulkan surface. */
    @JvmStatic external fun replaceSurface()

    /** The next launch ignores the picture settings of the user; asked before every launch. */
    @JvmStatic external fun standardPicture(wanted: Boolean)

    @JvmStatic external fun padAdded(id: Int, name: String, canRumble: Boolean, dualshock: Boolean)
    @JvmStatic external fun padRemoved(id: Int)
    @JvmStatic external fun padPort(id: Int): Int
    @JvmStatic external fun padButton(id: Int, button: Int, down: Boolean)
    @JvmStatic external fun padAxis(id: Int, axis: Int, value: Int)

    const val FINGER_DOWN = 1
    const val FINGER_UP = 2
    const val FINGER_MOTION = 3
    const val FINGER_CANCELED = 4

    /** A finger on the screen, normalised to 0..1. */
    @JvmStatic external fun finger(type: Int, touchId: Long, fingerId: Long, x: Float, y: Float, pressure: Float)

    /** A key that edits the guest's text field (an Android key code). */
    @JvmStatic external fun imeKey(keyCode: Int)

    /** Text the keyboard committed / is composing. */
    @JvmStatic external fun imeText(text: String)
    @JvmStatic external fun imeEditing(text: String)

    @JvmStatic
    @Suppress("unused") // called by the core
    fun rumble(deviceId: Int, low: Float, high: Float, lengthMs: Int) = HostGamepads.rumble(deviceId, low, high, lengthMs)

    @JvmStatic
    @Suppress("unused") // called by the core
    fun vibratePhone(strength: Float, lengthMs: Int) = HostGamepads.vibratePhone(strength, lengthMs)
}
