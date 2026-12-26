// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
package com.sbro.emucorev.core.vita

/**
 * When a game that wants the microphone or the camera makes Android ask the user.
 *
 * The prompt is shown at most once per session: a denied, closed or "don't ask again" answer holds until the next
 * session. The prompt itself pauses the game, and games open the device again when they go on, so without this rule
 * a closed prompt comes back at once and the game cannot be played.
 */
class CapturePermissionGate(private val requestCode: Int) {
    private var requested = false

    /** True exactly once, and only while the permission is missing. */
    @Synchronized
    fun shouldRequest(granted: Boolean): Boolean {
        if (granted || requested) return false
        requested = true
        return true
    }

    /** True when the native side should re-open the capture device for this result. */
    fun shouldReopenCapture(requestCode: Int, granted: Boolean): Boolean =
        requestCode == this.requestCode && granted

    companion object {
        const val MICROPHONE = 0x4D1C
        const val CAMERA = 0x4D1D
    }
}
