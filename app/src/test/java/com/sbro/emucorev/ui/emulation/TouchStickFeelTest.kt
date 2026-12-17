package com.sbro.emucorev.ui.emulation

import com.sbro.emucorev.data.ControlPreferences
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.hypot

class TouchStickFeelTest {
    private fun magnitude(v: Pair<Float, Float>) = hypot(v.first, v.second)

    @Test fun linearKeepsTheVector() {
        val feel = TouchStickFeel()
        assertTrue(feel.isIdentity)
        val (x, y) = feel.shape(0.3f, -0.4f)
        assertEquals(0.3f, x, 1e-4f)
        assertEquals(-0.4f, y, 1e-4f)
    }

    @Test fun zeroStaysZeroAndMagnitudeIsClamped() {
        assertEquals(0f to 0f, TouchStickFeel(snap8 = true).shape(0f, 0f))
        assertEquals(1f, magnitude(TouchStickFeel().shape(2f, 2f)), 1e-4f)
    }

    @Test fun preciseSoftensAndFastBoostsMidTilt() {
        val precise = TouchStickFeel(response = ControlPreferences.TOUCH_STICK_RESPONSE_PRECISE)
        val fast = TouchStickFeel(response = ControlPreferences.TOUCH_STICK_RESPONSE_FAST)
        assertEquals(0.25f, magnitude(precise.shape(0.5f, 0f)), 1e-4f)
        assertEquals(0.6598f, magnitude(fast.shape(0.5f, 0f)), 1e-3f)
        assertEquals(1f, magnitude(precise.shape(1f, 0f)), 1e-4f)
        assertFalse(precise.isIdentity)
    }

    @Test fun snap8RoundsToTheNearestDirectionKeepingTilt() {
        val feel = TouchStickFeel(snap8 = true)
        val near = feel.shape(0.8f, 0.1f)
        assertEquals(0f, near.second, 1e-4f)
        assertEquals(hypot(0.8f, 0.1f), near.first, 1e-4f)
        val diagonal = feel.shape(0.5f, 0.35f)
        assertEquals(diagonal.first, diagonal.second, 1e-4f)
    }

    @Test fun deadzoneIsClampedPercent() {
        assertEquals(0.12f, TouchStickFeel().deadzone, 1e-4f)
        assertEquals(ControlPreferences.MAX_TOUCH_STICK_DEADZONE / 100f, TouchStickFeel(deadzonePercent = 999).deadzone, 1e-4f)
        assertEquals(0f, TouchStickFeel(deadzonePercent = -5).deadzone, 1e-4f)
    }
}
