// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

package com.sbro.emucorev.ui.gamemanager

import android.app.Application
import android.content.Context
import android.os.Looper
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.ViewModelStore
import com.sbro.emucorev.core.EmulatorStorage
import com.sbro.emucorev.core.VitaCoreConfigRepository
import com.sbro.emucorev.core.VitaGameSettingsRepository
import com.sbro.emucorev.data.ControlFeelOverride
import com.sbro.emucorev.data.InputRemapProfile
import com.sbro.emucorev.data.InputRemapRepository
import com.sbro.emucorev.data.KeyboardMouseSettings
import com.sbro.emucorev.data.PerformanceStatsPreferences
import com.sbro.emucorev.data.RetroArchShaderSelectionRepository
import java.io.File
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/** The real screen model of the game manager: what the player changes there, and what the game gets. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class GameManagerViewModelTest {
    private val app: Application get() = RuntimeEnvironment.getApplication()
    private val title = "PCSE00103"
    private val store = ViewModelStore()
    private val games get() = VitaGameSettingsRepository(app)
    private val general get() = VitaCoreConfigRepository(app)

    private fun clean() {
        val root = EmulatorStorage.runtimeRoot(app)
        File(root, "config").deleteRecursively(); File(root, "config.yml").delete()
        File(EmulatorStorage.ux0AppRoot(app), title).deleteRecursively()
        app.getSharedPreferences("emucorev_ui_config", Context.MODE_PRIVATE).edit().clear().commit()
    }

    @Before fun setUp() { clean(); assertTrue(File(EmulatorStorage.ux0AppRoot(app), title).mkdirs()) }
    @After fun tearDown() { store.clear(); clean() }

    private fun waitFor(what: String, done: () -> Boolean) {
        val end = System.nanoTime() + 10_000_000_000
        while (!done()) { assertTrue(what, System.nanoTime() < end); shadowOf(Looper.getMainLooper()).idle(); Thread.sleep(5) }
    }

    // A factory of our own: the shared one keeps the application of the test before.
    private fun open() = ViewModelProvider(store, ViewModelProvider.AndroidViewModelFactory(app))[GameManagerViewModel::class.java]
        .also { model -> waitFor("the game is not in the list") { model.uiState.value.selectedTitleId == title } }

    @Test fun manyQuickChangesAreAllWrittenWhenTheScreenIsLeftAtOnce() {
        val model = open()
        for (volume in 1..40) model.updateSelected { it.copy(audioVolume = volume) }
        model.updateSelected { it.copy(vSync = false) }
        model.selectFrameGeneration("quality")
        model.updateSelectedKeyboardMouse(KeyboardMouseSettings())
        store.clear()
        val profile = games.loadProfile(title)
        assertEquals(40, profile.config.audioVolume)
        assertEquals(false, profile.config.vSync)
        assertEquals("quality", profile.config.frameGeneration)
        assertNotNull(profile.keyboardMouse)
        assertEquals(setOf("audioVolume", "vSync", "frameGeneration"), profile.overrides)
    }

    @Test fun aValueSetBackFollowsTheGeneralSettingsAgain() {
        val model = open()
        model.updateSelected { it.copy(audioVolume = 30) }
        model.updateSelected { it.copy(audioVolume = model.uiState.value.defaults.audioVolume) }
        store.clear()
        general.save(general.load().copy(audioVolume = 55))
        assertEquals(55, games.loadEffective(title).audioVolume)
    }

    @Test fun theGeneralSettingsChangedBehindAnOpenScreenAreNotUndone() {
        val model = open()
        general.save(general.load().copy(aspectRatio = "4-3", resolutionMultiplier = 2f))
        model.updateSelected { it.copy(vSync = false) }
        store.clear()
        val game = games.loadEffective(title)
        assertEquals("4-3", game.aspectRatio); assertEquals(2f, game.resolutionMultiplier); assertEquals(false, game.vSync)
        assertEquals(setOf("vSync"), games.loadProfile(title).overrides)
    }

    @Test fun aResetAfterChangesLeavesNothing() {
        val model = open()
        model.updateSelected { it.copy(audioVolume = 30) }
        model.selectFrameGeneration("quality")
        model.resetSelectedToGlobal()
        assertNull(model.uiState.value.frameGenerationOverride)
        store.clear()
        assertEquals(false, games.hasCustomConfig(title))
        assertEquals(general.load(), games.loadEffective(title))
    }

    /** Every tab of the game: also what lies in files of its own. Another game keeps what it has. */
    @Test fun aResetReachesEveryTabAndNoOtherGame() = runBlocking {
        val another = "PCSE00104"; val remap = InputRemapRepository(app); val shaders = RetroArchShaderSelectionRepository(app)
        val usualStats = PerformanceStatsPreferences(app).use { it.settings.value }
        for (id in listOf(title, another)) {
            remap.setGameTouchThrough(id, false); remap.setGameFeel(id, ControlFeelOverride(floatingLeft = true)); remap.setGame(id, InputRemapProfile())
            shaders.setGameOverride(id, false, "")
            PerformanceStatsPreferences(app, id).use { stats -> stats.update { it.copy(scalePercent = 175) } }
            games.saveOverrides(id, games.loadEffective(id).copy(audioVolume = 20), setOf("audioVolume"))
        }
        val model = open()
        model.resetSelectedToGlobal()
        waitFor("the screen is not told") { model.uiState.value.resets == 1 }
        store.clear()
        fun own(id: String) = listOf(id in remap.read().touchThrough, id in remap.read().feel, id in remap.read().games,
            !shaders.effectiveFor(id).inheritsGlobal, PerformanceStatsPreferences(app, id).use { it.settings.value } != usualStats, games.hasCustomConfig(id))
        assertEquals(List(6) { false }, own(title))
        assertEquals(List(6) { true }, own(another))
    }

    @Test fun anotherScreenSeesWhatWasChanged() {
        open().updateSelected { it.copy(frameLimit = 30) }
        store.clear()
        val again = open()
        waitFor("the change is not shown") { again.uiState.value.config.frameLimit == 30 }
    }
}
