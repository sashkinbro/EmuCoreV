package com.sbro.emucorev.core

import com.sbro.emucorev.BuildConfig
import java.nio.file.Files
import java.nio.file.Path
import kotlin.io.path.readText
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/**
 * The app omits every key whose value equals its default, so the native core falls back to ITS default for it:
 * both sides must agree. Parses config.h (the CONFIG_* option lists) and util/system.h (the enums behind sys-lang
 * and sys-button) and compares them with NativeCoreConfigDefaults and VitaCoreConfig().
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class VitaCoreConfigDefaultsParityTest {
    private val app: Path = sequenceOf(Path.of(System.getProperty("user.dir")), Path.of(System.getProperty("user.dir"), "app"))
        .first { Files.isDirectory(it.resolve("src/main")) }
    private val core = app.resolve("src/main/cpp/emucorev/ECV/ECV")
    private val configHeader = core.resolve("config/include/config/config.h").readText()
    private val systemHeader = core.resolve("util/include/util/system.h").readText()

    private fun enumValues(enumName: String): Map<String, Int> {
        val body = systemHeader.substringAfter("enum $enumName {").substringBefore("};")
        return body.split(',').map { it.substringBefore('=').trim() }.filter { it.isNotEmpty() && !it.endsWith("MAX_VALUE") }
            .withIndex().associate { (index, name) -> name to index }
    }

    private val symbols: Map<String, String> by lazy {
        (enumValues("SceSystemParamLang") + enumValues("SceSystemParamEnterButtonAssign") +
            enumValues("SceSystemParamDateFormat") + enumValues("SceSystemParamTimeFormat"))
            .mapValues { it.value.toString() } + mapOf(
            "ModulesMode::AUTOMATIC" to "0", "JPEG" to "1", "UPDATE_STARTUP_OFF" to "0",
            "CONFIG_DEFAULT_LOG_LEVEL" to (if (BuildConfig.DEBUG) "3" else "6")
        )
    }

    private fun normalize(type: String, raw: String): String {
        val value = raw.trim()
        Regex("""(?:static_cast<int>\((.+)\)|\(int\)(.+))""").matchEntire(value)?.let { match ->
            return symbols.getValue((match.groupValues[1].ifEmpty { match.groupValues[2] }).trim())
        }
        symbols[value]?.let { return it }
        return when {
            value.startsWith("PhysicalKeyCode::") -> value.removePrefix("PhysicalKeyCode::")
            value.startsWith("\"") -> value.trim('"')
            value == "std::string{}" -> ""
            type == "int" && value == "false" -> "0"
            type == "float" -> value.removeSuffix("f").toDouble().let { if (it % 1.0 == 0.0) it.toLong().toString() else it.toString() }
            value.startsWith("0x") -> value.removePrefix("0x").toLong(16).toString()
            else -> value
        }
    }

    /** key to default of every scalar option in a CONFIG_* list macro of config.h. */
    private fun headerOptions(macro: String): Map<String, String> {
        val body = configHeader.substringAfter("#define $macro(code)").let { rest ->
            rest.lineSequence().takeWhile { it.trimEnd().endsWith("\\") || it.contains("code(") }.joinToString("\n")
        }
        return Regex("""code\(([^,]+), "([^"]+)", (.+?), \w+\)""").findAll(body)
            .associate { it.groupValues[2] to normalize(it.groupValues[1].trim(), it.groupValues[3]) }
    }

    @Test
    fun theDefaultsTableMatchesConfigH() {
        val header = headerOptions("CONFIG_INDIVIDUAL") + headerOptions("CONFIG_KEYBOARD")
        assertEquals(header, NativeCoreConfigDefaults.defaults)
        assertTrue(configHeader.contains("#ifndef NDEBUG\n#define CONFIG_DEBUG_ONLY(code)"))
        val debugBlock = configHeader.substringAfter("#define CONFIG_DEBUG_ONLY(code)").substringBefore("#else")
        val debugOnly = Regex("""code\(([^,]+), "([^"]+)", (.+?), \w+\)""").findAll(debugBlock)
            .associate { it.groupValues[2] to normalize(it.groupValues[1].trim(), it.groupValues[3]) }
        assertEquals(debugOnly, NativeCoreConfigDefaults.debugOnlyDefaults)
        val vectors = Regex("""code\([^"]+"([^"]+)"""").findAll(configHeader.substringAfter("#define CONFIG_VECTOR(code)")
            .substringBefore("// Parent macro")).map { it.groupValues[1] }.toSet()
        assertEquals(vectors, NativeCoreConfigDefaults.sequenceKeys)
    }

    @Test
    fun nativeDefaultsEqualKotlinDefaultsForEverySharedKey() {
        // what the app writes for a default config, before dropping the defaults (every managed key, encoded)
        val repository = VitaCoreConfigRepository::class.java
        val encode = repository.getDeclaredMethod("encode", VitaCoreConfig::class.java).apply { isAccessible = true }
        val normalize = repository.getDeclaredMethod("normalizeForBuild", VitaCoreConfig::class.java).apply { isAccessible = true }
        val instance = VitaCoreConfigRepository(org.robolectric.RuntimeEnvironment.getApplication())
        @Suppress("UNCHECKED_CAST")
        val kotlinDefaults = encode.invoke(instance, normalize.invoke(instance, VitaCoreConfig())) as Map<String, String>
        val shared = kotlinDefaults.keys - VitaCoreConfigRepository.APP_ONLY_KEYS
        assertTrue(shared.size > 40)
        shared.forEach { key ->
            val native = NativeCoreConfigDefaults.defaults[key]
            assertTrue("$key is not a native option", native != null)
            assertTrue("$key: app default ${kotlinDefaults[key]} != core default $native",
                NativeCoreConfigDefaults.sameValue(kotlinDefaults.getValue(key), native!!))
        }
    }

    @Test
    fun systemLanguageAndEnterButtonChoicesUseTheCoreEnums() {
        val languages = enumValues("SceSystemParamLang")
        val screen = app.resolve("src/main/java/com/sbro/emucorev/ui/settings/SettingsTabContent.kt").readText()
        val labels = Regex("""VitaSystemLanguageOption\((\d+), "([^"]+)"""").findAll(screen)
            .associate { it.groupValues[2] to it.groupValues[1].toInt() }
        val expected = mapOf(
            "日本語" to "JAPANESE", "English (United States)" to "ENGLISH_US", "Francais" to "FRENCH", "Espanol" to "SPANISH",
            "Deutsch" to "GERMAN", "Italiano" to "ITALIAN", "Nederlands" to "DUTCH", "Portugues (Portugal)" to "PORTUGUESE_PT",
            "Русский" to "RUSSIAN", "Korean" to "KOREAN", "繁體中文" to "CHINESE_T", "简体中文" to "CHINESE_S",
            "Suomi" to "FINNISH", "Svenska" to "SWEDISH", "Dansk" to "DANISH", "Norsk" to "NORWEGIAN", "Polski" to "POLISH",
            "Portugues (Brasil)" to "PORTUGUESE_BR", "English (United Kingdom)" to "ENGLISH_GB", "Turkce" to "TURKISH"
        )
        assertEquals(expected.keys, labels.keys)
        expected.forEach { (label, name) ->
            assertEquals(label, languages.getValue("SCE_SYSTEM_PARAM_LANG_$name"), labels.getValue(label))
        }
        val buttons = enumValues("SceSystemParamEnterButtonAssign")
        assertTrue(screen.contains("ButtonChip(${buttons.getValue("SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS")}, stringResource(R.string.settings_confirm_cross)"))
        assertTrue(screen.contains("ButtonChip(${buttons.getValue("SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE")}, stringResource(R.string.settings_confirm_circle)"))
    }
}
