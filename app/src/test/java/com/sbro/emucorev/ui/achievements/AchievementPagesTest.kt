// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.achievements

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import com.sbro.emucorev.core.AppStartup
import com.sbro.emucorev.data.VitaTrophy
import com.sbro.emucorev.data.VitaTrophyGrade
import com.sbro.emucorev.data.VitaTrophyGroup
import com.sbro.emucorev.data.VitaTrophySet
import com.sbro.emucorev.ui.TestWindow
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** The trophies of one game to the side of those of the next, as the tabs of the settings. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35], qualifiers = "w400dp-h800dp-mdpi")
class AchievementPagesTest {
    private fun set(id: String) = VitaTrophySet(id, "PCSA0000$id", "Game $id", null, "Set $id", "", listOf(
        VitaTrophyGroup(-1, "Game $id", "", List(20) { VitaTrophy(it, -1, VitaTrophyGrade.Bronze, false, "Trophy $it", "", false, null, null) })
    ))

    private val games = listOf("1", "2", "3")
    private var state by mutableStateOf(AchievementsUiState(sets = games.map(::set), selectedCommunicationId = "2", isLoading = false))
    private lateinit var viewModel: AchievementsViewModel
    private lateinit var window: TestWindow
    private val open get() = viewModel.uiState.value.selectedCommunicationId

    @Before fun show() {
        AppStartup.awaitReady()
        viewModel = AchievementsViewModel(RuntimeEnvironment.getApplication())
        // Its own look for games is done before the test begins.
        for (i in 0 until 500) if (viewModel.uiState.value.isLoading) Thread.sleep(10)
        window = TestWindow { MaterialTheme { AchievementPages(state, viewModel, onMenuClick = {}, onBackClick = null) } }
        window.settle(30)
    }

    private fun next() = window.swipe(330f, by = -260f, y = 600f)
    private fun previous() = window.swipe(70f, by = 260f, y = 600f)

    @Test fun aSwipeGoesToTheGameBesideIt() {
        assertEquals("the chosen game is the one that is open", "2", open)
        next()
        assertEquals("3", open)
        next()
        assertEquals("after the last one there is none", "3", open)
        previous()
        assertEquals("2", open)
        previous()
        assertEquals("1", open)
    }

    /** The button that reads the trophies again leaves the list where it is, and so does a game less than before. */
    @Test fun readingAgainKeepsTheOpenGame() {
        next()
        state = state.copy(isLoading = true, selectedCommunicationId = "3")
        window.settle(20)
        assertEquals("3", open)
        state = state.copy(isLoading = false, sets = listOf(set("1"), set("3")))
        window.settle(40)
        assertEquals("3", open)
        previous()
        assertEquals("1", open)
    }

    /** Opened from the menu of a game: its trophies, whatever was open before. */
    @Test fun anotherScreenMayAskForAGame() {
        state = state.copy(sets = listOf(set("1"), set("2")), selectedCommunicationId = "1")
        window.settle(40)
        assertEquals("1", open)
        next()
        assertEquals("2", open)
    }
}
