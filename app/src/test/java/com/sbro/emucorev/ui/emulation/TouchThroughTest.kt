// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

package com.sbro.emucorev.ui.emulation

import com.sbro.emucorev.core.vita.HostBridge.FINGER_DOWN
import com.sbro.emucorev.core.vita.HostBridge.FINGER_MOTION
import com.sbro.emucorev.core.vita.HostBridge.FINGER_UP
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class TouchThroughTest {
    private val sent = mutableListOf<Triple<Int, Long, Pair<Float, Float>>>()
    private val through = TouchThrough { type, finger, x, y -> sent += Triple(type, finger, x to y) }
    private fun types() = sent.map { it.first }

    @Test fun aPressReachesTheGameWhereTheFingerIs() {
        through.down(0, 10, 0.8f, 0.7f)
        through.move(0, 0.8f, 0.7f) // no movement, nothing to tell
        through.move(0, 0.9f, 1.4f)
        through.up(0)
        assertEquals(listOf(FINGER_DOWN, FINGER_MOTION, FINGER_UP), types())
        assertEquals(0.8f to 0.7f, sent[0].third)
        assertEquals(0.9f to 1f, sent[1].third)
        assertEquals(1, sent.map { it.second }.distinct().size)
    }

    @Test fun aFingerSeenByTwoControlsIsOneFinger() {
        through.down(3, 10, 0.5f, 0.5f)
        through.down(3, 10, 0.5f, 0.5f)
        through.up(3)
        through.up(3)
        assertEquals(listOf(FINGER_DOWN, FINGER_UP), types())
    }

    @Test fun aLostReleaseDoesNotLeaveTheScreenPressed() {
        through.down(1, 10, 0.5f, 0.5f)
        through.down(1, 90, 0.6f, 0.5f)
        assertEquals(listOf(FINGER_DOWN, FINGER_UP, FINGER_DOWN), types())
    }

    @Test fun fingersNobodyPressedSayNothing() {
        through.move(5, 0.5f, 0.5f)
        through.up(5)
        through.down(5, 10, Float.NaN, 0.5f)
        through.down(5, 10, -0.1f, 0.5f)
        assertTrue(sent.isEmpty())
    }

    @Test fun whenTheButtonsGoAwayEveryFingerIsReleased() {
        through.down(0, 10, 0.1f, 0.5f)
        through.down(1, 11, 0.9f, 0.5f)
        through.releaseAll()
        through.releaseAll()
        assertEquals(listOf(FINGER_DOWN, FINGER_DOWN, FINGER_UP, FINGER_UP), types())
        assertTrue(sent.all { it.second >= 1000 }) // never one of the fingers of the surface
    }
}
