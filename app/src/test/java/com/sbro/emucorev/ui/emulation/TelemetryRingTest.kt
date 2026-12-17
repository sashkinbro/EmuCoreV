package com.sbro.emucorev.ui.emulation

import org.junit.Assert.assertEquals
import org.junit.Test

class TelemetryRingTest {
    @Test
    fun keepsInsertionOrderBeforeFull() {
        val ring = TelemetryRing(4)
        ring.add(10f)
        ring.add(20f)
        assertEquals(2, ring.size)
        assertEquals(10f, ring[0], 0f)
        assertEquals(20f, ring[1], 0f)
        assertEquals(15f, ring.average(), 0.0001f)
        assertEquals(20f, ring.max(), 0f)
    }

    @Test
    fun dropsOldestOnceFull() {
        val ring = TelemetryRing(3)
        listOf(1f, 2f, 3f, 4f, 5f).forEach(ring::add)
        assertEquals(3, ring.size)
        assertEquals(3f, ring[0], 0f)
        assertEquals(4f, ring[1], 0f)
        assertEquals(5f, ring[2], 0f)
        assertEquals(4f, ring.average(), 0.0001f)
        assertEquals(5f, ring.max(), 0f)
    }

    @Test
    fun emptyRingReportsZero() {
        val ring = TelemetryRing(5)
        assertEquals(0f, ring.average(), 0f)
        assertEquals(0f, ring.max(), 0f)
    }
}
