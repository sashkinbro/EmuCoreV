// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import kotlin.math.roundToInt

/**
 * Presentation frame-rate cap. It only drops frames from the displayed output; the guest keeps its
 * own pacing, so game speed never changes. [AUTO] (0) adds no limit of ours.
 *
 * The Vita display ticks at 60 Hz, so no more than 60 distinct frames per second exist and values
 * above [MAX] would have no effect. Stored values from older builds (0, 30, 45, 60) stay valid.
 */
object FrameLimit {
    const val AUTO = 0
    const val MIN = 10
    const val MAX = 60

    /** Slider positions: [MIN]..[MAX] are the limits, [MAX] + 1 (right end) is [AUTO]. */
    val sliderRange: ClosedFloatingPointRange<Float> = MIN.toFloat()..(MAX + 1).toFloat()
    const val SLIDER_STEPS: Int = MAX - MIN

    fun normalize(value: Int): Int = if (value <= AUTO) AUTO else value.coerceIn(MIN, MAX)

    fun toSlider(limit: Int): Float {
        val value = normalize(limit)
        return (if (value == AUTO) MAX + 1 else value).toFloat()
    }

    fun fromSlider(position: Float): Int {
        val value = position.roundToInt()
        return if (value > MAX) AUTO else value.coerceAtLeast(MIN)
    }
}
