// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import android.app.Application
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.layout.LayoutCoordinates
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.ui.TestWindow
import kotlin.math.abs
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** From the tabs to the list of sections and back: the strip of tabs used to be there in one frame and gone in the next. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35], application = Application::class, qualifiers = "w800dp-h1000dp-mdpi")
class SettingsLookChangeTest {
    private var look by mutableStateOf(SettingsLook.TABS)
    private lateinit var window: TestWindow

    private var page: LayoutCoordinates? = null

    /** Where the page begins in the next picture of the screen. */
    private fun frame(): Float {
        window.settle(1)
        return page!!.positionInRoot().y
    }

    private fun change(to: SettingsLook): List<Float> {
        look = to
        return List(50) { frame() }
    }

    @Test fun theStripOfTabsMakesRoomLittleByLittle() {
        window = TestWindow {
            MaterialTheme {
                val state = rememberSettingsPagesState(SettingsTab.entries, SettingsTab.General, direct = false)
                // An open section in the other look: the same page is there before, during and after the change.
                remember { state.sectionOpen = true; true }
                SettingsPages(
                    state = state, look = look, onTab = {}, onOpenSection = {}, focusRequester = remember { FocusRequester() }, jump = null,
                    modifier = Modifier.fillMaxSize(), topBar = { Box(Modifier.fillMaxWidth().height(60.dp)) },
                    content = { tab ->
                        settingsBlocks {
                            block("row") {
                                Box(Modifier.fillMaxWidth().height(40.dp).onGloballyPositioned { if (tab == SettingsTab.General) page = it })
                            }
                        }
                    }
                )
            }
        }
        val withTabs = List(50) { frame() }.last()
        val away = change(SettingsLook.SECTIONS)
        val without = away.last()
        assertTrue("the strip takes room: $withTabs, $away", withTabs > without + 30f)
        smooth(withTabs, away)
        val back = change(SettingsLook.TABS)
        assertEquals(withTabs, back.last(), .5f)
        smooth(without, back)
    }

    private fun smooth(from: Float, steps: List<Float>) {
        val to = steps.last()
        val between = steps.count { abs(it - from) > 1f && abs(it - to) > 1f }
        assertTrue("only $between steps on the way: $steps", between >= 5)
        assertTrue("a jump: $steps", (listOf(from) + steps).zipWithNext { a, b -> abs(a - b) }.max() < abs(to - from) * .5f)
    }
}
