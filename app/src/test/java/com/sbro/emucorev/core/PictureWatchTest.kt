// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import com.sbro.emucorev.core.PictureWatch.Action
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class PictureWatchTest {
    private val black = IntArray(96 * 54) { 0xFF000000.toInt() }

    private fun PictureWatch.blackFor(seconds: Int): List<Action> = List(seconds) { look(true, 1000) }

    @Test fun aGameThatShowsAPictureIsLeftAlone() {
        val watch = PictureWatch(0, true)
        assertTrue(watch.blackFor(10).all { it == Action.NOTHING })
        assertEquals(Action.SEEN, watch.look(false, 1000))
        assertEquals(10_000, watch.blackMs)
    }

    @Test fun aBlackScreenGetsNewSurfacesAndThenOneRestart() {
        val done = PictureWatch(0, true).blackFor(300).withIndex().filter { it.value != Action.NOTHING }
        assertEquals(listOf(Action.NEW_SURFACE, Action.NEW_SURFACE, Action.RESTART), done.map { it.value })
        assertEquals(listOf(20, 40, 60), done.map { it.index + 1 })
    }

    @Test fun withoutTheRightToRestartOnlyTheSurfaceIsReplaced() {
        assertEquals(2, PictureWatch(0, false).blackFor(300).count { it != Action.NOTHING })
    }

    /** Soul Sacrifice: a quick save of its dark "Now Loading" was loaded, 45 s later the game was started from the beginning. */
    @Test fun aLoadedQuickSaveIsNeverThrownAwayByARestart() {
        val watch = PictureWatch(0, true)
        watch.blackFor(30)
        watch.stateLoaded()
        assertFalse(Action.RESTART in watch.blackFor(600))
        val emulator = java.io.File("src/main/java/com/sbro/emucorev/core/vita/Emulator.kt").readText()
        assertTrue(emulator.substringAfter("fun onStateFrameReady").substringBefore("fun clearLoadMarkerIfSettled").contains("pictureWatch?.stateLoaded()"))
        assertTrue(emulator.contains("mayRestart = !pictureSeen && !pictureStateLoaded"))
    }

    @Test fun aGameKnownToStartBlackGetsMoreTime() {
        assertEquals(25_000, PictureWatch.budget(2_000))
        assertEquals(130_000, PictureWatch.budget(40_000))
        assertEquals(180_000, PictureWatch.budget(500_000))
        assertFalse(Action.RESTART in PictureWatch(40_000, true).blackFor(129))
    }

    @Test fun aScreenThatCannotBeReadIsNotABlackOne() {
        val watch = PictureWatch(0, true)
        repeat(500) { assertEquals(Action.NOTHING, watch.look(null, 1000)) }
        assertEquals(0, watch.blackMs)
    }

    @Test fun onlyAGameThatDrawsCounts() {
        val watch = PictureWatch(0, true)
        assertFalse("nothing to compare with yet", watch.drew(100))
        assertTrue(watch.drew(130))
        assertFalse("stands still", watch.drew(131))
        assertFalse("a system dialog or no game", watch.drew(PictureWatch.UNKNOWN))
        assertFalse("first look after it", watch.drew(400))
        assertTrue(watch.drew(430))
    }

    @Test fun messagesAtTheEdgeAreNotAPicture() {
        assertTrue(PictureWatch.isBlack(black, 96, 54))
        val message = black.copyOf().also { for (y in 48 until 54) for (x in 0 until 60) it[y * 96 + x] = -1 }
        assertTrue(PictureWatch.isBlack(message, 96, 54))
        val almostBlack = IntArray(96 * 54) { 0xFF0A0A0A.toInt() }
        assertTrue(PictureWatch.isBlack(almostBlack, 96, 54))
    }

    @Test fun aLogoOnBlackIsAPicture() {
        val logo = black.copyOf().also { for (y in 25 until 29) for (x in 40 until 56) it[y * 96 + x] = 0xFF3060C0.toInt() }
        assertFalse(PictureWatch.isBlack(logo, 96, 54))
        assertFalse(PictureWatch.isBlack(IntArray(96 * 54) { 0xFF404040.toInt() }, 96, 54))
    }
}
