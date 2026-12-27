// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import java.io.File

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [29], manifest = Config.NONE)
class PictureRescueTest {
    @get:Rule val folder = TemporaryFolder()
    private val rescue = PictureRescue(RuntimeEnvironment.getApplication())
    private val game = "PCSE00245"

    @Test fun aBlackDriverIsLeftOutUntilTheSettingsChange() {
        assertEquals(PictureRescue.NONE, rescue.level(game, "malisx2"))
        rescue.next(game, "malisx2", PictureRescue.NONE, 60_000)
        assertEquals(PictureRescue.CLEAN, rescue.level(game, "malisx2"))
        assertTrue(rescue.takeFirst(game))
        assertFalse(rescue.takeFirst(game))
        rescue.seen(game, PictureRescue.CLEAN, 3_000, customDriver = true)
        assertEquals("the driver stays out", PictureRescue.CLEAN, rescue.level(game, "malisx2"))
        assertEquals("another choice is tried", PictureRescue.NONE, rescue.level(game, "other"))
        assertEquals("other games are not touched", PictureRescue.NONE, rescue.level("PCSB00048", "malisx2"))
    }

    @Test fun aCleanStartThatHelpedIsNotRepeated() {
        rescue.next(game, "s", PictureRescue.NONE, 60_000)
        rescue.seen(game, PictureRescue.CLEAN, 3_000, customDriver = false)
        assertEquals(PictureRescue.NONE, rescue.level(game, "s"))
    }

    @Test fun theStepsEnd() {
        rescue.next(game, "s", PictureRescue.NONE, 60_000)
        rescue.next(game, "s", PictureRescue.CLEAN, 60_000)
        assertEquals(PictureRescue.STANDARD, rescue.level(game, "s"))
        rescue.next(game, "s", PictureRescue.STANDARD, 60_000)
        rescue.next(game, "s", PictureRescue.GAVE_UP, 60_000)
        assertEquals(PictureRescue.GAVE_UP, rescue.level(game, "s"))
        assertFalse(PictureRescue.systemDriver(PictureRescue.GAVE_UP))
    }

    @Test fun aGameThatIsOnlySlowKeepsItsSettingsAndGetsMoreTime() {
        rescue.next(game, "malisx2", PictureRescue.NONE, 60_000)
        rescue.seen(game, PictureRescue.CLEAN, 55_000, customDriver = true)
        assertEquals(PictureRescue.NONE, rescue.level(game, "malisx2"))
        assertTrue(PictureWatch.budget(rescue.learnedMs(game)) > 60_000)
    }

    @Test fun everySettingOfThePictureCounts() {
        val a = VitaCoreConfig()
        val changed = listOf(a.copy(customDriverName = "x"), a.copy(resolutionMultiplier = 2f), a.copy(msaaSamples = 4), a.copy(highAccuracy = !a.highAccuracy),
            a.copy(memoryMapping = "x"), a.copy(screenFilter = "x"), a.copy(vSync = !a.vSync), a.copy(anisotropicFiltering = 16),
            a.copy(asyncPipelineCompilation = !a.asyncPipelineCompilation), a.copy(importTextures = !a.importTextures)).map { PictureRescue.settings(it, "", 1) }
        val all = changed + listOf(PictureRescue.settings(a, "", 1), PictureRescue.settings(a, "crt", 1), PictureRescue.settings(a, "", 2))
        assertEquals(all.size, all.toSet().size)
        assertNotEquals(PictureRescue.settings(a, "", 1), PictureRescue.settings(a, "", 2))
    }

    @Test fun onlyWhatTheDriverKeptForThisGameGoes() {
        fun file(path: String) = File(folder.root, path).apply { parentFile!!.mkdirs(); writeText("x") }
        val gone = listOf(file("cache/shaders/$game/eboot.bin/pipeline-cache-vk47-1.dat"), file("fbfetch-selftest.cache"), file("zero-copy-selftest.cache"))
        val kept = listOf(file("cache/shaders/$game/eboot.bin/pipeline-list-1.dat"), file("cache/shaders/$game/eboot.bin/vk47-1.spv"),
            file("cache/shaders/PCSB00048/eboot.bin/pipeline-cache-vk47-1.dat"), file("config.yml"))
        PictureRescue.forgetDriverData(folder.root, folder.root, game)
        assertTrue(gone.none { it.exists() })
        assertTrue(kept.all { it.exists() })
    }
}
