// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.playtime

import android.app.Application
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import com.sbro.emucorev.ui.TestWindow
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** The games of the play time screen, swiped by a finger: all of them together first, then one by one. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35], application = Application::class, qualifiers = "w400dp-h800dp-mdpi")
class PlayTimePagesTest {
    private var state by mutableStateOf(screen("a", "b", "c"))
    private val open: String? get() = state.selectedTitleId
    private lateinit var window: TestWindow

    private fun screen(vararg keys: String, selected: String? = null) = PlayTimeUiState(
        isLoading = false,
        gameStats = keys.mapIndexed { i, key -> PlayTimeGameStats(key, "Game $key", null, 60_000L * (9 - i), 1, null) },
        selectedTitleId = selected
    )

    private fun show(focus: String? = null) {
        window = TestWindow {
            PlayTimeContent(state, focus, onMenuClick = null, onBackClick = {}, onRefresh = {}, onSelect = { state = state.copy(selectedTitleId = it) })
        }
    }

    private fun next() = window.swipe(350f, by = -300f, y = LOW)
    private fun previous() = window.swipe(50f, by = 300f, y = LOW)

    @Test fun aSwipeGoesFromGameToGameAndBack() {
        show()
        assertEquals("all the games first", null, open)
        next()
        assertEquals("a", open)
        next()
        assertEquals("b", open)
        previous()
        previous()
        assertEquals(null, open)
        previous()
        assertEquals("nothing before all the games", null, open)
    }

    @Test fun aShortSwipeStaysAtTheGame() {
        state = screen("a", "b", "c", selected = "b")
        show()
        assertEquals("opened for one game", "b", open)
        window.swipe(300f, by = -60f, y = LOW)
        assertEquals("b", open)
        next()
        assertEquals("c", open)
        next()
        assertEquals("the last one", "c", open)
    }

    /** A refresh may order the games anew, bring one or take one away. */
    @Test fun aRefreshKeepsTheOpenGame() {
        state = screen("a", "b", "c", selected = "b")
        show()
        state = screen("b", "d", "a", "c", selected = "b")
        window.settle(60)
        assertEquals("b", open)
        next()
        assertEquals("d", open)
        state = screen("b", "a", selected = "d")
        window.settle(60)
        assertEquals("a game that is gone gives way to all of them", null, open)
    }

    /** Opened for one game from its menu: the other games are beside it, all of them together are not. */
    @Test fun openedForOneGameThereIsNoPageOfAll() {
        state = screen("a", "b", "c", selected = "a")
        show(focus = "a")
        previous()
        assertEquals("a", open ?: "all")
        next()
        assertEquals("b", open)
    }

    private companion object {
        /** Under the row of games, which scrolls sideways itself. */
        const val LOW = 650f
    }
}
