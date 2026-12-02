// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

package com.sbro.emucorev.core

import android.content.Context
import java.io.File
import java.nio.file.Files
import java.nio.file.Path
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

/** The title list is owned by config/title_defaults.h; the effective value follows user override > global > title default. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class TitleDefaultsTest {
    private lateinit var context: Context
    private lateinit var configDirectory: File
    private val tearaway = "PCSA00144"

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

    @Test
    fun theKotlinListMatchesTheNativeHeader() {
        val workingDirectory = Path.of(System.getProperty("user.dir"))
        val app = sequenceOf(workingDirectory, workingDirectory.resolve("app"))
            .firstOrNull { Files.isDirectory(it.resolve("src/main")) } ?: error("app module not found")
        val header = app.resolve("src/main/cpp/emucorev/ECV/ECV/config/include/config/title_defaults.h").toFile().readText()
        val body = header.substringAfter("HIGH_ACCURACY_TITLES[] = {").substringBefore("};")
        val native = Regex("""\"(PCS[A-Z]\d{5})\"""").findAll(body).map { it.groupValues[1] }.toSet()
        assertTrue(native.isNotEmpty())
        assertEquals(native, TitleDefaults.HIGH_ACCURACY_TITLES)
    }

    @Test
    fun aListedTitleIsOnByDefaultAndAnUnlistedOneFollowsGlobal() {
        val repository = VitaGameSettingsRepository(context)
        assertFalse(VitaCoreConfigRepository(context).ensureDefaultsPersisted().highAccuracy)
        assertTrue(repository.loadEffective(tearaway).highAccuracy)
        assertFalse(repository.loadEffective("PCSE00002").highAccuracy)
    }

    @Test
    fun theUserCanTurnAListedTitleOffAndOnAgain() {
        val repository = VitaGameSettingsRepository(context)
        val on = repository.loadProfile(tearaway).config
        repository.saveProfile(tearaway, on.copy(highAccuracy = false), null)
        assertFalse(repository.loadEffective(tearaway).highAccuracy)
        assertTrue("highAccuracy" in repository.loadProfile(tearaway).overrides.orEmpty())
        repository.saveProfile(tearaway, on, null)
        assertTrue(repository.loadEffective(tearaway).highAccuracy)
    }

    @Test
    fun anUnrelatedProfileChangeDoesNotPinTheTitleDefault() {
        val repository = VitaGameSettingsRepository(context)
        val config = repository.loadProfile(tearaway).config
        repository.saveProfile(tearaway, config.copy(audioVolume = 33), null)
        val overrides = repository.loadProfile(tearaway).overrides.orEmpty()
        assertEquals(setOf("audioVolume"), overrides)
        assertTrue(repository.loadEffective(tearaway).highAccuracy)
    }

    @Test
    fun globalOnStaysOnForEveryTitle() {
        val global = VitaCoreConfigRepository(context)
        global.save(global.ensureDefaultsPersisted().copy(highAccuracy = true))
        val repository = VitaGameSettingsRepository(context)
        assertTrue(repository.loadEffective(tearaway).highAccuracy)
        assertTrue(repository.loadEffective("PCSE00002").highAccuracy)
    }
}
