// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.vita.overlay

/**
 * Keeps the virtual controller stable while the Compose overlay recomposes.
 *
 * Re-attaching an already attached controller resets its native joystick state,
 * which can drop held buttons and briefly stall input.
 */
internal class ControllerAttachmentState {
    var isAttached: Boolean = false
        private set

    /**
     * The native session can drop the virtual controller behind our back (in-process
     * relaunch, e.g. the God of War Collection disc menu). Forgetting the cached
     * state lets the next synchronize() attach it again.
     */
    fun forgetAttachment() {
        isAttached = false
    }

    fun synchronize(
        shouldAttach: Boolean,
        attach: () -> Boolean,
        detach: () -> Unit
    ) {
        if (shouldAttach == isAttached) return
        if (shouldAttach) {
            isAttached = attach()
        } else {
            detach()
            isAttached = false
        }
    }
}
