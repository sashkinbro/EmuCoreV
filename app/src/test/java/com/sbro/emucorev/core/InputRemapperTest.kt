package com.sbro.emucorev.core

import com.sbro.emucorev.core.InputRemapper.PadState
import com.sbro.emucorev.data.InputRemapProfile
import com.sbro.emucorev.data.PadKeys
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class InputRemapperTest {
    private val noop: () -> Unit = {}
    private val pad = 0

    @Before fun setUp() = InputRemapper.resetForTest()

    @After fun tearDown() = InputRemapper.resetForTest()

    private fun map(raw: PadState, channel: Int = pad) = InputRemapper.map(channel, raw, noop)

    private fun buttons(vararg keys: Int) = PadState(buttons = keys.toSet())

    @Test fun defaultProfilePassesTheStateThrough() {
        val raw = PadState(buttons = setOf(PadKeys.CROSS), leftX = 0.3f, r2 = 0.7f)
        assertSame(raw, map(raw))
    }

    @Test fun swapConfirmExchangesCrossAndCircle() {
        InputRemapper.setProfile(InputRemapProfile(swapConfirm = true))
        assertEquals(setOf(PadKeys.CIRCLE), map(buttons(PadKeys.CROSS)).buttons)
        assertEquals(setOf(PadKeys.CROSS), map(buttons(PadKeys.CIRCLE)).buttons)
    }

    @Test fun swapShouldersMovesBumpersOntoTriggers() {
        InputRemapper.setProfile(InputRemapProfile(swapShoulders = true))
        val out = map(PadState(buttons = setOf(PadKeys.L1), r2 = 1f))
        assertEquals(1f, out.l2, 1e-4f)
        assertEquals(setOf(PadKeys.R1), out.buttons)
    }

    @Test fun swapSticksMovesAxesAndClicks() {
        InputRemapper.setProfile(InputRemapProfile(swapSticks = true))
        val out = map(PadState(buttons = setOf(PadKeys.L3), leftX = 0.6f, leftY = -0.4f))
        assertEquals(0.6f, out.rightX, 1e-4f)
        assertEquals(-0.4f, out.rightY, 1e-4f)
        assertEquals(0f, out.leftX, 1e-4f)
        assertEquals(setOf(PadKeys.R3), out.buttons)
    }

    @Test fun dpadDrivesTheLeftStickAtFullTilt() {
        InputRemapper.setProfile(InputRemapProfile(dpadAsLeftStick = true))
        val out = map(buttons(PadKeys.UP, PadKeys.RIGHT))
        assertEquals(-1f, out.leftY, 1e-4f)
        assertEquals(1f, out.leftX, 1e-4f)
        assertTrue(out.buttons.isEmpty())
    }

    @Test fun leftStickDrivesTheDpadPastHalfTilt() {
        InputRemapper.setProfile(InputRemapProfile(leftStickAsDpad = true))
        assertTrue(map(PadState(leftX = 0.3f)).buttons.isEmpty())
        val out = map(PadState(leftX = 0.8f))
        assertEquals(setOf(PadKeys.RIGHT), out.buttons)
        assertEquals("the stick no longer moves the game's stick", 0f, out.leftX, 1e-4f)
    }

    @Test fun explicitRemapWinsAndNoneDisables() {
        InputRemapper.setProfile(
            InputRemapProfile(swapConfirm = true, buttonRemap = mapOf(PadKeys.CROSS to PadKeys.SQUARE, PadKeys.START to PadKeys.NONE))
        )
        assertEquals(setOf(PadKeys.SQUARE), map(buttons(PadKeys.CROSS, PadKeys.START)).buttons)
    }

    @Test fun twoInputsOnOneTargetHoldItUntilBothRelease() {
        InputRemapper.setProfile(InputRemapProfile(buttonRemap = mapOf(PadKeys.R1 to PadKeys.L1)))
        assertEquals(setOf(PadKeys.L1), map(buttons(PadKeys.L1, PadKeys.R1)).buttons)
        assertEquals(setOf(PadKeys.L1), map(buttons(PadKeys.R1)).buttons)
        assertTrue(map(buttons()).buttons.isEmpty())
    }

    @Test fun toggleLatchesPerChannel() {
        InputRemapper.setProfile(InputRemapProfile(toggleKeys = setOf(PadKeys.CROSS)))
        assertEquals(setOf(PadKeys.CROSS), map(buttons(PadKeys.CROSS)).buttons)
        assertEquals("stays latched after release", setOf(PadKeys.CROSS), map(buttons()).buttons)
        assertTrue("another source is not latched", map(buttons(), channel = InputRemapper.CHANNEL_TOUCH).buttons.isEmpty())
        map(buttons(PadKeys.CROSS))
        assertTrue("second press unlatches", map(buttons()).buttons.isEmpty())
    }

    @Test fun turboDropsHeldKeysInTheOffPhase() {
        InputRemapper.setProfile(InputRemapProfile(turboKeys = setOf(PadKeys.SQUARE)))
        InputRemapper.setTurboPhaseForTest(true)
        assertEquals(setOf(PadKeys.SQUARE, PadKeys.CROSS), map(buttons(PadKeys.SQUARE, PadKeys.CROSS)).buttons)
        InputRemapper.setTurboPhaseForTest(false)
        assertEquals(setOf(PadKeys.CROSS), map(buttons(PadKeys.SQUARE, PadKeys.CROSS)).buttons)
    }

    @Test fun triggerDeadzoneAndDigitalTriggers() {
        InputRemapper.setProfile(InputRemapProfile(triggerDeadzonePercent = 20))
        assertEquals(0f, map(PadState(l2 = 0.15f)).l2, 1e-4f)
        assertEquals(0.5f, map(PadState(l2 = 0.6f)).l2, 1e-4f)
        InputRemapper.setProfile(InputRemapProfile(digitalTriggers = true))
        assertEquals(1f, map(PadState(r2 = 0.2f)).r2, 1e-4f)
    }

    @Test fun changingTheProfileAsksEverySourceToResend() {
        var refreshed = 0
        InputRemapper.map(pad, buttons(PadKeys.CROSS)) { refreshed++ }
        InputRemapper.setProfile(InputRemapProfile(swapConfirm = true))
        assertEquals(1, refreshed)
        InputRemapper.release(pad)
        InputRemapper.setProfile(InputRemapProfile())
        assertEquals("a released source is forgotten", 1, refreshed)
    }

    @Test fun keyMapDropsIdentityEntries() {
        val map = InputRemapper.buildKeyMap(InputRemapProfile(swapConfirm = true, buttonRemap = mapOf(PadKeys.CIRCLE to PadKeys.CIRCLE)))
        assertEquals(mapOf(PadKeys.CROSS to PadKeys.CIRCLE), map)
    }
}
