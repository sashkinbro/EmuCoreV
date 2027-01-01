// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.vita

import kotlin.math.abs
import kotlin.math.roundToInt

/**
 * Panel mode for a game session. The Vita refreshes at 60 Hz, so a guest frame is shown for an even
 * number of panel refreshes only when the panel runs at a multiple of 60 (60, 120, 180...). A 90 or
 * 144 Hz panel shows 60 fps content as 2,1,2,1 (or 3,2,3,2,2) refreshes: permanent judder.
 */
object GameDisplayModePolicy {
    data class Mode(val id: Int, val width: Int, val height: Int, val refreshRate: Float)

    private const val GUEST_HZ = 60f

    /** Allowed distance from an exact multiple; panels report 59.99 / 119.99 / 120.0001 style rates. */
    private const val TOLERANCE_HZ = 0.5f

    fun isMultipleOfGuestRate(refreshRate: Float): Boolean {
        val multiple = (refreshRate / GUEST_HZ).roundToInt()
        return multiple >= 1 && abs(refreshRate - multiple * GUEST_HZ) <= TOLERANCE_HZ
    }

    /**
     * The mode to request, or null when the panel has no mode the game fits. A current mode that is a multiple of
     * 60 Hz is requested as well: Android gives a game a view of the display in which the panel seems to run at the
     * rate of the game (frame rate override), a tablet at 144 Hz said "60 Hz", nothing was requested and every game
     * stuttered. Otherwise the lowest multiple of 60 Hz with the current resolution (least compositor and GPU power;
     * the emulator renders at the guest rate anyway). Without one the native side paces presentation instead.
     *
     * With frame generation a game at 60 fps needs a panel at 120 Hz or more, else there is no refresh to show the made frames in:
     * then the lowest such multiple, when the panel has one.
     */
    fun pick(current: Mode, supported: List<Mode>, frameGeneration: Boolean = false): Mode? {
        val fitting = supported.filter {
            it.width == current.width && it.height == current.height && isMultipleOfGuestRate(it.refreshRate)
        }
        if (frameGeneration) {
            val fast = fitting.filter { it.refreshRate >= 2 * GUEST_HZ - TOLERANCE_HZ }
            (fast.firstOrNull { it.id == current.id } ?: fast.minByOrNull { it.refreshRate })?.let { return it }
        }
        return fitting.firstOrNull { it.id == current.id } ?: fitting.minByOrNull { it.refreshRate }
    }
}
