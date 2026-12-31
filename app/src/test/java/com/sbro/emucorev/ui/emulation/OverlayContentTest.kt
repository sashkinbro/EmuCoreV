// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

package com.sbro.emucorev.ui.emulation

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** The game's picture may cover its own window only when nothing is drawn there: a wrong "nothing" hides what the player needs. */
class OverlayContentTest {
    private val play = OverlayContent(
        menuOpen = false, systemKeyboard = false, builtInKeyboard = false, quickBar = false,
        controlsEditor = false, guide = false, question = false, busy = false
    )
    private val menu = play.copy(menuOpen = true)
    private val keyboard = play.copy(systemKeyboard = true)

    @Test fun nothingIsLeftUnderTheMenuAndTheKeyboardOfTheSystem() {
        assertTrue(menu.nothing)
        assertTrue(keyboard.nothing)
        assertTrue("the questions of the menu are inside its window", menu.copy(question = true).nothing)
        assertTrue("the bar goes away for a keyboard", keyboard.copy(quickBar = true).nothing)
    }

    @Test fun whatIsDrawnInTheWindowOfTheGameStaysInSight() {
        assertFalse("play", play.nothing)
        assertFalse(play.copy(builtInKeyboard = true).nothing)
        assertFalse(menu.copy(quickBar = true).nothing)
        assertFalse(keyboard.copy(question = true).nothing)
        for (state in listOf(menu, keyboard)) {
            assertFalse(state.copy(busy = true).nothing)
            assertFalse(state.copy(guide = true).nothing)
            assertFalse(state.copy(controlsEditor = true).nothing)
        }
    }
}
