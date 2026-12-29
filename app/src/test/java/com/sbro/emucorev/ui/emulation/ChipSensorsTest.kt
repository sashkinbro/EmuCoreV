// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ChipSensorsTest {
    @Test
    fun knowsTheSensorsOfTheChip() {
        listOf("cpu-0-2-1", "cpullc-1-0", "cpuss-3", "mtktscpu", "big").forEach { assertTrue(it, ChipSensors.isCpu(it)) }
        listOf("cpu-hw-trip-0", "camera-0", "battery", "gpuss-1", "pm8550_tz").forEach { assertFalse(it, ChipSensors.isCpu(it)) }
        listOf("gpu", "gpuss-7", "mtktsgpu").forEach { assertTrue(it, ChipSensors.isGpu(it)) }
        assertFalse(ChipSensors.isGpu("cpu-0"))
    }

    @Test
    fun readsEveryWayOfWritingDegrees() {
        assertEquals(37, ChipSensors.degrees("37000"))
        assertEquals(37, ChipSensors.degrees("370\n"))
        assertEquals(37, ChipSensors.degrees("37"))
        listOf("-273000", "0", "", "none", null).forEach { assertNull(it, ChipSensors.degrees(it)) }
    }

    @Test
    fun takesTheCaseBeforeTheBoard() {
        assertEquals(listOf(1, 2), ChipSensors.caseSensors(listOf("xo-therm", "shell_front", "shell_back", "quiet-therm")))
        assertEquals(listOf(1), ChipSensors.caseSensors(listOf("xo-therm", "quiet-therm", "battery")))
        assertTrue(ChipSensors.caseSensors(listOf("cpu-0", "camera-therm")).isEmpty())
    }

    @Test
    fun fillsTheLowerRowOfBadges() {
        assertEquals(listOf(4), badgeRows(listOf(100, 90, 90, 90), 6, 400))
        assertEquals(listOf(2, 2), badgeRows(listOf(100, 90, 90, 90), 6, 300))
        assertEquals(listOf(1, 2), badgeRows(listOf(100, 90, 90), 6, 200))
        assertEquals(listOf(1, 1), badgeRows(listOf(100, 90), 6, 150))
        assertEquals(listOf(1, 1, 1), badgeRows(listOf(100, 90, 90), 6, 80))
        assertTrue(badgeRows(emptyList(), 6, 100).isEmpty())
    }
}
