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
    private val listed = "PCSB00356"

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
        val global = VitaCoreConfigRepository(context)
        assertTrue(global.ensureDefaultsPersisted().highAccuracy)
        global.save(global.load().copy(highAccuracy = false))
        assertTrue(repository.loadEffective(listed).highAccuracy)
        assertFalse(repository.loadEffective("PCSE00002").highAccuracy)
    }

    @Test
    fun theUserCanTurnAListedTitleOffAndOnAgain() {
        val repository = VitaGameSettingsRepository(context)
        val on = repository.loadProfile(listed).config
        repository.saveProfile(listed, on.copy(highAccuracy = false), null)
        assertFalse(repository.loadEffective(listed).highAccuracy)
        assertTrue("highAccuracy" in repository.loadProfile(listed).overrides.orEmpty())
        repository.saveProfile(listed, on, null)
        assertTrue(repository.loadEffective(listed).highAccuracy)
    }

    @Test
    fun anUnrelatedProfileChangeDoesNotPinTheTitleDefault() {
        val repository = VitaGameSettingsRepository(context)
        val config = repository.loadProfile(listed).config
        repository.saveProfile(listed, config.copy(audioVolume = 33), null)
        val overrides = repository.loadProfile(listed).overrides.orEmpty()
        assertEquals(setOf("audioVolume"), overrides)
        assertTrue(repository.loadEffective(listed).highAccuracy)
    }

    @Test
    fun globalOnStaysOnForEveryTitle() {
        val global = VitaCoreConfigRepository(context)
        global.save(global.ensureDefaultsPersisted().copy(highAccuracy = true))
        val repository = VitaGameSettingsRepository(context)
        assertTrue(repository.loadEffective(listed).highAccuracy)
        assertTrue(repository.loadEffective("PCSE00002").highAccuracy)
    }
}
