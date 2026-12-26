// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team

package com.sbro.emucorev.ui.emulation

import kotlin.math.abs

/** How far a game is from its own full rate, for the color of the FPS counter. */
internal enum class FrameRateLevel { LOW, REDUCED, FULL }

/**
 * Judges the frame rate against the rate the game itself runs at: many Vita games are made for 30 frames, and a
 * steady 30 is their full speed. The rate is taken for 60 until the game holds one of the lower ones; going clearly
 * above it takes that back. What counts is the frames lost per second, not a percentage: one lost frame is no warning.
 */
internal class FrameRateJudge {
    private var target = FULL_RATE
    private var held = 0
    private var heldRate = 0
    var level = FrameRateLevel.FULL
        private set

    fun update(fps: Int?): FrameRateLevel {
        if (fps == null || fps <= 0) return level
        if (fps > target + RATE_TOLERANCE) target = FULL_RATE
        val near = LOWER_RATES.firstOrNull { abs(fps - it) <= 1 } ?: 0
        held = if (near != 0 && near == heldRate) held + 1 else if (near != 0) 1 else 0
        heldRate = near
        if (held >= STEADY_SAMPLES && near > 0 && target == FULL_RATE) target = near

        val lost = target - fps
        // Leaving a level takes one frame more than entering it, the rate always wavers by about one.
        fun from(limit: Int, held: Boolean) = if (held) limit - 1 else limit
        level = when {
            lost >= from(LOW_FROM_LOST, level == FrameRateLevel.LOW) -> FrameRateLevel.LOW
            lost >= from(REDUCED_FROM_LOST, level != FrameRateLevel.FULL) -> FrameRateLevel.REDUCED
            else -> FrameRateLevel.FULL
        }
        return level
    }

    private companion object {
        const val FULL_RATE = 60
        val LOWER_RATES = intArrayOf(30, 20)
        const val RATE_TOLERANCE = 3
        const val STEADY_SAMPLES = 4 // one sample a second
        const val REDUCED_FROM_LOST = 3
        const val LOW_FROM_LOST = 5
    }
}
