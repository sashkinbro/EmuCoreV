package com.sbro.emucorev.core

import android.view.KeyEvent
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class GamepadAndMsaaSettingsTest {
    @Test
    fun vitaSharesOneLayoutWhilePlayStationTvKeepsFourSeparatePorts() {
        val bindings = (0 until 4).associateWith { port -> mapOf("cross" to KeyEvent.KEYCODE_BUTTON_A + port) }
        assertEquals(bindings, GamepadBindingRules.decode(GamepadBindingRules.encode(bindings)))
        assertEquals(listOf(0, 0, 0, 0), (0 until 4).map { GamepadBindingRules.layoutPort(false, it) })
        assertEquals(listOf(0, 1, 2, 3), (0 until 4).map { GamepadBindingRules.layoutPort(true, it) })
    }

    @Test
    fun customButtonsTakePrecedenceAndTheirOriginalDefaultsAreReleased() {
        val profile = VitaCoreConfig.GAMEPAD_PROFILE_SWAP_CROSS_CIRCLE
        val mapped = GamepadBindingRules.assign(emptyMap(), "triangle", KeyEvent.KEYCODE_BUTTON_B)

        assertEquals(KeyEvent.KEYCODE_BUTTON_Y, GamepadBindingRules.targetForKey(KeyEvent.KEYCODE_BUTTON_B, mapped, profile))
        assertNull(GamepadBindingRules.targetForKey(KeyEvent.KEYCODE_BUTTON_Y, mapped, profile))
        assertEquals(KeyEvent.KEYCODE_BUTTON_B, GamepadBindingRules.targetForKey(KeyEvent.KEYCODE_BUTTON_A, mapped, profile))
    }

    @Test
    fun gameBindingsInheritOtherActionsAndCanBeClearedWithoutChangingGlobalBindings() {
        val context = RuntimeEnvironment.getApplication()
        val global = VitaCoreConfigRepository(context)
        val games = VitaGameSettingsRepository(context)
        val title = "PCSE00000"
        val otherTitle = "PCSE00001"
        val base = mapOf(
            0 to mapOf("cross" to KeyEvent.KEYCODE_BUTTON_Y, "l1" to KeyEvent.KEYCODE_BUTTON_L2),
            1 to mapOf("select" to KeyEvent.KEYCODE_BUTTON_MODE)
        )
        val local = mapOf(0 to mapOf("square" to KeyEvent.KEYCODE_BUTTON_Y))

        global.save(VitaCoreConfig(gamepadBindings = base))
        assertEquals(base, global.load().gamepadBindings)
        assertEquals(base, games.loadEffective(title).gamepadBindings)

        games.saveOverrides(title, games.loadProfile(title).config.copy(gamepadBindings = local), setOf("gamepadBindings"))
        assertEquals(local, games.loadProfile(title).config.gamepadBindings)
        assertEquals(
            base + (0 to mapOf("square" to KeyEvent.KEYCODE_BUTTON_Y, "l1" to KeyEvent.KEYCODE_BUTTON_L2)),
            games.loadEffective(title).gamepadBindings
        )
        assertEquals(base, games.loadEffective(otherTitle).gamepadBindings)

        // An unrelated in-game write can have a stale mapping snapshot.
        games.saveOverrides(title, games.loadProfile(title).config.copy(gamepadBindings = emptyMap(), msaaSamples = 4), setOf("msaaSamples"))
        assertEquals(local, games.loadProfile(title).config.gamepadBindings)
        games.saveOverrides(title, games.loadProfile(title).config.copy(gamepadBindings = emptyMap()), setOf("gamepadBindings"))
        assertEquals(4, games.loadEffective(title).msaaSamples)
        assertEquals(base, games.loadEffective(title).gamepadBindings)
        assertEquals(base, global.load().gamepadBindings)
    }

    @Test
    fun gameButtonsSurviveReopeningTheGameManagerAndChangingAnotherSetting() {
        val context = RuntimeEnvironment.getApplication()
        val games = VitaGameSettingsRepository(context)
        val title = "PCSE00003"
        val local = mapOf(0 to mapOf("l2" to KeyEvent.KEYCODE_BUTTON_R2, "r2" to KeyEvent.KEYCODE_BUTTON_L2))

        // the game manager writes the whole profile it shows, not single fields
        games.saveProfile(title, games.loadProfile(title).config.copy(gamepadBindings = local), null)
        val reopened = VitaGameSettingsRepository(context)
        assertEquals(local, reopened.loadProfile(title).config.gamepadBindings)
        reopened.saveProfile(title, reopened.loadProfile(title).config.copy(audioVolume = 41), null)

        val saved = VitaGameSettingsRepository(context).loadProfile(title)
        assertEquals(local, saved.config.gamepadBindings)
        assertEquals(41, saved.config.audioVolume)
        assertEquals(setOf("gamepadBindings", "audioVolume"), saved.overrides)
    }

    @Test
    fun msaaDefaultsOffAndExplicitOffOverridesAnEnabledGlobalSetting() {
        val context = RuntimeEnvironment.getApplication()
        val global = VitaCoreConfigRepository(context)
        val games = VitaGameSettingsRepository(context)
        val title = "PCSE00000"

        global.resetToDefaults()
        assertEquals(VitaCoreConfig.MSAA_OFF, global.load().msaaSamples)
        assertEquals(VitaCoreConfig.MSAA_OFF, games.loadEffective(title).msaaSamples)
        global.save(VitaCoreConfig(msaaSamples = 4))
        assertEquals(4, games.loadEffective(title).msaaSamples)

        games.saveOverrides(title, games.loadProfile(title).config.copy(msaaSamples = 2), setOf("msaaSamples"))
        assertEquals(2, games.loadEffective(title).msaaSamples)
        games.saveOverrides(title, games.loadProfile(title).config.copy(msaaSamples = VitaCoreConfig.MSAA_OFF), setOf("msaaSamples"))
        assertEquals(VitaCoreConfig.MSAA_OFF, games.loadEffective(title).msaaSamples)
        assertTrue(games.customConfigFile(title).readText().contains("msaa-samples=\"1\""))

        global.save(VitaCoreConfig(msaaSamples = 8))
        assertEquals(VitaCoreConfig.MSAA_OFF, global.load().msaaSamples)
    }
}
