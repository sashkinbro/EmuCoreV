// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import android.os.Handler
import android.os.Looper
import java.util.concurrent.TimeUnit
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/** The panel went black for a part of the frames when a dialog stood over the in-game menu: too many layers for the display chip. */
@RunWith(RobolectricTestRunner::class)
@Config(manifest = Config.NONE, sdk = [35])
class DialogLayersTest {
    private val calls = mutableListOf<Boolean>()
    private val layers = DialogLayers(Handler(Looper.getMainLooper())) { calls += it }
    private fun pass(ms: Long) = shadowOf(Looper.getMainLooper()).idleFor(ms, TimeUnit.MILLISECONDS)

    @Test fun theControlsAreSkippedWhileADialogStandsOverTheMenu() {
        layers.onMenuShown(true)
        assertEquals(emptyList<Boolean>(), calls)
        layers.onDialogShown(true)
        assertEquals(listOf(true), calls)
        layers.onDialogShown(true) // a question over the dialog
        layers.onDialogShown(false)
        pass(1000)
        assertEquals(listOf(true), calls)
        layers.onDialogShown(false)
        pass(DialogLayers.FADE_MS - 50)
        assertEquals("the dialog still fades out", listOf(true), calls)
        pass(100)
        assertEquals(listOf(true, false), calls)
    }

    @Test fun theControlsComeBackAtOnceWithTheGame() {
        layers.onMenuShown(true)
        layers.onDialogShown(true)
        layers.onMenuShown(false)
        assertEquals(listOf(true, false), calls)
        layers.onDialogShown(false)
        pass(1000)
        assertEquals(listOf(true, false), calls)
    }

    @Test fun aDialogOverTheGameItselfLeavesTheControlsInSight() {
        layers.onDialogShown(true)
        layers.onDialogShown(false)
        pass(1000)
        assertEquals(emptyList<Boolean>(), calls)
    }

    @Test fun aDialogOpenedRightAfterAnotherKeepsThemAway() {
        layers.onMenuShown(true)
        layers.onDialogShown(true)
        layers.onDialogShown(false)
        pass(100)
        layers.onDialogShown(true)
        pass(1000)
        assertEquals(listOf(true), calls)
    }

    @Test fun anEmptyWindowOfTheControlsIsSkippedWithoutAnyDialog() {
        layers.onMenuShown(true)
        layers.onControlsEmpty(true)
        assertEquals(listOf(true), calls)
        layers.onDialogShown(true) // a dialog over the menu changes nothing any more
        layers.onDialogShown(false)
        pass(1000)
        assertEquals(listOf(true), calls)
        layers.onControlsEmpty(false)
        assertEquals("what appears there is in sight at once", listOf(true, false), calls)
    }

    @Test fun theKeyboardNeedsNoMenu() {
        layers.onControlsEmpty(true)
        layers.onControlsEmpty(false)
        assertEquals(listOf(true, false), calls)
    }
}
