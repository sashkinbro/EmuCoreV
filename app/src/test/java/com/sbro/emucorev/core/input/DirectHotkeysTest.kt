// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.input

import android.view.KeyEvent
import android.view.MotionEvent
import com.sbro.emucorev.core.GamepadBindingRules
import com.sbro.emucorev.data.ControlPreferences
import com.sbro.emucorev.data.PadKeys
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [29], manifest = Config.NONE)
class DirectHotkeysTest {
    private val l2 = KeyEvent.KEYCODE_BUTTON_L2

    @Test fun aButtonRunsItsActionOncePerPress() {
        val hotkeys = DirectHotkeys()
        assertTrue(hotkeys.key(1, true))
        assertFalse(hotkeys.key(1, true))
        assertFalse(hotkeys.key(1, false))
        assertTrue(hotkeys.key(1, true))
    }

    @Test fun aTriggerThatIsAKeyAndAnAxisRunsItOnce() {
        val hotkeys = DirectHotkeys()
        assertTrue(hotkeys.key(l2, true))
        assertFalse(hotkeys.axis(l2, 0.9f))
        assertFalse(hotkeys.key(l2, false))
        assertFalse("still on its way up", hotkeys.axis(l2, 0.5f))
        assertFalse(hotkeys.axis(l2, 0f))
        assertTrue(hotkeys.axis(l2, 1f))
        assertFalse(hotkeys.key(l2, true))
    }

    @Test fun aCombinationWithSelectWinsOverTheButtonAlone() {
        val hotkeys = DirectHotkeys()
        assertTrue(hotkeys.keyOfPair(1, down = true, pair = true))
        assertTrue("Select let go first", hotkeys.keyOfPair(1, down = true, pair = false))
        assertTrue("the release belongs to it too", hotkeys.keyOfPair(1, down = false, pair = false))
        assertFalse(hotkeys.keyOfPair(1, down = true, pair = false))
        assertTrue(hotkeys.key(1, true))
        assertFalse("already down for its own action", hotkeys.keyOfPair(1, down = true, pair = true))
        assertFalse(hotkeys.keyOfPair(1, down = false, pair = true))

        assertTrue(hotkeys.axisOfPair(2, 1f, pair = true))
        assertTrue(hotkeys.axisOfPair(2, 0.5f, pair = false))
        assertFalse(hotkeys.axisOfPair(2, 0f, pair = true))
        assertFalse(hotkeys.axisOfPair(2, 1f, pair = false))
        assertTrue(hotkeys.axis(2, 1f))
        assertFalse(hotkeys.axisOfPair(2, 1f, pair = true))
    }

    @Test fun aTriggerThatShakesNearTheEdgeRunsItOnce() {
        val hotkeys = DirectHotkeys()
        assertEquals(1, listOf(0.6f, 0.7f, 0.6f, 0.7f, 0.5f, 0.7f, 0.2f).count { hotkeys.axis(l2, it) })
    }

    @Test fun everyButtonCanBeStoredAndIsNeverTakenForAPairWithSelect() {
        val codes = listOf(KeyEvent.KEYCODE_BUTTON_MODE, KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_16, l2, -(0x10000 or 316),
            GamepadBindingRules.axisCode(MotionEvent.AXIS_GENERIC_1)).filter(GamepadBindingRules::isBindingCode)
        assertTrue(codes.size >= 5)
        for (code in codes) {
            val value = ControlPreferences.hotkeyButton(code)!!
            assertFalse(value in ControlPreferences.HOTKEY_PARTNERS)
            assertEquals(code, ControlPreferences.hotkeyButtonCode(value))
            val stored = mapOf(ControlPreferences.HOTKEY_REAR_TOUCH to value, ControlPreferences.HOTKEY_PAUSE to PadKeys.SQUARE)
            assertEquals(stored, ControlPreferences.decodeHotkeys(ControlPreferences.encodeHotkeys(stored)))
        }
        for (partner in ControlPreferences.HOTKEY_PARTNERS) assertNull(ControlPreferences.hotkeyButtonCode(partner))
    }

    @Test fun aStickIsNotAButton() = assertNull(ControlPreferences.hotkeyButton(GamepadBindingRules.stickCode(0, true)))
}
