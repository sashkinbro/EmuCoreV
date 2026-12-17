package com.sbro.emucorev.ui.emulation

import com.sbro.emucorev.data.ControlPreferences
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class GameMenuEdgeHandleTest {
    @Test fun opensOnlyPastTheThreshold() {
        assertFalse(gameMenuHandleShouldOpen(pulledPx = 99f, openDistancePx = 100f))
        assertTrue(gameMenuHandleShouldOpen(pulledPx = 100f, openDistancePx = 100f))
        assertFalse(gameMenuHandleShouldOpen(pulledPx = 500f, openDistancePx = 0f))
    }

    @Test fun dragMovesTheCentreAndKeepsTheHandleOnScreen() {
        assertEquals(0.6f, gameMenuHandlePositionAfterDrag(0.5f, 100f, 1000f, 200f), 1e-4f)
        assertEquals(0.1f, gameMenuHandlePositionAfterDrag(0.2f, -5000f, 1000f, 200f), 1e-4f)
        assertEquals(0.9f, gameMenuHandlePositionAfterDrag(0.8f, 5000f, 1000f, 200f), 1e-4f)
        assertEquals(0.5f, gameMenuHandlePositionAfterDrag(0.1f, 30f, 100f, 200f), 1e-4f)
    }

    @Test fun everyGestureModeMapsTapAndPull() {
        fun targets(mode: Int) = gameMenuHandleTapTarget(mode) to gameMenuHandlePullTarget(mode)
        assertEquals(HandleTarget.DOCK to HandleTarget.MENU, targets(ControlPreferences.GAME_MENU_HANDLE_GESTURES_TAP_DOCK))
        assertEquals(HandleTarget.MENU to HandleTarget.DOCK, targets(ControlPreferences.GAME_MENU_HANDLE_GESTURES_PULL_DOCK))
        assertEquals(HandleTarget.MENU to HandleTarget.MENU, targets(ControlPreferences.GAME_MENU_HANDLE_GESTURES_MENU_ONLY))
        assertEquals(HandleTarget.DOCK to HandleTarget.DOCK, targets(ControlPreferences.GAME_MENU_HANDLE_GESTURES_DOCK_ONLY))
    }

    @Test fun screenshotNamesAreSafeAndDescriptive() {
        assertEquals("emucorev_gravity_rush_42.png", gameScreenshotFileName("Gravity Rush", 42L))
        assertEquals("emucorev_screenshot_7.png", gameScreenshotFileName("ゲーム", 7L))
        assertTrue(gameScreenshotFileName("x".repeat(200), 1L).length < 90)
    }
}
