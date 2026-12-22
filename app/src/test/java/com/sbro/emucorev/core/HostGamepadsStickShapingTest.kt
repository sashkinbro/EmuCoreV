package com.sbro.emucorev.core

import android.view.KeyEvent
import com.sbro.emucorev.core.vita.HostGamepads
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class HostGamepadsStickShapingTest {
    private val epsilon = 1e-4f

    private fun shape(
        value: Float,
        deadzone: Float = 0f,
        sensitivity: Float = 1f,
        negativeDeadzone: Float = 0f,
        antiDeadzone: Float = 0f,
        curve: Float = 1f
    ): Float = HostGamepads.shapeStickAxis(value, deadzone, sensitivity, negativeDeadzone, antiDeadzone, curve)

    @Test fun linearResponseIsIdentityWithoutShaping() {
        assertEquals(0.5f, shape(0.5f), epsilon)
        assertEquals(-0.5f, shape(-0.5f), epsilon)
    }

    @Test fun innerDeadzoneZeroesCentreNoiseAndRenormalises() {
        assertEquals(0f, shape(0.1f, deadzone = 0.15f), epsilon)
        assertEquals(0.5f, shape(0.575f, deadzone = 0.15f), epsilon)
        assertEquals(-0.5f, shape(-0.575f, deadzone = 0.15f), epsilon)
    }

    @Test fun negativeDeadzoneActsAsGainAndIsClamped() {
        assertEquals(0.3571f, shape(0.25f, negativeDeadzone = 0.3f), epsilon)
        assertEquals(1f, shape(0.75f, negativeDeadzone = 0.3f), epsilon)
        assertEquals(shape(0.25f, negativeDeadzone = 0.3f), shape(0.25f, negativeDeadzone = 1f), epsilon)
        assertTrue(shape(0.11f, deadzone = 0.15f, negativeDeadzone = 0.3f) > 0f)
    }

    @Test fun antiDeadzoneLiftsTheFloorButNotTheCentre() {
        assertEquals(0.5294f, shape(0.2f, deadzone = 0.15f, antiDeadzone = 0.5f), epsilon)
        assertEquals(0f, shape(0.1f, deadzone = 0.15f, antiDeadzone = 0.5f), epsilon)
        assertEquals(0f, shape(0f, antiDeadzone = 0.5f), epsilon)
    }

    @Test fun curveShapesMidTilt() {
        assertEquals(0.25f, shape(0.5f, curve = 2f), epsilon)
        assertEquals(0.7071f, shape(0.5f, curve = 0.5f), epsilon)
    }

    @Test fun fullPipelineKeepsTheSign() {
        assertEquals(-0.5f, shape(-0.55f, deadzone = 0.1f, sensitivity = 1.5f, antiDeadzone = 0.2f, curve = 2f), epsilon)
    }

    @Test fun externalPadsComeFirstInStableOrder() {
        val external = setOf(7, 3)
        assertEquals(listOf(3, 7, 1, 5), HostGamepads.orderExternalFirst(listOf(1, 3, 5, 7)) { it in external })
        assertEquals(listOf(1, 5), HostGamepads.orderExternalFirst(listOf(1, 5)) { false })
    }

    @Test
    fun aKeyWithoutANameSentWithATriggerMeansTheTrigger() {
        val l2 = KeyEvent.KEYCODE_BUTTON_L2
        val r2 = KeyEvent.KEYCODE_BUTTON_R2
        fun captured(left: Float, right: Float, unnamed: Boolean) = HostGamepads.capturedTrigger(listOf(l2 to left, r2 to right), unnamed)
        assertNull(captured(0.3f, 0f, unnamed = false))
        assertEquals(l2, captured(0.7f, 0f, unnamed = false))
        assertEquals(l2, captured(0.05f, 0f, unnamed = true))
        assertEquals(r2, captured(0f, 0.05f, unnamed = true))
        assertNull(captured(0f, 0f, unnamed = true))
    }
}
