// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui

import android.app.Application
import android.os.Looper
import android.view.View
import android.view.ViewGroup
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Gamepad
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.node.RootForTest
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsNode
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.lifecycle.ViewModelProvider
import com.sbro.emucorev.R
import com.sbro.emucorev.core.AppStartup
import com.sbro.emucorev.core.AspectRatio
import com.sbro.emucorev.core.DeviceGpuInfoProvider
import com.sbro.emucorev.core.LiveGraphicsSettings
import com.sbro.emucorev.core.VitaCheatSnapshot
import com.sbro.emucorev.core.VitaCoreConfig
import com.sbro.emucorev.data.GameMenuLayoutStyle
import com.sbro.emucorev.ui.common.aspectRatioBadges
import com.sbro.emucorev.ui.common.frameGenerationLabel
import com.sbro.emucorev.ui.common.helpWithAuto
import com.sbro.emucorev.ui.common.touchThroughLabel
import com.sbro.emucorev.ui.emulation.EmulationGameMenu
import com.sbro.emucorev.ui.emulation.EmulationMenuCallbacks
import com.sbro.emucorev.ui.emulation.EmulationMenuTab
import com.sbro.emucorev.ui.emulation.SaveStateMenuState
import com.sbro.emucorev.ui.gamemanager.GameManagerTab
import com.sbro.emucorev.ui.gamemanager.GameManagerUiState
import com.sbro.emucorev.ui.gamemanager.GameManagerViewModel
import com.sbro.emucorev.ui.gamemanager.gameManagerBlocks
import com.sbro.emucorev.ui.settings.SettingsBlock
import com.sbro.emucorev.ui.settings.SettingsBlocksColumn
import com.sbro.emucorev.ui.settings.SettingsTab
import com.sbro.emucorev.ui.settings.SettingsViewModel
import com.sbro.emucorev.ui.settings.settingsTabBlocks
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/**
 * Where every setting is: the tabs of the settings, of the game manager and of the in-game menu, built by the code of the
 * screens themselves. A setting that is moved or lost by accident, or shown twice, stops here.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w1200dp-h3000dp-mdpi")
class SettingsPlacesTest {
    /** What stands between the name of a setting and its help dot. */
    private val HELP_DOT = '\u00A0'

    private val app: Application = RuntimeEnvironment.getApplication()
    private val config = VitaCoreConfig()

    // ------------------------------------------------------------------ the settings

    @Test fun theTabsOfTheSettingsAreInThisOrder() = assertEquals(
        listOf("General", "Graphics", "Audio", "Statistics", "Controls", "Customization", "Camera", "System", "Storage", "DualScreen", "Updates", "Pro", "About"),
        SettingsTab.entries.map { it.name }
    )

    @Test fun everySettingIsInItsTabAndNowhereElse() {
        val tabs = settings()
        val general = tabs.getValue(SettingsTab.General)
        assertEquals("the theme follows the TV interface", general.indexOf("general:tv") + 1, general.indexOf("general:theme"))
        assertEquals(listOf("stats"), tabs.getValue(SettingsTab.Statistics))

        val controls = tabs.getValue(SettingsTab.Controls)
        val buttons = listOf("overlay:gamepad-overlay", "overlay:touch-switch", "overlay:scale", "overlay:opacity", "touch-layout:edit", "touch-controls:haptics")
        assertTrue("$controls", controls.containsAll(buttons + "controls:confirm" + "gamepad:deadzone" + "gamepad:analog" + "keyboard-mouse"))
        assertEquals("first what is on the screen, then the gamepad, as in EmuCoreX",
            listOf("controls", "overlay", "touch-layout", "touch-controls", "gyro", "gamepad", "vibration", "gamepad-mapping", "remap", "keyboard-mouse"),
            controls.map { it.substringBefore(':') }.distinct().filter { it != "gyro" || "gyro:mode" in controls }.let { shown -> if ("gyro" in shown) shown else shown.toMutableList().apply { add(4, "gyro") } })
        assertTrue("the frame limit is with the picture, as in the game manager and in the game", "graphics:frame-limit" in tabs.getValue(SettingsTab.Graphics))
        assertTrue("system:pstv" in tabs.getValue(SettingsTab.System))

        assertEquals("the last of the system tab is what the tab Advanced had", "system:screenshot-format", tabs.getValue(SettingsTab.System).last())
        assertTrue(tabs.getValue(SettingsTab.Customization).none { "theme" in it })
        assertEquals("what takes room on the disk, the covers too, is in the tab EmuCoreX calls Library", "cover-cache", tabs.getValue(SettingsTab.Storage).last())
        assertEquals(R.string.nav_library, SettingsTab.Storage.titleRes)
        assertTrue(tabs.getValue(SettingsTab.Customization).none { "cache" in it })
        assertTrue(general.indexOf("general:home-swipes") > general.indexOf("general:theme"))

        val names = tabs.values.flatten().map { it.substringAfter(':') }.filter { it !in setOf("about", "reset", "enable", "strength", "preset", "test", "fallback", "state") }
        assertEquals("a setting in two places", emptyList<String>(), names.groupingBy { it }.eachCount().filter { it.value > 1 }.keys.toList())
    }

    @Test fun theChoicesOfTheSettingsAreBadges() {
        val viewModel = ViewModelProvider.AndroidViewModelFactory.getInstance(app).create(SettingsViewModel::class.java)
        val graphics: @Composable () -> Unit = {
            SettingsBlocksColumn(settingBlocks(SettingsTab.Graphics, viewModel).onlyRows("resolution", "aspect-ratio", "anisotropic"))
        }
        assertBadges(show(graphics))
    }

    // ------------------------------------------------------------------ the game manager

    @Test fun theGameManagerHasTheSamePlaces() {
        assertEquals(listOf("Graphics", "System", "Audio", "Statistics", "Controls"), GameManagerTab.entries.map { it.name })
        assertEquals(R.string.stats_title, GameManagerTab.Statistics.title)
        for (tab in GameManagerTab.entries) assertEquals("one name for the same tab: $tab",
            SettingsTab.valueOf(tab.name).titleRes, if (tab == GameManagerTab.Audio) R.string.settings_tab_audio else tab.title)
        val tabs = HashMap<GameManagerTab, List<String>>()
        show { GameManagerTab.entries.forEach { tabs[it] = keys(managerBlocks(it)) } }
        assertEquals(listOf("gm-stats"), tabs[GameManagerTab.Statistics])
        val controls = tabs.getValue(GameManagerTab.Controls)
        assertTrue("$controls", controls.containsAll(listOf("gm-overlay:gamepad-overlay", "gm-overlay:scale", "gm-overlay:opacity",
            "gm-touch-layout", "gm-remap", "gm-touch:haptics", "gm-gamepad:deadzone", "gm-mapping", "gm-keyboard")))
        assertTrue("the frame limit is with the picture", "gm-graphics:frame-limit" in tabs.getValue(GameManagerTab.Graphics))
        val all = tabs.values.flatten()
        assertEquals("nothing twice", all.toSet().size, all.size)
    }

    @Test fun theChoicesOfTheGameManagerAreBadges() {
        assertBadges(show { SettingsBlocksColumn(managerBlocks(GameManagerTab.Graphics).onlyRows("resolution", "aspect-ratio", "anisotropic")) })
    }

    /** "As in the general settings" did not fit on a badge; what the short word stands for is said in the help. */
    @Test fun aGameThatFollowsTheGeneralSettingsSaysAuto() {
        val auto = app.getString(R.string.settings_frame_limit_auto)
        assertEquals(auto, app.getString(frameGenerationLabel(null)))
        assertEquals(auto, app.getString(touchThroughLabel(null)))
        val root = File("src/main")
        val long = Regex("settings_frame_generation_global|shader_use_global")
        assertEquals("the long one is back", emptyList<String>(),
            listOf("java", "res").flatMap { File(root, it).walk() }.filter { it.extension in setOf("kt", "xml") && long.containsMatchIn(it.readText()) }.map { it.name })
        for (help in listOf("settings_help_frame_generation", "controls_touch_through_desc")) {
            val ofGames = listOf("emulation/EmulationMenu.kt", if ("touch" in help) "settings/ControlsExtrasSettings.kt" else "gamemanager/GameManagerScreen.kt")
            for (file in ofGames) assertTrue("$file does not say what Auto is", "helpWithAuto(R.string.$help)" in File(root, "java/com/sbro/emucorev/ui/$file").readText())
        }
        var help = ""
        show { help = helpWithAuto(R.string.settings_help_frame_generation) }
        assertEquals(app.getString(R.string.setting_auto_is_general) + "\n\n" + app.getString(R.string.settings_help_frame_generation), help)
    }

    // ------------------------------------------------------------------ the in-game menu

    @Test fun theMenuOfTheGameHasNoTabMoreThanItNeeds() {
        assertEquals(listOf("Game", "Controls", "Display", "Shaders", "Cheats", "Achievements"), EmulationMenuTab.entries.map { it.name })
        assertEquals("the icon EmuCoreX has", Icons.Rounded.Gamepad, EmulationMenuTab.Controls.icon)
    }

    @Test fun theTabsOfTheMenuHoldTheirSettings() {
        var ratio = ""
        // an activity of the test has no display, which the tab of the display asks for
        val activity = show { CompositionLocalProvider(LocalContext provides app) { menu { ratio = it } } }
        fun shown(text: Int) = nodes(activity).any { it.says(app.getString(text)) }
        assertFalse("the model of the console is chosen before the start", shown(R.string.settings_core_pstv_mode))
        assertFalse(shown(R.string.settings_gamepad_deadzone))
        assertTrue("the saves are in the first tab", shown(R.string.emulation_menu_section_savestates))
        for (action in listOf(R.string.emulation_savestate_save_action, R.string.emulation_savestate_load_action)) assertTrue(app.getString(action), shown(action))
        assertFalse("the statistics are not", shown(R.string.stats_enabled))

        click(activity, app.getString(R.string.emulation_tab_controls))
        for (text in listOf(R.string.emulation_menu_edit_controls, R.string.settings_core_overlay_scale_label, R.string.settings_gamepad_deadzone,
            R.string.settings_gamepad_swap_sticks, R.string.settings_keyboard_mapping_title)) assertTrue(app.getString(text), shown(text))

        click(activity, app.getString(R.string.emulation_tab_display))
        assertTrue(shown(R.string.settings_aspect_ratio))
        assertTrue(shown(R.string.stats_enabled))
        assertFalse("the buttons of the saves stay with them", shown(R.string.emulation_savestate_save_action))
        click(activity, "4:3")
        assertEquals(AspectRatio.R4_3.key, ratio)
    }

    // ------------------------------------------------------------------ help

    private fun settings(): Map<SettingsTab, List<String>> {
        val viewModel = ViewModelProvider.AndroidViewModelFactory.getInstance(app).create(SettingsViewModel::class.java)
        val tabs = LinkedHashMap<SettingsTab, List<String>>()
        show { SettingsTab.entries.forEach { tabs[it] = keys(settingBlocks(it, viewModel)) } }
        return tabs
    }

    @Composable
    private fun settingBlocks(tab: SettingsTab, viewModel: SettingsViewModel) = settingsTabBlocks(
        selectedTab = tab, uiState = viewModel.uiState.value, defaults = config, viewModel = viewModel, onOpenLanguageSettings = {},
        createBackupClick = {}, restoreBackupClick = {}, libraryContentWidthDp = 400f
    )

    @Composable
    private fun managerBlocks(tab: GameManagerTab) = gameManagerBlocks(
        tab = tab, uiState = GameManagerUiState(selectedTitleId = "PCSF00270", isLoading = false),
        viewModel = ViewModelProvider.AndroidViewModelFactory.getInstance(app).create(GameManagerViewModel::class.java),
        device = DeviceGpuInfoProvider.get(app), hasTouchLayoutOverride = false, onUseGlobalTouchLayout = {},
        onOpenGpuDriverManager = {}, onOpenTouchLayoutEditor = {}
    )

    private fun keys(blocks: List<SettingsBlock>): List<String> = blocks.flatMap { block ->
        if (block is SettingsBlock.Section) block.rows.map { "${block.key}:${it.key}" } else listOf(block.key)
    }

    private fun List<SettingsBlock>.onlyRows(vararg names: String): List<SettingsBlock> {
        val section = filterIsInstance<SettingsBlock.Section>().first()
        val rows = section.rows.filter { it.key in names }
        assertEquals(names.toSet(), rows.map { it.key }.toSet())
        return listOf(SettingsBlock.Section(section.key, section.title, null, section.padding, section.name, rows, emptyList()))
    }

    /** Resolution, proportions and filtering: a badge for every value, no slider. */
    private fun assertBadges(activity: ComponentActivity) {
        val nodes = nodes(activity)
        val labels = ArrayList<String>()
        show { labels += aspectRatioBadges().map { it.second } }
        labels += LiveGraphicsSettings.resolutionBadges.map { it.second }
        labels += LiveGraphicsSettings.anisotropicChoices.map { app.getString(R.string.settings_core_anisotropic_value, it) }
        for (label in labels) assertTrue("no badge $label", nodes.any { node -> node.config.getOrNull(SemanticsActions.OnClick) != null && node.withChildren().any { it.says(label) } })
        assertTrue("a slider is left", nodes.none { it.config.getOrNull(SemanticsActions.SetProgress) != null })
    }

    private fun show(content: @Composable () -> Unit): ComponentActivity {
        AppStartup.awaitReady()
        val activity = Robolectric.buildActivity(ComponentActivity::class.java).setup().get()
        activity.setContent { MaterialTheme { content() } }
        shadowOf(Looper.getMainLooper()).idle()
        return activity
    }

    private fun nodes(activity: ComponentActivity): List<SemanticsNode> = nodes(activity.window.decorView)

    private fun nodes(view: View): List<SemanticsNode> = when (view) {
        is RootForTest -> view.semanticsOwner.unmergedRootSemanticsNode.withChildren()
        is ViewGroup -> (0 until view.childCount).flatMap { nodes(view.getChildAt(it)) }
        else -> emptyList()
    }

    private fun SemanticsNode.withChildren(): List<SemanticsNode> = listOf(this) + children.flatMap { it.withChildren() }

    private fun SemanticsNode.says(text: String) = config.getOrNull(SemanticsProperties.Text).orEmpty().any { it.text.substringBefore(HELP_DOT) == text } ||
        config.getOrNull(SemanticsProperties.ContentDescription).orEmpty().any { it == text }

    private fun click(activity: ComponentActivity, text: String) {
        val button = nodes(activity).last { node -> node.config.getOrNull(SemanticsActions.OnClick) != null && node.withChildren().any { it.says(text) } }
        button.config[SemanticsActions.OnClick].action!!.invoke()
        shadowOf(Looper.getMainLooper()).idle()
    }

    @Composable
    private fun menu(onAspectRatio: (String) -> Unit) = EmulationGameMenu(
        gameTitle = "Game", gameId = "PCSF00270", gameIconPath = null, config = config, cheats = VitaCheatSnapshot.EMPTY, cheatsAvailable = true,
        saveStates = SaveStateMenuState(), paused = true, sessionElapsedMs = 0, expandHorizontally = true, layoutStyle = GameMenuLayoutStyle.DASHBOARD,
        physicalGamepadConnected = true, controlsVisible = true,
        callbacks = EmulationMenuCallbacks(
            onPauseToggle = {}, onExit = {}, onEditControls = {}, onControlsVisibility = {}, onOpenKeyboardMouseSettings = {}, onOpenGamepadMapping = {},
            onResetOverlay = {}, onTouchSwitch = {}, onOverlayScale = {}, onOverlayOpacity = {}, onAudioVolume = {}, onAspectRatio = onAspectRatio,
            onFrameLimit = {}, onShowShaderNotice = {}, onGamepadDeadzone = {}, onGamepadAnalogMultiplier = {},
            onGamepadTriggerThreshold = {}, onGamepadButtonProfile = {}, onGamepadVibration = {}, onGamepadVibrationStrength = {},
            onDeviceVibrationFallback = {}, onGamepadSwapSticks = {}, onGamepadInvertLeftY = {}, onGamepadInvertRightY = {}, onCheatsMaster = {},
            onCheatToggle = { _, _, _ -> }, onCheatsGroupToggle = { _, _, _ -> }, onCheatsImport = {}, onSaveStateSlotSelected = {},
            onSaveStateSave = {}, onSaveStateLoad = {}, onSaveStateDelete = {}, onQuickSaveState = {}, onQuickLoadState = {}
        )
    )
}
