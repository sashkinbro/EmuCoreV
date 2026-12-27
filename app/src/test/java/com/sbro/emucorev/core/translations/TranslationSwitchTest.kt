// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.translations

import com.sbro.emucorev.ui.translations.TranslationManagerState
import com.sbro.emucorev.ui.translations.switched
import com.sbro.emucorev.ui.translations.without
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

/** The tick of a translation changes at once and alone: nothing else blinks or moves because of it. */
class TranslationSwitchTest {
    private fun translation(id: String, active: Boolean, titleId: String = "PCSF00105") =
        InstalledTranslation(titleId, id, id, "uk", "", "", "", "", 1, 1, active, byHand = false)
    private val on = translation("a", active = true)
    private val off = translation("b", active = false)
    private val other = translation("c", active = true, titleId = "PCSE00120")
    private val state = TranslationManagerState(installed = mapOf("PCSF00105" to listOf(on, off), "PCSE00120" to listOf(other)))

    private fun TranslationManagerState.shown() = installed.values.flatten().map { it.id to it.active }

    @Test fun aTickChangesInItsPlace() {
        assertEquals(listOf("a" to false, "b" to false, "c" to true), state.switched(on, false).shown())
        // one translation of a game at a time; the other games keep theirs
        assertEquals(listOf("a" to false, "b" to true, "c" to true), state.switched(off, true).shown())
    }

    @Test fun nothingIsSaidToBeGoingOn() {
        listOf(state.switched(on, false), state.without(on)).forEach {
            assertNull(it.busy)
            assertEquals(state, it.copy(installed = state.installed))
        }
    }

    @Test fun aDeletedOneIsGoneAtOnce() {
        assertEquals(listOf("b" to false, "c" to true), state.without(on).shown())
        assertEquals(setOf("PCSF00105"), state.without(other).installed.keys)
    }
}
