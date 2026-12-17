package com.sbro.emucorev.core

import android.content.Context
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.ControlFeelOverride
import com.sbro.emucorev.data.ControlPreferences
import com.sbro.emucorev.data.CustomizationPreferences
import com.sbro.emucorev.data.InputRemapProfile
import com.sbro.emucorev.data.InputRemapRepository
import com.sbro.emucorev.data.InputRemapStore
import com.sbro.emucorev.data.PadKeys
import kotlinx.coroutines.runBlocking
import org.json.JSONObject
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
import java.io.File

/** The control extras ported from EmuCoreX ride in every settings backup (file, Drive, cloud profile). */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class SettingsBackupControlsTest {
    private lateinit var context: Context
    private lateinit var customization: CustomizationPreferences

    @Before
    fun setUp() {
        context = RuntimeEnvironment.getApplication()
        customization = CustomizationPreferences(context)
        clear()
    }

    @After
    fun tearDown() {
        clear()
        customization.close()
        InputRemapper.resetForTest()
    }

    private fun clear() {
        context.getSharedPreferences(ControlPreferences.PREFS_NAME, Context.MODE_PRIVATE).edit().clear().commit()
        File(context.filesDir, InputRemapRepository.FILE_NAME).delete()
    }

    private fun backup() = SettingsBackupRepository(
        context,
        AppPreferences(context),
        VitaCoreConfigRepository(context),
        customization
    )

    @Test
    fun controlsRemapsAndHandleSettingsRoundTrip() = runBlocking {
        val controls = ControlPreferences(context)
        controls.setGamepadHotkeysEnabled(true)
        controls.setGamepadHotkey(ControlPreferences.HOTKEY_PAUSE, PadKeys.TRIANGLE)
        controls.setGameMenuHandleSize(140)
        controls.setPreferExternalGamepadPlayerOne(false)
        val store = InputRemapStore(
            global = InputRemapProfile(swapConfirm = true),
            games = mapOf("PCSB00245" to InputRemapProfile(turboKeys = setOf(PadKeys.SQUARE))),
            feel = mapOf("PCSB00245" to ControlFeelOverride(floatingLeft = true))
        )
        InputRemapRepository(context).update { store }

        val exported = backup().exportJson()
        assertTrue("cloud-safe: stored as a string", exported.get(SettingsBackupRepository.INPUT_REMAP_JSON_FIELD) is String)

        clear()
        backup().restoreJson(JSONObject(exported.toString()), applyCore = false, applyCustomization = false)

        val restored = ControlPreferences(context)
        assertTrue(restored.gamepadHotkeysEnabledValue)
        assertEquals(PadKeys.TRIANGLE, restored.gamepadHotkeysValue[ControlPreferences.HOTKEY_PAUSE])
        assertEquals(140, restored.currentGameMenuHandleSettings.sizePercent)
        assertFalse(restored.preferExternalGamepadPlayerOneValue)
        assertEquals(store, InputRemapRepository(context).read())
    }

    @Test
    fun olderBackupWithoutControlExtrasKeepsTheCurrentSettings() {
        ControlPreferences(context).setGameMenuHandleSize(70)
        backup().restoreJson(JSONObject().put("format", 1), applyCore = false, applyCustomization = false)
        assertEquals(70, ControlPreferences(context).currentGameMenuHandleSettings.sizePercent)
    }
}
