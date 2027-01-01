// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

package com.sbro.emucorev.core

import android.content.Context
import java.io.File
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class FrameGenerationSettingsTest {
    private val context: Context get() = RuntimeEnvironment.getApplication()
    private val titleId = "PCSE00001"

    @Before
    @After
    fun clean() {
        File(EmulatorStorage.runtimeRoot(context), "config").deleteRecursively()
        context.getSharedPreferences("emucorev_ui_config", Context.MODE_PRIVATE).edit().clear().commit()
    }

    private fun setGlobal(mode: String) {
        val global = VitaCoreConfigRepository(context)
        global.save(global.load().copy(frameGeneration = mode))
    }

    @Test
    fun offByDefaultAndUnknownValuesAreOff() {
        assertEquals("off", VitaCoreConfig().frameGeneration)
        assertEquals("off", VitaCoreConfigRepository(context).load().frameGeneration)
        assertEquals("off", LiveGraphicsSettings.normalizeFrameGeneration("x4"))
        assertEquals("quality", LiveGraphicsSettings.normalizeFrameGeneration("Quality"))
    }

    @Test
    fun theGamesOwnModeWinsAndNullFollowsTheGeneralOneAgain() {
        val games = VitaGameSettingsRepository(context)
        setGlobal("quality")
        assertEquals("quality", games.loadEffective(titleId).frameGeneration)

        games.setFrameGeneration(titleId, "off")
        assertEquals("off", games.loadEffective(titleId).frameGeneration)

        games.setFrameGeneration(titleId, null)
        assertEquals("quality", games.loadEffective(titleId).frameGeneration)
        setGlobal("performance")
        assertEquals("performance", games.loadEffective(titleId).frameGeneration)
    }

    @Test
    fun aModeEqualToTheGeneralOneStaysWithTheGame() {
        val games = VitaGameSettingsRepository(context)
        setGlobal("performance")
        games.setFrameGeneration(titleId, "performance")
        setGlobal("off")
        assertEquals("performance", games.loadEffective(titleId).frameGeneration)
        assertTrue("frameGeneration" in games.loadProfile(titleId).overrides.orEmpty())
    }

    @Test
    fun followingTheGeneralSettingsCreatesNoProfile() {
        val games = VitaGameSettingsRepository(context)
        games.setFrameGeneration(titleId, null)
        assertFalse(games.hasCustomConfig(titleId))
    }
}
