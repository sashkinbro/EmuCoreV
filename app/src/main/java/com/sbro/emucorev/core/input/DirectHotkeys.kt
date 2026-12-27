// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.input

/**
 * Hotkeys on one button of the gamepad. A trigger may report itself twice, as a key and as an axis: the action runs once, when the
 * first of the two arrives. A button that goes down while Select is held and has a combination with it belongs to the combination
 * until it is let go.
 */
internal class DirectHotkeys {
    private val keys = HashSet<Int>()
    private val axes = HashSet<Int>()
    private val pairKeys = HashSet<Int>()
    private val pairAxes = HashSet<Int>()

    /** Whether a key belongs to the combination and not to its own action. [pair]: Select is held and has one with this button. */
    fun keyOfPair(code: Int, down: Boolean, pair: Boolean): Boolean {
        if (!down) return pairKeys.remove(code)
        if (pair && code !in keys) pairKeys.add(code)
        return code in pairKeys
    }

    /** The same for a button that comes in a motion event. */
    fun axisOfPair(code: Int, value: Float, pair: Boolean): Boolean {
        if (code in pairAxes && value <= 0.35f) pairAxes.remove(code)
        else if (pair && value > 0.65f && code !in axes) pairAxes.add(code)
        return code in pairAxes
    }

    /** A key went down or up; returns true when its action has to run now. */
    fun key(code: Int, down: Boolean): Boolean {
        if (!down) {
            keys.remove(code)
            return false
        }
        return keys.add(code) && code !in axes
    }

    /** How far the button of [code] is pressed according to a motion event; returns true when its action has to run now. */
    fun axis(code: Int, value: Float): Boolean {
        if (value <= if (code in axes) 0.35f else 0.65f) {
            axes.remove(code)
            return false
        }
        return axes.add(code) && code !in keys
    }
}
