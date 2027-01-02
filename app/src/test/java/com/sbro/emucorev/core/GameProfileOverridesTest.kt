package com.sbro.emucorev.core

import android.content.Context
import java.io.File
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.asCoroutineDispatcher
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
class GameProfileOverridesTest {
    private lateinit var context: Context
    private lateinit var configDirectory: File
    private val titleId = "PCSE00001"

    @Before
    fun setUp() {
        context = RuntimeEnvironment.getApplication()
        configDirectory = File(EmulatorStorage.runtimeRoot(context), "config")
        configDirectory.deleteRecursively()
        context.getSharedPreferences("emucorev_ui_config", Context.MODE_PRIVATE).edit().clear().commit()
    }

    @After
    fun tearDown() {
        configDirectory.deleteRecursively()
        context.getSharedPreferences("emucorev_ui_config", Context.MODE_PRIVATE).edit().clear().commit()
    }

    private fun global(update: (VitaCoreConfig) -> VitaCoreConfig) {
        val repository = VitaCoreConfigRepository(context)
        repository.save(update(repository.ensureDefaultsPersisted()))
    }

    @Test
    fun changedFieldsAreDetectedByName() {
        val before = VitaCoreConfig()
        val after = before.copy(frameLimit = 30, aspectRatio = "4-3", customDriverName = "x")
        // the driver has its own override mode and is never an override field
        assertEquals(setOf("frameLimit", "aspectRatio"), ConfigOverrides.changed(before, after))
    }

    @Test
    fun mergeTakesOnlyTheListedFields() {
        val base = VitaCoreConfig(audioVolume = 80)
        val stored = base.copy(audioVolume = 10, frameLimit = 30)
        val merged = ConfigOverrides.merge(base, stored, setOf("frameLimit"))
        assertEquals(30, merged.frameLimit)
        assertEquals(80, merged.audioVolume)
    }

    @Test
    fun firstMenuChangePinsOnlyThatOptionAndGlobalChangesStillApply() {
        val repository = VitaGameSettingsRepository(context)
        val before = repository.loadProfile(titleId).config
        repository.saveOverrides(titleId, before.copy(aspectRatio = "4-3"), setOf("aspectRatio"))

        val profile = repository.loadProfile(titleId)
        assertEquals(setOf("aspectRatio"), profile.overrides)
        assertEquals("4-3", profile.config.aspectRatio)

        // a later change in the global settings reaches the game for every option the user did not touch
        global { it.copy(audioVolume = 33, frameLimit = 30) }
        val after = repository.loadProfile(titleId).config
        assertEquals(33, after.audioVolume)
        assertEquals(30, after.frameLimit)
        assertEquals("4-3", after.aspectRatio)
    }

    @Test
    fun overridesAccumulateAndTheFileListsThemForTheCore() {
        val repository = VitaGameSettingsRepository(context)
        val base = repository.loadProfile(titleId).config
        repository.saveOverrides(titleId, base.copy(aspectRatio = "4-3"), setOf("aspectRatio"))
        repository.saveOverrides(titleId, base.copy(aspectRatio = "4-3", vSync = !base.vSync), setOf("vSync"))
        assertEquals(setOf("aspectRatio", "vSync"), repository.loadProfile(titleId).overrides)

        repository.syncEffectiveDriverForLaunch(titleId)
        val xml = repository.customConfigFile(titleId).readText()
        assertTrue(xml, xml.contains("aspect-ratio=\"4-3\""))
        assertTrue(xml, xml.contains("user-overrides=\"aspectRatio,vSync\""))
    }

    @Test
    fun aProfileWithTheOldStretchSwitchKeepsItsPicture() {
        val repository = VitaGameSettingsRepository(context)
        configDirectory.mkdirs()
        fun old(stretched: Boolean) = repository.customConfigFile(titleId).writeText("""<?xml version="1.0" encoding="utf-8"?>
            <config><emulator stretch-the-display-area="$stretched"/><emucorev user-overrides="stretchDisplayArea"/></config>""".trimIndent())
        global { it.copy(aspectRatio = "21-9") }
        old(true)
        assertEquals("stretch", repository.loadProfile(titleId).config.aspectRatio)
        assertEquals(setOf("aspectRatio"), repository.loadProfile(titleId).overrides)
        old(false)
        assertEquals("auto", repository.loadProfile(titleId).config.aspectRatio)
    }

    @Test
    fun fullConfigSavesPinOnlyWhatChanged() {
        val repository = VitaGameSettingsRepository(context)
        val base = repository.loadProfile(titleId).config
        repository.saveProfile(titleId, base.copy(asyncPipelineCompilation = !base.asyncPipelineCompilation), null)
        assertEquals(setOf("asyncPipelineCompilation"), repository.loadProfile(titleId).overrides)
        global { it.copy(audioVolume = 44) }
        val after = repository.loadProfile(titleId).config
        assertEquals(44, after.audioVolume)
        assertEquals(!base.asyncPipelineCompilation, after.asyncPipelineCompilation)
    }

