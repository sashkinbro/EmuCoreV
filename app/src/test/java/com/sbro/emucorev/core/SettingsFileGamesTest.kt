// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.app.Application
import android.net.Uri
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.CustomizationPreferences
import com.sbro.emucorev.data.RetroArchShaderSelectionRepository
import com.sbro.emucorev.data.SaveStateAutomationPreferences
import com.sbro.emucorev.data.SaveStateAutomationSettings
import java.io.ByteArrayOutputStream
import java.io.File
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/** A settings file saved by the user holds what games have of their own. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], application = Application::class)
class SettingsFileGamesTest {
    private val context = RuntimeEnvironment.getApplication()
    private val file = Uri.parse("content://test/settings.json")
    private val customization = CustomizationPreferences(context)
    private val backup = SettingsBackupRepository(context, AppPreferences(context), VitaCoreConfigRepository(context), customization)
    private val games = VitaGameSettingsRepository(context)

    @After fun tearDown() = customization.close()

    private fun setScale(titleId: String, scale: Float) = games.save(titleId, games.loadProfile(titleId).config.copy(resolutionMultiplier = scale))

    private fun scale(titleId: String) = games.loadProfile(titleId).config.resolutionMultiplier

    private fun saved(): String {
        val output = ByteArrayOutputStream()
        shadowOf(context.contentResolver).registerOutputStream(file, output)
        backup.exportTo(file)
        return output.toString("UTF-8")
    }

    private fun restore(text: String) {
        shadowOf(context.contentResolver).registerInputStream(file, text.byteInputStream())
        backup.restoreFrom(file)
    }

    @Test fun gamesComeBackFromTheFile() {
        setScale("PCSB00245", 2f)
        setScale("PCSA00001", 2f)
        val text = saved()
        games.reset("PCSB00245")
        setScale("PCSA00001", 3f)
        setScale("PCSE00002", 3f)
        restore(text)
        assertEquals(listOf(2f, 2f, 3f), listOf("PCSB00245", "PCSA00001", "PCSE00002").map(::scale))
    }

    @Test fun shadersAndAutomaticStatesComeBackFromTheFile() {
        val shaders = RetroArchShaderSelectionRepository(context)
        val preset = File(context.filesDir, "retroarch-shaders/crt/one.slangp").apply { parentFile!!.mkdirs(); writeText("shaders = 0") }
        fun automation() = SaveStateAutomationPreferences(context, "PCSB00245").use { it.current }
        shaders.setGameOverride("PCSB00245", true, preset.path)
        context.getSharedPreferences("retroarch_shader_selection", 0).edit().putFloat(parameter, 1f).commit()
        SaveStateAutomationPreferences(context, "PCSB00245").use { it.setAutoSaveOnExit(true) }
        val text = saved()
        shaders.clearGameOverride("PCSB00245")
        shaders.setGlobal(true, preset.path)
        SaveStateAutomationPreferences(context, "PCSB00245").use { it.reset(); it.setAutoLoadOnStart(true) }
        restore(text)
        assertTrue(shaders.effectiveFor("PCSB00245").enabled)
        assertFalse(shaders.global().enabled)
        assertEquals(1f, context.getSharedPreferences("retroarch_shader_selection", 0).getFloat(parameter, 0f))
        assertEquals(SaveStateAutomationSettings(autoSaveOnExit = true), automation())
        // A value of another type is dropped instead of failing at the start of a game.
        shaders.importJson(JSONObject().put("global.enabled", "yes").put("global.preset", 5).put(parameter, true))
        assertEquals(0, shaders.exportJson().length())
    }

    private val parameter = "game.PCSB00245.params.${"0a".repeat(12)}.scale"

    @Test fun aFileFromAnOlderVersionLeavesGamesAlone() {
        setScale("PCSB00245", 2f)
        restore(JSONObject(saved()).apply { remove("games") }.toString())
        assertEquals(2f, scale("PCSB00245"))
    }

    @Test fun aNameThatIsNotAGameIsNotWritten() {
        restore(JSONObject(saved()).put("games", JSONObject().put("../../evil", "<config/>")).toString())
        assertEquals(emptyMap<String, String>(), games.exportAll())
        assertFalse(context.filesDir.walkTopDown().any { "evil" in it.name })
    }
}
