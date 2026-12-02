package com.sbro.emucorev.core

import org.junit.Assert.assertEquals
import org.junit.Test

class FrameLimitTest {
    @Test
    fun legacyStoredValuesAreKept() {
        listOf(0, 30, 45, 60).forEach { value ->
            assertEquals(value, FrameLimit.normalize(value))
        }
    }

    @Test
    fun anyValueInRangeIsAccepted() {
        for (value in FrameLimit.MIN..FrameLimit.MAX) {
            assertEquals(value, FrameLimit.normalize(value))
        }
    }

    @Test
    fun outOfRangeValuesAreClamped() {
        assertEquals(FrameLimit.AUTO, FrameLimit.normalize(-5))
        assertEquals(FrameLimit.MIN, FrameLimit.normalize(1))
        assertEquals(FrameLimit.MIN, FrameLimit.normalize(9))
        assertEquals(FrameLimit.MAX, FrameLimit.normalize(120))
    }

    @Test
    fun sliderRoundTripsEveryLimitAndAutoIsTheRightEnd() {
        for (value in FrameLimit.MIN..FrameLimit.MAX) {
            assertEquals(value, FrameLimit.fromSlider(FrameLimit.toSlider(value)))
        }
        assertEquals(FrameLimit.sliderRange.endInclusive, FrameLimit.toSlider(FrameLimit.AUTO))
        assertEquals(FrameLimit.AUTO, FrameLimit.fromSlider(FrameLimit.sliderRange.endInclusive))
        assertEquals(FrameLimit.MIN, FrameLimit.fromSlider(FrameLimit.sliderRange.start))
        // one step per integer position: MIN..MAX+1 has MAX+1-MIN intervals, steps = intervals - 1
        assertEquals(FrameLimit.MAX + 1 - FrameLimit.MIN - 1, FrameLimit.SLIDER_STEPS)
    }
}