    @Test
    fun legacyProfilesFollowGlobalExceptInputAndMigrateOnTheNextChange() {
        val repository = VitaGameSettingsRepository(context)
        configDirectory.mkdirs()
        // written before user-overrides existed: every value stored, nothing marked
        repository.customConfigFile(titleId).writeText("""<?xml version="1.0" encoding="utf-8"?>
            <config>
              <gpu backend-renderer="OpenGL" texture-cache="false" async-pipeline-compilation="false"/>
              <audio audio-volume="50"/>
              <emucorev gpu-driver-mode="global" gamepad-swap-sticks="true"/>
            </config>""".trimIndent())
        global { it.copy(audioVolume = 70, asyncPipelineCompilation = true) }

        val profile = repository.loadProfile(titleId)
        assertEquals(ConfigOverrides.LEGACY_PINNED, profile.overrides)
        assertTrue(profile.config.gamepadSwapSticks)
        assertEquals(70, profile.config.audioVolume)
        assertTrue(profile.config.asyncPipelineCompilation)

        repository.saveOverrides(titleId, profile.config.copy(aspectRatio = "4-3"), setOf("aspectRatio"))
        assertEquals(ConfigOverrides.LEGACY_PINNED + "aspectRatio", repository.loadProfile(titleId).overrides)
        assertTrue(repository.customConfigFile(titleId).readText().contains("user-overrides="))

        repository.reset(titleId)
        assertFalse(repository.hasCustomConfig(titleId))
    }

    @Test
    fun keyboardMouseChangeKeepsTheOverrideSetOfAMenuProfile() {
        val repository = VitaGameSettingsRepository(context)
        val base = repository.loadProfile(titleId).config
        repository.saveOverrides(titleId, base.copy(aspectRatio = "4-3"), setOf("aspectRatio"))
        repository.updateKeyboardMouse(titleId, com.sbro.emucorev.data.KeyboardMouseSettings(mouseSensitivity = 150))
        assertEquals(setOf("aspectRatio"), repository.loadProfile(titleId).overrides)
        global { it.copy(audioVolume = 12) }
        assertEquals(12, repository.loadProfile(titleId).config.audioVolume)
    }

    @Test
    fun aReleasedOptionFollowsTheGlobalSettingsAgain() {
        val repository = VitaGameSettingsRepository(context)
        global { it.copy(overlayScale = 1.3f) }
        val base = repository.loadProfile(titleId).config
        repository.saveOverrides(titleId, base.copy(overlayScale = 0.7f, vSync = !base.vSync), setOf("overlayScale", "vSync"))
        assertEquals(0.7f, repository.loadProfile(titleId).config.overlayScale, 0.001f)

        val released = ConfigOverrides.merge(repository.loadProfile(titleId).config, base, setOf("overlayScale"))
        repository.saveOverrides(titleId, released, emptySet(), released = setOf("overlayScale"))
        val profile = repository.loadProfile(titleId)
        assertEquals(setOf("vSync"), profile.overrides)
        assertEquals(1.3f, profile.config.overlayScale, 0.001f)
        assertEquals(!base.vSync, profile.config.vSync)
        global { it.copy(overlayScale = 1.1f) }
        assertEquals(1.1f, repository.loadProfile(titleId).config.overlayScale, 0.001f)
    }

    @Test
    fun aChangeAfterAReleaseIsAnOverrideAgainAndTheOtherWayRound() {
        val executor = Executors.newSingleThreadExecutor()
        val writes = mutableListOf<Pair<Set<String>, Set<String>>>()
        val firstStarted = CountDownLatch(1)
        val release = CountDownLatch(1)
        val done = CountDownLatch(2)
        val queue = ProfileWriteQueue(CoroutineScope(SupervisorJob()), executor.asCoroutineDispatcher()) { _, changed, released ->
            synchronized(writes) { writes += changed to released }
            firstStarted.countDown()
            release.await(5, TimeUnit.SECONDS)
            done.countDown()
        }
        queue.submit(VitaCoreConfig(), setOf("frameLimit"))
        assertTrue(firstStarted.await(5, TimeUnit.SECONDS))
        queue.submit(VitaCoreConfig(), setOf("overlayScale", "vSync"))
        queue.submit(VitaCoreConfig(), emptySet(), released = setOf("overlayScale", "overlayOpacity"))
        queue.submit(VitaCoreConfig(), setOf("overlayOpacity"))
        release.countDown()
        assertTrue(done.await(5, TimeUnit.SECONDS))
        executor.shutdown()
        assertEquals(setOf("vSync", "overlayOpacity") to setOf("overlayScale"), writes[1])
    }

    @Test
    fun writeQueueCoalescesChangesAndNeverBlocksTheCaller() {
        val executor = Executors.newSingleThreadExecutor()
        val writes = mutableListOf<Pair<VitaCoreConfig, Set<String>>>()
        val firstStarted = CountDownLatch(1)
        val release = CountDownLatch(1)
        val done = CountDownLatch(2)
        val queue = ProfileWriteQueue(CoroutineScope(SupervisorJob()), executor.asCoroutineDispatcher()) { config, changed, _ ->
            synchronized(writes) { writes += config to changed }
            firstStarted.countDown()
            release.await(5, TimeUnit.SECONDS)
            done.countDown()
        }
        queue.submit(VitaCoreConfig(frameLimit = 30), setOf("frameLimit"))
        assertTrue(firstStarted.await(5, TimeUnit.SECONDS))
        // submitted while the first write is still running: returns at once, merged into one follow-up write
        queue.submit(VitaCoreConfig(audioVolume = 10), setOf("audioVolume"))
        queue.submit(VitaCoreConfig(audioVolume = 20), setOf("audioVolume", "aspectRatio"))
        queue.submit(VitaCoreConfig(), emptySet()) // nothing changed: ignored
        release.countDown()
        assertTrue(done.await(5, TimeUnit.SECONDS))
        executor.shutdown()
        assertEquals(2, writes.size)
        assertEquals(20, writes[1].first.audioVolume)
        assertEquals(setOf("audioVolume", "aspectRatio"), writes[1].second)
    }
}
