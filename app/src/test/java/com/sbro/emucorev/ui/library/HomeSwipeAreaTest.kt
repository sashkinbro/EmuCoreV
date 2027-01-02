// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.library

import android.app.Application
import androidx.compose.foundation.gestures.Orientation
import androidx.compose.foundation.gestures.draggable
import androidx.compose.foundation.gestures.rememberDraggableState
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.ui.TestWindow
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** The swipes of the home screen, with a side menu behind it and a row of recent games in it, by a finger on the window. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35], application = Application::class, qualifiers = "w400dp-h800dp-mdpi")
class HomeSwipeAreaTest {
    private val opened = ArrayList<String>()
    private val recent = LazyListState()
    private val games = LazyListState()
    private var drawer = 0f
    private lateinit var window: TestWindow

    private fun home(left: Boolean = true, right: Boolean = true, hasDrawer: Boolean = true, direction: LayoutDirection = LayoutDirection.Ltr) {
        window = TestWindow {
            CompositionLocalProvider(LocalLayoutDirection provides direction) {
                // The side menu takes what nothing inside it took, as the one of the app does.
                Box(Modifier.fillMaxSize().draggable(rememberDraggableState { drawer += it }, Orientation.Horizontal)) {
                    HomeSwipeArea(
                        onLeft = if (left) ({ opened += "left"; Unit }) else null,
                        onRight = if (right) ({ opened += "right"; Unit }) else null,
                        drawer = hasDrawer
                    ) {
                        Column(Modifier.fillMaxSize()) {
                            LazyRow(Modifier.fillMaxWidth().height(RECENT.dp), recent) { items(30) { Box(Modifier.size(100.dp)) } }
                            LazyColumn(Modifier.fillMaxSize(), games) { items(60) { Box(Modifier.fillMaxWidth().height(100.dp)) } }
                        }
                    }
                }
            }
        }
    }

    @Test fun eachWayHasItsPlace() {
        home()
        window.swipe(300f, by = -200f)
        assertEquals(listOf("left"), opened)
        window.swipe(150f, by = 200f)
        assertEquals(listOf("left", "right"), opened)
        assertEquals("the side menu is not pulled along", 0f, drawer)
    }

    @Test fun aShortSwipeOrOneTakenBackOpensNothing() {
        home()
        window.swipe(300f, by = -60f)
        window.swipe(150f, by = 60f)
        assertEquals(emptyList<String>(), opened)
    }

    @Test fun theSideMenuKeepsItsEdge() {
        home()
        window.swipe(30f, by = 250f)
        assertEquals(emptyList<String>(), opened)
        assertTrue("the menu got $drawer", drawer > 200f)
    }

    /** Where the writing goes from right to left, the menu is behind the other edge. */
    @Test fun theSideMenuKeepsItsEdgeOnTheOtherSideToo() {
        home(direction = LayoutDirection.Rtl)
        window.swipe(370f, by = -250f)
        assertEquals(emptyList<String>(), opened)
        assertTrue("the menu got $drawer", drawer < -200f)
        window.swipe(30f, by = 250f)
        assertEquals(listOf("right"), opened)
    }

    /** On a tablet the menu stands beside the screen and is not pulled out: the edge is as good as any place. */
    @Test fun withoutAMenuToPullTheEdgeSwipesToo() {
        home(hasDrawer = false)
        window.swipe(30f, by = 250f)
        assertEquals(listOf("right"), opened)
    }

    @Test fun theRecentGamesScrollAndTheListToo() {
        home()
        window.swipe(300f, by = -200f, y = RECENT / 2f)
        assertEquals(emptyList<String>(), opened)
        assertTrue("the row did not move", recent.firstVisibleItemIndex + recent.firstVisibleItemScrollOffset > 0)
    }

    /** Switched off, or "nothing" chosen for that way: as if the swipes were not there, and the menu opens from anywhere as before. */
    @Test fun whatIsOffTakesNothingAway() {
        home(left = false, right = false)
        window.swipe(150f, by = 200f)
        window.swipe(300f, by = -200f)
        assertEquals(emptyList<String>(), opened)
        home(left = true, right = false)
        drawer = 0f
        window.swipe(150f, by = 200f)
        assertEquals(emptyList<String>(), opened)
        assertTrue("the menu got $drawer", drawer > 150f)
    }

    private companion object {
        const val RECENT = 120
    }
}
