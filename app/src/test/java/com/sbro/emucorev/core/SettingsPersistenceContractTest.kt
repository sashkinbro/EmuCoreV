package com.sbro.emucorev.core

import java.nio.file.Files
import java.nio.file.Path
import kotlin.io.path.readText
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SettingsPersistenceContractTest {
    @Test
    fun everyGlobalCoreSettingHasSymmetricDecodeEncodeAndKeyCoverage() {
        val source = javaSource("core/VitaCoreConfigRepository.kt")
        val fields = coreFields(source)
        val decodeBlock = source.substringAfter("private fun decode(values: Map<String, String>): VitaCoreConfig {")
            .substringBefore("private fun encode(config: VitaCoreConfig)")
        val decodedFields = Regex("""(?m)^\s*(\w+)\s*=""").findAll(decodeBlock).map { it.groupValues[1] }.toSet()
        val encodeBlock = source.substringAfter("private fun encode(config: VitaCoreConfig)")
            .substringBefore("private fun readKeyValues")
        val encodedFields = Regex("""config\.(\w+)""").findAll(encodeBlock).map { it.groupValues[1] }.toSet()
        val encodedKeys = Regex("""values\["([^"]+)"\]\s*=""").findAll(encodeBlock).map { it.groupValues[1] }.toSet()

        assertEquals("Every VitaCoreConfig field must be decoded", fields, decodedFields.intersect(fields))
        assertEquals(
            "Every user-controlled field must be encoded; two upstream UI flags are intentionally fixed off",
            fields - setOf("showLiveAreaScreen", "checkForUpdates"),
            encodedFields.intersect(fields)
        )
        assertEquals("MANAGED_KEYS must list exactly the encoded keys", encodedKeys, VitaCoreConfigRepository.MANAGED_KEYS)
    }

    @Test
    fun onlyEmuCoreVOnlyKeysAreMirroredAndTheSchemaMarkerSurvivesNativeRewrites() {
        val source = javaSource("core/VitaCoreConfigRepository.kt")
        assertTrue("Schema version must fall back to the SharedPreferences mirror", "prefs.getString(SCHEMA_VERSION_KEY, null)" in source)
        assertTrue(VitaCoreConfigRepository.APP_ONLY_KEYS.none { it in NativeCoreConfigDefaults.defaults })
        assertTrue("touch-haptics" in VitaCoreConfigRepository.APP_ONLY_KEYS)
        assertFalse("resolution-multiplier" in VitaCoreConfigRepository.APP_ONLY_KEYS)
        assertTrue("Retired keys are no longer managed", VitaCoreConfigRepository.RETIRED_KEYS.none { it in VitaCoreConfigRepository.MANAGED_KEYS })
        assertTrue(VitaCoreConfigRepository.SCHEMA_RESET_KEYS.all { it in VitaCoreConfigRepository.MANAGED_KEYS })
    }

    @Test
    fun settingsBackupRoundTripsEveryCoreField() {
        val core = javaSource("core/VitaCoreConfigRepository.kt")
        val backup = javaSource("core/SettingsBackupRepository.kt")
        val fields = Regex("""val\s+(\w+)\s*:""")
            .findAll(core.substringAfter("data class VitaCoreConfig(").substringBefore(") {"))
            .map { it.groupValues[1] }
            .toSet()
        val exportBlock = backup.substringAfter("private fun VitaCoreConfig.toJson()")
            .substringBefore("private fun JSONObject.toVitaCoreConfig")
        val importBlock = backup.substringAfter("private fun JSONObject.toVitaCoreConfig")
            .substringBefore("private fun JSONObject.optFloat")

        fields.forEach { field ->
            assertTrue("Backup export is missing $field", Regex("""\.put\("$field",\s*[^\n]*\b$field\b""").containsMatchIn(exportBlock))
            assertTrue("Backup restore is missing $field", Regex("""(?m)^\s*$field\s*=""").containsMatchIn(importBlock))
        }
    }

    @Test
    fun everyPerGameUiSettingIsReadAndWrittenByTheProfileRepository() {
        val screen = javaSource("ui/gamemanager/GameManagerScreen.kt")
        val repository = javaSource("core/VitaGameSettingsRepository.kt")
        val fields = Regex("""config\.(\w+)""")
            .findAll(screen)
            .map { it.groupValues[1] }
            .toSet()

        fields.forEach { field ->
            val isRead = Regex("""(?m)^\s*$field\s*=""").containsMatchIn(repository) ||
                Regex("""config\.copy\([^)]*\b$field\s*=""").containsMatchIn(repository)
            assertTrue("Per-game profile does not restore $field", isRead)
            assertTrue("Per-game profile does not serialize $field", "config.$field" in repository)
        }
    }

    @Test
    fun nativeShaderPreferencesFlowFromGlobalAndPerGameStorageToRendering() {
        val configHeader = cppSource("emucorev/ECV/ECV/config/include/config/config.h")
        val stateHeader = cppSource("emucorev/ECV/ECV/config/include/config/state.h")
        // per-game profiles read and write every field through the shared table (profile_overrides.h)
        val profileTable = cppSource("emucorev/ECV/ECV/config/include/config/profile_overrides.h")
        val runtime = cppSource("emucorev/src/runtime_bridge.cpp")
        val appInit = cppSource("emucorev/ECV/ECV/app/src/app_init.cpp")
        val nativeConfig = cppSource("emucorev/ECV/ECV/android/jni/native_config.cpp")

        assertTrue("show-compile-shaders must be a serialized global option", "\"show-compile-shaders\"" in configHeader)
        assertTrue("Per-game compile notice must default off", "bool show_compile_shaders = false;" in stateHeader)
        assertTrue("Native custom config must read and write show-compile-shaders", "\"gpu\", \"show-compile-shaders\"" in profileTable)
        // the shader cache warning was drawn only by the desktop GUI, which the Android core does not build
        assertFalse("A per-game profile must not carry the retired cache warning", "show-shader-cache-warn" in profileTable)
        assertTrue("Runtime toggle must update the effective profile", "current.show_compile_shaders =" in runtime)
        assertTrue("Renderer must consume the effective compile-notice value", "r.show_compile_shaders = cc.show_compile_shaders;" in appInit)
        assertTrue("Native config bridge must export the compile-notice value", "config.show_compile_shaders" in nativeConfig)
        assertTrue("Native config bridge must import the compile-notice value", "fields.showCompileShaders" in nativeConfig)
    }

    private fun coreFields(source: String): Set<String> = Regex("""val\s+(\w+)\s*:""")
        .findAll(source.substringAfter("data class VitaCoreConfig(").substringBefore(") {"))
        .map { it.groupValues[1] }
        .toSet()

    private fun javaSource(relative: String): String = appModule()
        .resolve("src/main/java/com/sbro/emucorev")
        .resolve(relative)
        .readText()

    private fun cppSource(relative: String): String = appModule()
        .resolve("src/main/cpp")
        .resolve(relative)
        .readText()

    private fun appModule(): Path {
        val workingDirectory = Path.of(System.getProperty("user.dir"))
        return sequenceOf(workingDirectory, workingDirectory.resolve("app"))
            .firstOrNull { Files.isDirectory(it.resolve("src/main")) }
            ?: error("Unable to locate Android app module from $workingDirectory")
    }
}
