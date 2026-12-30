package com.sbro.emucorev.core

import android.view.KeyEvent
import com.sbro.emucorev.core.vita.HostGamepads
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin

class HostGamepadsStickShapingTest {
    private val epsilon = 1e-4f

    private fun shape(
        value: Float,
        deadzone: Float = 0f,
        sensitivity: Float = 1f,
        negativeDeadzone: Float = 0f,
        antiDeadzone: Float = 0f,
        curve: Float = 1f
    ): Float {
        // A straight tilt answers the same in all four directions.
        val (x, none) = HostGamepads.shapeStick(value, 0f, deadzone, sensitivity, negativeDeadzone, antiDeadzone, curve)
        val (zero, y) = HostGamepads.shapeStick(0f, value, deadzone, sensitivity, negativeDeadzone, antiDeadzone, curve)
        assertEquals(0f, none, 0f)
        assertEquals(0f, zero, 0f)
        assertEquals(x, y, 0f)
        return x
    }

    /** Ys and Persona 4 walk instead of running when a full diagonal tilt arrives weaker than a straight one. */
    @Test fun fullTiltIsFullInEveryDirection() {
        for (deadzone in listOf(0f, 0.15f, 0.3f, 0.45f)) for (degrees in 0 until 360 step 5) {
            val angle = Math.toRadians(degrees.toDouble())
            val inX = cos(angle).toFloat()
            val inY = sin(angle).toFloat()
            val (x, y) = HostGamepads.shapeStick(inX, inY, deadzone, 1f)
            assertEquals("deadzone $deadzone, $degrees degrees", inX, x, epsilon)
            assertEquals("deadzone $deadzone, $degrees degrees", inY, y, epsilon)
        }
    }

    /** Persona 4 walked with a pad that tilts to 95 % on the diagonals. */
    @Test fun aPadThatStopsShortOfFullTiltStillReachesIt() {
        for (reach in listOf(0.94f, 0.95f, 0.98f)) for (degrees in 0 until 360 step 5) {
            val angle = Math.toRadians(degrees.toDouble())
            val (x, y) = HostGamepads.shapeStick((reach * cos(angle)).toFloat(), (reach * sin(angle)).toFloat(), 0.15f, 1f)
            assertEquals("reach $reach, $degrees degrees", 1f, hypot(x, y), epsilon)
        }
    }

    @Test fun theOuterEdgeHasNoStepAndLeavesTheRestAlone() {
        assertEquals(0.8f, shape(0.8f), epsilon)
        var last = 0f
        for (step in 0..1000) {
            val out = shape(step / 1000f)
            assertTrue("step $step", out > last - epsilon && out - last < 0.0025f)
            last = out
        }
        assertEquals(1f, last, epsilon)
    }

    @Test fun halfTiltIsEquallyStrongInEveryDirection() {
        for (degrees in 0 until 360 step 5) {
            val angle = Math.toRadians(degrees.toDouble())
            val (x, y) = HostGamepads.shapeStick((0.575 * cos(angle)).toFloat(), (0.575 * sin(angle)).toFloat(), 0.15f, 1f)
            assertEquals("$degrees degrees", 0.5f, hypot(x, y), epsilon)
        }
    }

    @Test fun cornersBeyondTheCircleStayFull() {
        assertEquals(1f to -1f, HostGamepads.shapeStick(1f, -1f, 0.15f, 1f))
        assertEquals(0f to 0f, HostGamepads.shapeStick(0.1f, -0.1f, 0.15f, 1f))
    }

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
