// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import androidx.compose.runtime.staticCompositionLocalOf
import com.sbro.emucorev.data.ControlFeelOverride
import com.sbro.emucorev.data.ControlPreferences
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sin

/** How the on-screen sticks respond: where they appear, their dead zone, curve and 8-way snapping. */
data class TouchStickFeel(
    val floatingLeft: Boolean = false,
    val floatingRight: Boolean = false,
    val deadzonePercent: Int = ControlPreferences.DEFAULT_TOUCH_STICK_DEADZONE,
    val response: Int = ControlPreferences.TOUCH_STICK_RESPONSE_LINEAR,
    val snap8: Boolean = false
) {
    val deadzone: Float get() = deadzonePercent.coerceIn(0, ControlPreferences.MAX_TOUCH_STICK_DEADZONE) / 100f

    /** Applies the response curve and 8-way snapping to a stick vector in [-1, 1]. */
    fun shape(x: Float, y: Float): Pair<Float, Float> {
        val magnitude = hypot(x, y).coerceAtMost(1f)
        if (magnitude <= 0f) return 0f to 0f
        val curved = when (response) {
            ControlPreferences.TOUCH_STICK_RESPONSE_PRECISE -> magnitude.pow(2f)
            ControlPreferences.TOUCH_STICK_RESPONSE_FAST -> magnitude.pow(0.6f)
            else -> magnitude
        }
        var angle = atan2(y, x)
        if (snap8) {
            val step = (Math.PI / 4).toFloat()
            angle = (angle / step).roundToInt() * step
        }
        return (cos(angle) * curved) to (sin(angle) * curved)
    }

    val isIdentity: Boolean get() = response == ControlPreferences.TOUCH_STICK_RESPONSE_LINEAR && !snap8

    companion object {
        fun from(feel: ControlFeelOverride) = TouchStickFeel(
            floatingLeft = feel.floatingLeft,
            floatingRight = feel.floatingRight,
            deadzonePercent = feel.deadzonePercent,
            response = feel.response,
            snap8 = feel.snap8
        )
    }
}

val LocalTouchStickFeel = staticCompositionLocalOf { TouchStickFeel() }
