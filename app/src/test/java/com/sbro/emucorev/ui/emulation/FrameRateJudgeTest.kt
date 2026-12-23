// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

package com.sbro.emucorev.ui.emulation

import org.junit.Assert.assertEquals
import org.junit.Test

class FrameRateJudgeTest {
    private fun run(vararg fps: Int): FrameRateLevel {
        val judge = FrameRateJudge()
        fps.forEach { judge.update(it) }
        return judge.level
    }

    @Test
    fun aSteadyThirtyIsFullSpeed() {
        assertEquals(FrameRateLevel.FULL, run(30, 30, 29, 30, 30))
        assertEquals(FrameRateLevel.FULL, run(20, 20, 20, 20))
    }

    @Test
    fun aThirtyFrameGameThatSlowsDownIsReported() {
        assertEquals(FrameRateLevel.REDUCED, run(30, 30, 30, 30, 27))
        assertEquals(FrameRateLevel.LOW, run(30, 30, 30, 30, 22))
        assertEquals(FrameRateLevel.LOW, run(30, 30, 30, 30, 20, 20, 20, 20, 20))
    }

    @Test
    fun aSixtyFrameGameIsMeasuredAgainstSixty() {
        assertEquals(FrameRateLevel.FULL, run(60, 59, 58))
        assertEquals(FrameRateLevel.REDUCED, run(60, 57))
        assertEquals(FrameRateLevel.LOW, run(60, 45, 41, 38, 44))
        // a slow menu first: going above thirty takes the guess back
        assertEquals(FrameRateLevel.LOW, run(30, 30, 30, 30, 45))
    }

    @Test
    fun oneFrameOfWaverDoesNotSwitchTheLevel() {
        val judge = FrameRateJudge()
        listOf(60, 57).forEach(judge::update)
        assertEquals(FrameRateLevel.REDUCED, judge.update(58))
        assertEquals(FrameRateLevel.FULL, judge.update(59))
    }

    @Test
    fun noRateKeepsTheLevel() {
        val judge = FrameRateJudge()
        judge.update(40)
        assertEquals(FrameRateLevel.LOW, judge.update(null))
    }
}
