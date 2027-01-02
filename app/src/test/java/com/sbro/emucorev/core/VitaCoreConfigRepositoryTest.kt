package com.sbro.emucorev.core

import android.content.Context
import com.sbro.emucorev.BuildConfig
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.CustomizationPreferences
import java.io.File
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeFalse
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class VitaCoreConfigRepositoryTest {
    private lateinit var context: Context
    private lateinit var configFile: File
    private val prefs get() = context.getSharedPreferences("emucorev_ui_config", Context.MODE_PRIVATE)

    @Before
    fun setUp() {
        context = RuntimeEnvironment.getApplication()
        // Application.onCreate persists defaults on a worker thread; let it finish first.
        AppStartup.awaitReady()
        configFile = File(EmulatorStorage.runtimeRoot(context), "config.yml")
        configFile.delete()
        prefs.edit().clear().commit()
    }

    @After
    fun tearDown() {
        configFile.delete()
        prefs.edit().clear().commit()
    }

    private fun fileKeys(): Set<String> = configFile.readLines()
        .filter { ":" in it && !it.startsWith("#") }
        .map { it.substringBefore(':').trim() }
        .toSet()

    @Test
    fun onlyUserSetKeysArePersistedAndOnlyAppOnlyKeysAreMirrored() {
        val repository = VitaCoreConfigRepository(context)
        repository.save(VitaCoreConfig(resolutionMultiplier = 2f, touchHaptics = true))
        assertEquals(setOf("resolution-multiplier", "touch-haptics", "config-schema-version"), fileKeys())
        assertEquals(setOf("touch-haptics", "config-schema-version"), prefs.all.keys)

        // the native core rewrites config.yml without the EmuCoreV-only keys: the mirror keeps them
        configFile.writeText("resolution-multiplier: 2\n")
        val loaded = VitaCoreConfigRepository(context).load()
        assertEquals(2f, loaded.resolutionMultiplier)
        assertTrue(loaded.touchHaptics)
    }

    @Test
    fun memoryMappingAndQuarterScaleFollowTheGameProfile() {
        val global = VitaCoreConfigRepository(context)
        val games = VitaGameSettingsRepository(context)
        val title = "PCSE00999"
        assertEquals("page-table", global.ensureDefaultsPersisted().memoryMapping)
        global.save(global.load().copy(memoryMapping = "double-buffer", screenFilter = "FXAA"))
        val original = games.loadEffective(title)
        assertEquals("double-buffer", original.memoryMapping)
        games.save(title, original.copy(memoryMapping = "disabled", resolutionMultiplier = 0.75f, screenFilter = "Bicubic"))
        val effective = games.loadEffective(title)
        assertEquals("disabled", effective.memoryMapping)
        assertEquals(0.75f, effective.resolutionMultiplier)
        assertEquals("Bicubic", effective.screenFilter)
        assertEquals("double-buffer", global.load().memoryMapping)
        assertEquals("FXAA", global.load().screenFilter)
    }

    @Test
    fun deletingConfigYmlReallyResetsCoreKeys() {
        val repository = VitaCoreConfigRepository(context)
        repository.save(VitaCoreConfig(resolutionMultiplier = 3f, asyncPipelineCompilation = true, gyroMode = VitaCoreConfig.GYRO_MODE_AIM))
        configFile.delete()
        val config = repository.ensureDefaultsPersisted()
        assertEquals(1f, config.resolutionMultiplier)
        assertFalse(config.asyncPipelineCompilation)
        assertEquals(VitaCoreConfig.GYRO_MODE_AIM, config.gyroMode)
    }

    @Test
    fun staleSchema8ConfigKeepsOnlyChoicesAndResetsRendererAccuracyDebugKeys() {
        // what an older build left behind: every key written, every key mirrored, plus knobs that no longer exist
        configFile.writeText(
            """
            config-schema-version: 8
            backend-renderer: OpenGL
            async-pipeline-compilation: false
            cpu-pool-size: 4
            log-level: 0
            resolution-multiplier: 2
            v-sync: true
            screen-filter: Bilinear
            fps-hack: true
            turbo-mode: true
            memory-mapping: page-table
            guest-cores: 3
            disable-surface-sync: true
            surface-sync-clamp-rt: false
            some-unknown-key: 7
            user-id: 00
            gdbstub: false
            """.trimIndent()
        )
        prefs.edit().putString("config-schema-version", "8").putString("export-as-png", "false")
            .putString("gamepad-swap-sticks", "true").putString("audio-volume", "40").commit()

        val config = VitaCoreConfigRepository(context).ensureDefaultsPersisted()
        assertFalse(config.asyncPipelineCompilation)
        assertTrue(config.exportAsPng)
        assertEquals(2f, config.resolutionMultiplier)
        assertTrue(config.gamepadSwapSticks)
        assertEquals(40, config.audioVolume)
        assertEquals(
            setOf("resolution-multiplier", "gamepad-swap-sticks", "audio-volume", "user-id", "config-schema-version"),
            fileKeys()
        )
        assertEquals(setOf("gamepad-swap-sticks", "config-schema-version"), prefs.all.keys)
        assertEquals("9", prefs.getString("config-schema-version", null))

        // the migration runs once: a later explicit choice survives
        VitaCoreConfigRepository(context).save(config.copy(asyncPipelineCompilation = true))
        assertTrue(VitaCoreConfigRepository(context).ensureDefaultsPersisted().asyncPipelineCompilation)
    }

    @Test
    fun oldOpenGlRendererKeysAreDroppedOnLoadAndNeverWrittenBack() {
        // the OpenGL renderer is gone: Vulkan is the only renderer, an old OpenGL choice is silently ignored
        configFile.writeText(
            "config-schema-version: 9\nbackend-renderer: OpenGL\nuse-angle: true\ntexture-cache: false\nresolution-multiplier: 2\n"
        )
        prefs.edit().putString("config-schema-version", "9").putString("backend-renderer", "OpenGL").commit()
        assertTrue(VitaCoreConfigRepository.RETIRED_KEYS.containsAll(listOf("backend-renderer", "use-angle", "texture-cache")))

        val config = VitaCoreConfigRepository(context).ensureDefaultsPersisted()
        assertEquals(2f, config.resolutionMultiplier)
        assertEquals(setOf("resolution-multiplier", "config-schema-version"), fileKeys())
        assertFalse(configFile.readText().contains("OpenGL"))
        assertFalse(prefs.all.containsKey("backend-renderer"))

        // saving again does not bring them back
        VitaCoreConfigRepository(context).save(config.copy(touchHaptics = true))
        assertEquals(setOf("resolution-multiplier", "touch-haptics", "config-schema-version"), fileKeys())
    }

    @Test
    fun unknownKeysAreDroppedOnLoadAtTheCurrentSchema() {
        configFile.writeText("config-schema-version: 9\nfps-hack: true\ndisable-programmable-blending: true\nresolution-multiplier: 2\n")
        prefs.edit().putString("config-schema-version", "9").commit()
        VitaCoreConfigRepository(context).ensureDefaultsPersisted()
        assertEquals(setOf("resolution-multiplier", "config-schema-version"), fileKeys())
    }

    @Test
    fun retiredOptionsAreDroppedOnLoadAndNeverWrittenBack() {
        // options a current-schema build still wrote before they were removed from the settings
        configFile.writeText(
            """
            config-schema-version: 9
            show-shader-cache-warn: false
            show-welcome: false
            warn-missing-firmware: false
            boot-apps-full-screen: true
            cpu-pool-size: 4
            fullscreen_hd_res_pixel_perfect: true
            bgm-volume: 30
            resolution-multiplier: 2
            """.trimIndent()
        )
        prefs.edit().putString("config-schema-version", "9").putString("bgm-volume", "30").commit()

        val config = VitaCoreConfigRepository(context).ensureDefaultsPersisted()
        assertEquals(2f, config.resolutionMultiplier)
        assertEquals(setOf("resolution-multiplier", "config-schema-version"), fileKeys())
        assertEquals(setOf("config-schema-version"), prefs.all.keys)

        // a native rewrite that brings one back is dropped again by the next load and save
        configFile.appendText("cpu-pool-size: 4\nshow-welcome: false\n")
        val repository = VitaCoreConfigRepository(context)
        repository.save(repository.load())
        assertEquals(setOf("resolution-multiplier", "config-schema-version"), fileKeys())
    }

    @Test
    fun oldBackupWithRetiredOptionsRestoresCleanly() {
        val backup = SettingsBackupRepository(context, AppPreferences(context), VitaCoreConfigRepository(context), CustomizationPreferences(context))
        val old = JSONObject().put("format", 1).put("configSchemaVersion", VitaCoreConfigRepository.CONFIG_SCHEMA_VERSION)
            .put("core", JSONObject().put("cpuPoolSize", 4).put("showShaderCacheWarn", false).put("showWelcome", false)
                .put("warnMissingFirmware", false).put("bootAppsFullScreen", true).put("fullscreenHdResPixelPerfect", true)
                .put("bgmVolume", 30).put("resolutionMultiplier", 2.0))
        val restored = backup.restoreJson(old, applyApp = false, applyCore = true, applyCustomization = false)
        assertEquals(2f, restored.resolutionMultiplier)
        assertEquals(setOf("resolution-multiplier", "config-schema-version"), fileKeys())
    }

    @Test
    fun coreUpdateKeepsDisplayAndInputChoicesButResetsRendererKeys() {
        val repository = VitaCoreConfigRepository(context)
        repository.save(VitaCoreConfig(asyncPipelineCompilation = true, resolutionMultiplier = 2f, touchHaptics = true))
        var cleared = false
        val config = repository.resetAfterCoreUpdate { cleared = configFile.delete() }
        assertTrue(cleared)
        assertFalse(config.asyncPipelineCompilation)
        assertEquals(2f, config.resolutionMultiplier)
        assertTrue(config.touchHaptics)
        assertEquals(setOf("resolution-multiplier", "touch-haptics", "config-schema-version"), fileKeys())
    }

    @Test
    fun theOldStretchSwitchBecomesAProportionInTheFileTheCoreReads() {
        configFile.writeText("config-schema-version: ${VitaCoreConfigRepository.CONFIG_SCHEMA_VERSION}\nstretch_the_display_area: true\n")
        assertEquals("stretch", VitaCoreConfigRepository(context).ensureDefaultsPersisted().aspectRatio)
        assertEquals(setOf("aspect-ratio", "config-schema-version"), fileKeys())

        // a choice made since then is not changed back
        configFile.writeText("config-schema-version: ${VitaCoreConfigRepository.CONFIG_SCHEMA_VERSION}\nstretch_the_display_area: true\naspect-ratio: 4-3\n")
        assertEquals("4-3", VitaCoreConfigRepository(context).ensureDefaultsPersisted().aspectRatio)
        configFile.writeText("aspect-ratio: nonsense\n")
        assertEquals("auto", VitaCoreConfigRepository(context).load().aspectRatio)
    }

    @Test
    fun aBackupWithTheOldStretchSwitchIsRestored() {
        val backup = SettingsBackupRepository(context, AppPreferences(context), VitaCoreConfigRepository(context), CustomizationPreferences(context))
        val old = JSONObject().put("format", 1).put("configSchemaVersion", VitaCoreConfigRepository.CONFIG_SCHEMA_VERSION)
            .put("core", JSONObject().put("stretchDisplayArea", true))
        assertEquals("stretch", backup.restoreJson(old, applyApp = false, applyCore = true, applyCustomization = false).aspectRatio)
    }

    @Test
    fun theButtonsOnTheScreenDoNotVibrateUntilTheUserWantsIt() {
        assertFalse(VitaCoreConfigRepository(context).ensureDefaultsPersisted().touchHaptics)
        // an old version wrote every key, this one with the default of that time
        configFile.writeText("config-schema-version: 8\ntouch-haptics: true\nresolution-multiplier: 2\n")
        prefs.edit().clear().commit()
        val migrated = VitaCoreConfigRepository(context).ensureDefaultsPersisted()
        assertFalse(migrated.touchHaptics)
        assertEquals(2f, migrated.resolutionMultiplier)
        // chosen in a version that writes only choices
        configFile.writeText("config-schema-version: ${VitaCoreConfigRepository.CONFIG_SCHEMA_VERSION}\ntouch-haptics: true\n")
        assertTrue(VitaCoreConfigRepository(context).ensureDefaultsPersisted().touchHaptics)
    }

    @Test
    fun oldBackupIsSanitisedAndNewBackupHoldsOnlyChoices() {
        val backup = SettingsBackupRepository(context, AppPreferences(context), VitaCoreConfigRepository(context), CustomizationPreferences(context))
        // a backup written before the schema stamp: every field, including stale renderer and debug values
        val old = JSONObject().put("format", 1).put("core", JSONObject()
            .put("backendRenderer", "OpenGL").put("asyncPipelineCompilation", true).put("resolutionMultiplier", 2.0)
            .put("touchHaptics", true).put("screenFilter", "Bilinear").put("fpsHack", true).put("memoryMapping", "page-table"))
        val restored = backup.restoreJson(old, applyApp = false, applyCore = true, applyCustomization = false)
        assertFalse(restored.asyncPipelineCompilation)
        assertEquals(2f, restored.resolutionMultiplier)
        assertFalse("on was the default then, not a choice", restored.touchHaptics)
        assertEquals(setOf("resolution-multiplier", "config-schema-version"), fileKeys())

        val exported = backup.exportJson()
        assertEquals(VitaCoreConfigRepository.CONFIG_SCHEMA_VERSION, exported.getInt("configSchemaVersion"))
        assertEquals(setOf("resolutionMultiplier"), exported.getJSONObject("core").keys().asSequence().toSet())

        // a current-schema backup keeps an explicit choice; the retired renderer keys are ignored
        exported.getJSONObject("core").put("asyncPipelineCompilation", true).put("backendRenderer", "OpenGL").put("useAngle", true)
        assertTrue(backup.restoreJson(exported, applyApp = false, applyCore = true, applyCustomization = false).asyncPipelineCompilation)
    }

    @Test
    fun restoredPerGameProfilesAreRewrittenAndOldSchemasStopPinningRendererFields() {
        val games = VitaGameSettingsRepository(context)
        val titleId = "PCSE00999"
        val file = games.customConfigFile(titleId)
        file.parentFile!!.mkdirs()
        try {
            file.writeText("""<?xml version="1.0" encoding="utf-8"?>
                <config>
                  <gpu backend-renderer="OpenGL" fps-hack="true" memory-mapping="page-table" resolution-multiplier="2"/>
                  <emucorev gpu-driver-mode="global" user-overrides="backendRenderer,resolutionMultiplier"/>
                </config>""".trimIndent())
            games.sanitizeRestoredProfiles(configSchemaVersion = 0)
            val text = file.readText()
            assertFalse(text, text.contains("fps-hack"))
            assertTrue(text, text.contains("memory-mapping=\"page-table\""))
            val profile = games.loadProfile(titleId)
            assertEquals(setOf("resolutionMultiplier"), profile.overrides)
            assertEquals(2f, profile.config.resolutionMultiplier)
        } finally {
            file.delete()
        }
    }

    @Test
    fun existingDebugValidationDoesNotAloneRewriteCurrentSchemaConfig() {
        assertTrue("This regression exercises the debug build policy", BuildConfig.DEBUG)
        val repository = VitaCoreConfigRepository(context)
        repository.save(VitaCoreConfig(validationLayer = true))
        val before = configFile.readBytes()
        val timestamp = 1_700_000_000_000L
        assertTrue(configFile.setLastModified(timestamp))
        assertTrue(repository.ensureDefaultsPersisted().validationLayer)
        assertTrue("Current debug validation must not trigger an atomic rewrite", before.contentEquals(configFile.readBytes()))
        assertEquals(timestamp, configFile.lastModified())
        assertNull("core keys are never mirrored", prefs.getString("validation-layer", null))
    }

    @Test
    fun defaultsAndLegacySchemaMigrationKeepValidationDisabled() {
        val repository = VitaCoreConfigRepository(context)
        assertFalse(repository.load().validationLayer)
        configFile.writeText("config-schema-version: 0\nvalidation-layer: true\n")
        assertFalse(repository.ensureDefaultsPersisted().validationLayer)
    }

    @Test
    fun releaseBuildDisablesValidationInSavedAndIncomingConfigurations() {
        assumeFalse(BuildConfig.DEBUG)
        val repository = VitaCoreConfigRepository(context)
        repository.save(VitaCoreConfig(validationLayer = true))
        assertFalse(repository.load().validationLayer)
        assertFalse(configFile.readText().contains("validation-layer"))
        configFile.appendText("validation-layer: true\n")
        assertFalse(repository.ensureDefaultsPersisted().validationLayer)
        assertFalse(configFile.readText().contains("validation-layer"))
    }
}
