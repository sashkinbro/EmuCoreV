// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

package com.sbro.emucorev.core

import android.content.Context
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.CustomizationPreferences
import java.io.File
import java.lang.reflect.Field
import java.lang.reflect.Modifier
import kotlin.random.Random
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/**
 * Every single setting on its whole way: general settings, a game without a profile, a game with a value of its own,
 * and back to "Auto". A new field of VitaCoreConfig is checked by itself, or the test asks for a value to try.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class EverySettingReachesEveryGameTest {
    private lateinit var context: Context
    private lateinit var configDirectory: File
    private val plain = "PCSE00101"
    private val own = "PCSE00102"

    /** Another valid value for every setting that is not a switch. */
    private val others: Map<String, Any> = mapOf(
        "resolutionMultiplier" to 2f, "msaaSamples" to 4, "memoryMapping" to "double-buffer",
        "screenFilter" to "FSR", "frameGeneration" to "quality", "anisotropicFiltering" to 8, "overlayScale" to 1.3f,
        "overlayOpacity" to 50, "touchHapticsPreset" to 3, "touchHapticsStrength" to 80, "gyroMode" to 1,
        "gyroSensitivity" to 150, "gyroSmoothing" to 20, "analogMultiplier" to 1.5f, "gamepadDeadzone" to 0.2f,
        "gamepadTriggerThreshold" to 0.3f, "gamepadButtonProfile" to VitaCoreConfig.GAMEPAD_PROFILE_NINTENDO_FACE,
        "gamepadVibrationStrength" to 40, "gamepadLeftStickNegativeDeadzone" to 10, "gamepadRightStickNegativeDeadzone" to 11,
        "gamepadLeftStickAntiDeadzone" to 12, "gamepadRightStickAntiDeadzone" to 13, "gamepadLeftStickCurve" to 150,
        "gamepadRightStickCurve" to 160, "aspectRatio" to "4-3", "frameLimit" to 30, "audioVolume" to 40,
        "micGainPercent" to 200, "micInputDevice" to "15:Microphone", "sysButton" to 0, "sysLang" to 2, "logLevel" to 2,
        "fileLoadingDelay" to 5, "frontCameraType" to 1, "frontCameraId" to "1", "frontCameraImage" to "/a.png",
        "frontCameraColor" to 0xFF112233L, "backCameraType" to 1, "backCameraId" to "2", "backCameraImage" to "/b.png",
        "backCameraColor" to 0xFF332211L, "screenshotFormat" to VitaCoreConfig.SCREENSHOT_FORMAT_PNG
    )

    /** Not plain values: the driver has a mode of its own and the bindings of the buttons are merged one by one. */
    private val ownRules = setOf("customDriverName", "gamepadBindings")

    /** One value for all games: neither the game manager nor the menu of the game offers them for a single game. */
    private val generalOnly = setOf(
        "logCompatWarn", "archiveLog", "logLevel", "disableMotion", "httpEnable", "enableCheats", "screenshotFormat",
        "frontCameraType", "frontCameraId", "frontCameraImage", "frontCameraColor",
        "backCameraType", "backCameraId", "backCameraImage", "backCameraColor"
    )

    private val fields: List<Field> = VitaCoreConfig::class.java.declaredFields
        .filter { !Modifier.isStatic(it.modifiers) && !it.isSynthetic && it.name !in ownRules }.onEach { it.isAccessible = true }
    private val perGame = fields.filter { it.name !in generalOnly }

    private fun other(field: Field): Any = when (val value = field.get(VitaCoreConfig())) {
        is Boolean -> !value
        else -> others[field.name] ?: error("Give ${field.name} a second value to try")
    }

    private fun with(config: VitaCoreConfig, field: Field, value: Any?) = config.copy().also { field.set(it, value) }
    private fun general() = VitaCoreConfigRepository(context).ensureDefaultsPersisted()
    private fun game(title: String) = VitaGameSettingsRepository(context).loadEffective(title)
    private fun clean() {
        configDirectory.deleteRecursively()
        File(configDirectory.parentFile, "config.yml").delete()
        context.getSharedPreferences("emucorev_ui_config", Context.MODE_PRIVATE).edit().clear().commit()
    }

    @Before fun setUp() {
        context = RuntimeEnvironment.getApplication()
        configDirectory = File(EmulatorStorage.runtimeRoot(context), "config")
        clean()
    }

    @After fun tearDown() = clean()

    /** All faults at once, so that one run names every setting that is lost on the way. */
    private fun everySetting(of: List<Field> = fields, check: (Field, Any) -> Unit) {
        val faults = of.mapNotNull { field ->
            clean()
            runCatching { check(field, other(field)) }.exceptionOrNull()?.let { "${field.name}: ${it.message}" }
        }
        assertTrue(faults.joinToString("\n", "\n"), faults.isEmpty())
    }

    @Test fun aGeneralSettingReachesTheGameWithoutAProfile() = everySetting { field, value ->
        VitaCoreConfigRepository(context).save(with(general(), field, value))
        assertEquals(value, field.get(general()))
        assertEquals(value, field.get(game(plain)))
    }

    @Test fun aGeneralSettingReachesTheGameThatHasAnotherValueOfItsOwn() = everySetting { field, value ->
        val pinned = fields.first { it.name == if (field.name == "vSync") "pstvMode" else "vSync" }
        VitaGameSettingsRepository(context).saveOverrides(own, with(game(own), pinned, other(pinned)), setOf(pinned.name))
        VitaCoreConfigRepository(context).save(with(general(), field, value))
        assertEquals(value, field.get(game(own)))
        assertEquals(other(pinned), pinned.get(game(own)))
    }

    @Test fun aValueOfTheGameStaysInTheGameAndGoesNowhereElse() = everySetting(perGame) { field, value ->
        val usual = field.get(general())
        VitaGameSettingsRepository(context).saveOverrides(own, with(game(own), field, value), setOf(field.name))
        assertEquals(value, field.get(game(own)))
        assertEquals("the general settings", usual, field.get(general()))
        assertEquals("another game", usual, field.get(game(plain)))
        assertEquals("the other settings of the game", with(general(), field, value), game(own))
        VitaCoreConfigRepository(context).save(with(general(), field, value))
        VitaCoreConfigRepository(context).save(with(general(), field, usual))
        assertEquals("after a change of the general settings", value, field.get(game(own)))
    }

    @Test fun autoGivesTheGameTheGeneralValueAgain() = everySetting(perGame) { field, value ->
        val repository = VitaGameSettingsRepository(context); val usual = field.get(general())
        repository.saveOverrides(own, with(game(own), field, value), setOf(field.name))
        repository.saveOverrides(own, with(game(own), field, usual), emptySet(), released = setOf(field.name))
        assertEquals(usual, field.get(game(own)))
        VitaCoreConfigRepository(context).save(with(general(), field, value))
        assertEquals("a later change of the general settings", value, field.get(game(own)))
    }

    /** The game manager and the menu of the game: changed and changed back is not a value of its own any more. */
    @Test fun whatIsSetBackToTheGeneralValueFollowsItAgain() = everySetting(perGame.filter { it.name != "frameGeneration" }) { field, value ->
        val usual = field.get(general())
        for (menu in listOf(false, true)) {
            fun edit(to: Any?) {
                val games = VitaGameSettingsRepository(context); val config = with(game(own), field, to)
                if (menu) games.saveOverrides(own, config, setOf(field.name)) else games.saveProfile(own, config, null, null, setOf(field.name))
            }
            edit(value); assertEquals(value, field.get(game(own)))
            edit(usual); assertEquals(usual, field.get(game(own)))
            VitaCoreConfigRepository(context).save(with(general(), field, value))
            assertEquals("menu $menu", value, field.get(game(own)))
            VitaCoreConfigRepository(context).save(with(general(), field, usual))
        }
    }

    @Test fun anEditorThatIsOutOfDateChangesOnlyWhatWasTouched() = everySetting(perGame.filter { it.name != "vSync" }) { field, value ->
        val stale = game(own)
        VitaCoreConfigRepository(context).save(with(general(), field, value))
        VitaGameSettingsRepository(context).saveProfile(own, stale.copy(vSync = false), null, null, setOf("vSync"))
        assertEquals(value, field.get(game(own)))
        assertEquals(false, game(own).vSync)
        assertEquals(setOf("vSync"), VitaGameSettingsRepository(context).loadProfile(own).overrides)
    }

    @Test fun aResetGivesTheGameEveryGeneralValue() {
        val all = perGame.fold(general()) { config, field -> with(config, field, other(field)) }
        VitaGameSettingsRepository(context).saveOverrides(own, all, perGame.map { it.name }.toSet())
        assertEquals(all, game(own))
        VitaGameSettingsRepository(context).reset(own)
        assertEquals(general(), game(own))
    }

    /** The picture of a camera is in the test after this one: a backup with a picture that is gone goes back to the real camera. */
    @Test fun aBackupBringsBackEverySettingOfTheAppAndOfTheGame() = everySetting(
        fields.filter { it.name !in setOf("frontCameraType", "frontCameraImage", "backCameraType", "backCameraImage") }
    ) { field, value ->
        val games = VitaGameSettingsRepository(context); val backup = SettingsBackupRepository(
            context, AppPreferences(context), VitaCoreConfigRepository(context), CustomizationPreferences(context))
        val usual = field.get(general())
        VitaCoreConfigRepository(context).save(with(general(), field, value))
        if (field in perGame) games.saveOverrides(own, with(game(own), field, usual), setOf(field.name) ).also {
            games.setFrameGeneration(own, null)
        }
        val saved = backup.exportJson().toString(); val before = game(own); val profiles = games.exportAll()
        clean()
        val _ = backup.restoreJson(JSONObject(saved), applyApp = false, applyCore = true, applyCustomization = false)
        games.importAll(profiles, VitaCoreConfigRepository.CONFIG_SCHEMA_VERSION)
        assertEquals("general", value, field.get(general()))
        assertEquals("the game", field.get(before), field.get(game(own)))
    }

    /** Names of devices, drivers and pictures as people and factories give them. Written again and again they stay the same. */
    @Test fun aNameWithAnySignsStaysAsItIs() {
        val names = listOf("15:Bob \"The Mic\"", "\"quoted\"", "back\\slash\\", "C:\\new\\table", "it's", "'single'", "# no comment", "a # b",
            "- dash", "-5", "{x}", "@home", "100%", "%TAG", "* star", "камера: фото №1", "写真.png", "a: b: c", "true", "1.50", "ends:")
        for (name in names) {
            clean()
            repeat(3) {
                VitaCoreConfigRepository(context).save(general().copy(frontCameraId = name, micInputDevice = name, customDriverName = name))
            }
            for (config in listOf(general(), game(plain))) {
                assertEquals(name, config.frontCameraId); assertEquals(name, config.micInputDevice); assertEquals(name, config.customDriverName)
            }
            VitaGameSettingsRepository(context).saveOverrides(own, game(own).copy(micInputDevice = "$name 2"), setOf("micInputDevice"))
            assertEquals("$name 2", game(own).micInputDevice)
        }
    }

    @Test fun aBackupBringsBackThePictureOfACameraAsLongAsItIsThere() {
        val picture = File(context.filesDir, "camera.png").apply { parentFile!!.mkdirs(); writeBytes(ByteArray(8)) }
        val backup = SettingsBackupRepository(context, AppPreferences(context), VitaCoreConfigRepository(context), CustomizationPreferences(context))
        VitaCoreConfigRepository(context).save(general().copy(frontCameraType = 1, frontCameraImage = picture.path, backCameraType = 1, backCameraImage = picture.path))
        val saved = backup.exportJson().toString(); val before = general()
        clean()
        assertEquals(before, backup.restoreJson(JSONObject(saved), applyApp = false, applyCore = true, applyCustomization = false))
        assertEquals(before, general())
        picture.delete(); clean()
        assertEquals(VitaCoreConfig().frontCameraType, backup.restoreJson(JSONObject(saved), applyApp = false, applyCore = true, applyCustomization = false).frontCameraType)
    }

    /** What a player does in any order, against the plain rule: the value of the game if it has one, else the general one. */
    @Test fun anyOrderOfChangesGivesTheValueThatIsExpected() {
        val titles = listOf(plain, own, "PCSB00106")
        val perGame = perGame.filter { it.name != "logActiveShaders" } // a debug build changes the level of the log with it
        for (seed in 1..6) {
            clean(); val random = Random(seed); val steps = ArrayList<String>()
            var wanted = general(); val pinned = titles.associateWith { mutableMapOf<Field, Any?>() }
            repeat(60) {
                val title = titles[random.nextInt(titles.size)]; val field = perGame[random.nextInt(perGame.size)]
                val value = if (random.nextBoolean()) other(field) else field.get(VitaCoreConfig())
                val games = VitaGameSettingsRepository(context); val auto = field.name == "frameGeneration"
                when (random.nextInt(8)) {
                    0, 1, 2 -> {
                        steps += "general ${field.name}=$value"
                        wanted = with(wanted, field, value); VitaCoreConfigRepository(context).save(with(general(), field, value))
                    }
                    3, 4 -> {
                        steps += "menu $title ${field.name}=$value"
                        games.saveOverrides(title, with(game(title), field, value), setOf(field.name))
                        if (value != field.get(wanted) || auto) pinned.getValue(title)[field] = value else pinned.getValue(title).remove(field)
                    }
                    5 -> {
                        steps += "manager $title ${field.name}=$value"
                        games.saveProfile(title, with(game(title), field, value), null, null, setOf(field.name))
                        if (value != field.get(wanted) || auto) pinned.getValue(title)[field] = value else pinned.getValue(title).remove(field)
                    }
                    6 -> {
                        steps += "auto $title ${field.name}"
                        games.saveOverrides(title, with(game(title), field, field.get(wanted)), emptySet(), setOf(field.name))
                        pinned.getValue(title).remove(field)
                    }
                    else -> if (random.nextInt(4) == 0) { steps += "reset $title"; games.reset(title); pinned.getValue(title).clear() }
                    else { steps += "start $title"; games.syncEffectiveDriverForLaunch(title) }
                }
                val story = { "seed $seed: " + steps.takeLast(12).joinToString("; ") }
                assertEquals(story(), wanted, general())
                for (t in titles) assertEquals(story(), pinned.getValue(t).entries.fold(wanted) { c, (f, v) -> with(c, f, v) }, game(t))
            }
        }
    }

    /** A setting offered for a single game that cannot be stored for one would be lost without a word. */
    @Test fun theGameManagerOffersOnlyWhatAGameCanHave() {
        val sources = listOf("ui/gamemanager/GameManagerScreen.kt", "ui/gamemanager/GameManagerViewModel.kt", "ui/emulation/EmulationOverlay.kt")
            .associateWith { name -> sequenceOf("src/main/java", "app/src/main/java").map { File("$it/com/sbro/emucorev/$name") }.first { it.isFile }.readText() }
        val edits = sources.flatMap { (name, text) ->
            Regex("""(?:onUpdate|persistConfig|updateSelected)\s*\{\s*(?:\w+\s*->\s*)?\w+\.copy\((\w+) =""").findAll(text).map { name to it.groupValues[1] }
        }
        assertTrue("found only ${edits.size}", edits.size > 40)
        for ((name, field) in edits) assertTrue("$name: $field", field in ownRules || perGame.any { it.name == field })
    }

    @Test fun theButtonsOnTheScreenDoNotVibrateByDefault() {
        assertEquals(false, general().touchHaptics)
        assertEquals(false, game(plain).touchHaptics)
    }
}
