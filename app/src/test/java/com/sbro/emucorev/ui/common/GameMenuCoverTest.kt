// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import android.graphics.Bitmap
import android.graphics.Color
import org.robolectric.RuntimeEnvironment
import java.io.File
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** The cover of the in-game menu is ready when the menu opens for the first time, it does not fill in there. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class GameMenuCoverTest {
    private val context = RuntimeEnvironment.getApplication()
    private val icon = File(context.filesDir, "icon0.png").apply {
        outputStream().use { Bitmap.createBitmap(128, 128, Bitmap.Config.ARGB_8888).apply { eraseColor(Color.RED) }.compress(Bitmap.CompressFormat.PNG, 100, it) }
    }

    @After fun forget() = clearCoverImageMemoryCache()

    @Test fun theStartOfAGameMakesTheCoverReadyForItsMenu() = runBlocking {
        assertFalse(isGameCoverReady(context, NOT_IN_THE_CATALOGUE, icon.path))
        prepareGameMenuCover(context, NOT_IN_THE_CATALOGUE, icon.path)
        assertTrue(isGameCoverReady(context, NOT_IN_THE_CATALOGUE, icon.path))
    }

    @Test fun aGameWithoutAnyPictureIsNoFault() = runBlocking {
        prepareGameMenuCover(context, NOT_IN_THE_CATALOGUE, null)
        assertFalse(isGameCoverReady(context, NOT_IN_THE_CATALOGUE, null))
    }

    /** The menu finds the picture only when it asks for the same title and icon, and with nothing else. */
    @Test fun theGameScreenPreparesExactlyWhatTheMenuAsksFor() {
        val ui = listOf(File("src/main/java"), File("app/src/main/java")).first { it.isDirectory }.resolve("com/sbro/emucorev")
        val start = ui.resolve("core/vita/Emulator.kt").readText()
        assertTrue(start.contains("prepareGameMenuCover(applicationContext, gameId, InstalledGameRepository().findByTitleId(applicationContext, gameId)?.iconPath)"))
        assertTrue(start.substringAfter("fun onCreate(").substringBefore("\n    }\n").contains("prepareMenuCover(currentGameIdOrIntent())"))
        val asked = Regex("""GameCoverArt\(\s*titleId = gameId,(.*?)modifier""", RegexOption.DOT_MATCHES_ALL)
            .find(ui.resolve("ui/emulation/EmulationMenu.kt").readText())!!.groupValues[1]
        assertTrue(asked.contains("fallbackIconPath = gameIconPath"))
        for (other in listOf("igdbId", "coverPath", "styleOverride", "artworkVersion")) assertFalse(other, asked.contains(other))
    }

    private companion object { const val NOT_IN_THE_CATALOGUE = "PCSZ99999" }
}
