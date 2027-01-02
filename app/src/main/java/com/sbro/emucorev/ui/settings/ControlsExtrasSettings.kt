// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.foundation.clickable
import androidx.compose.animation.fadeOut
import androidx.compose.animation.fadeIn
import androidx.compose.animation.shrinkVertically
import androidx.compose.animation.expandVertically
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.material.icons.rounded.Bolt
import com.sbro.emucorev.ui.common.AppMenuItem
import com.sbro.emucorev.ui.common.AppMenu
import com.sbro.emucorev.ui.common.tvFocusGroup
import com.sbro.emucorev.ui.common.focusFrame
import com.sbro.emucorev.ui.common.tvChosen
import androidx.compose.foundation.layout.width
import androidx.compose.ui.text.style.TextOverflow
import com.sbro.emucorev.data.store.StoreKind
import com.sbro.emucorev.data.store.StoreHandleSkins
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.selection.selectable
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Gamepad
import androidx.compose.material.icons.rounded.KeyboardArrowDown
import androidx.compose.material.icons.rounded.KeyboardArrowUp
import androidx.compose.material.icons.rounded.Keyboard
import androidx.compose.material.icons.rounded.Lock
import androidx.compose.material.icons.rounded.Menu
import androidx.compose.material.icons.rounded.SwapHoriz
import androidx.compose.material.icons.rounded.SwapVert
import androidx.compose.material.icons.rounded.TouchApp
import androidx.compose.material3.Icon
import com.sbro.emucorev.ui.theme.style.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.AbsoluteAlignment
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.data.ControlFeelOverride
import com.sbro.emucorev.ui.common.helpWithAuto
import com.sbro.emucorev.ui.common.touchThroughLabel
import com.sbro.emucorev.data.ControlPreferences
import com.sbro.emucorev.data.InputRemapProfile
import com.sbro.emucorev.data.InputRemapRepository
import com.sbro.emucorev.data.PadKeys
import com.sbro.emucorev.data.QuickDockActionId
import com.sbro.emucorev.data.QuickDockConfig
import com.sbro.emucorev.data.QuickDockEntry
import com.sbro.emucorev.ui.common.AppAlertDialog
import com.sbro.emucorev.ui.common.FadingLazyRow
import com.sbro.emucorev.ui.common.SyncedSlider
import com.sbro.emucorev.ui.common.premiumFilterChipColors
import com.sbro.emucorev.ui.emulation.GameMenuHandleGlyph
import com.sbro.emucorev.ui.emulation.GameMenuHandleLook
import com.sbro.emucorev.ui.emulation.rememberGameMenuHandleSkin
import com.sbro.emucorev.ui.store.StoreEntryButton
import com.sbro.emucorev.ui.emulation.quickDockIcon
import com.sbro.emucorev.ui.emulation.quickDockLabel
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.FilterChip
import com.sbro.emucorev.ui.theme.style.Surface
import com.sbro.emucorev.ui.theme.style.Switch
import com.sbro.emucorev.ui.theme.style.TextButton
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.roundToInt

/*
 * EmuCoreX's control extras, in EmuCoreV's settings style: button remapping, on-screen stick feel,
 * idle dimming, gamepad hotkeys, the game-menu edge handle with its quick-actions dock, and the
 * per-game remap / stick feel entries of the game manager.
 */

internal fun withHelp(subtitle: String, help: String) = "$subtitle\n\n$help"

/** Settings → Controls: remaps, touch stick feel, idle dimming, hotkeys and the player-one pad. */
@Composable
internal fun ControlsRemapSettingsContent() {
    val context = LocalContext.current
    val preferences = remember(context) { ControlPreferences(context) }
    var showRemap by remember { mutableStateOf(false) }
    var showHotkeys by remember { mutableStateOf(false) }
    val feel by preferences.controlFeelFlow.collectAsState(initial = preferences.controlFeel)
    val hotkeysEnabled by preferences.gamepadHotkeysEnabled.collectAsState(initial = preferences.gamepadHotkeysEnabledValue)
    val preferExternal by preferences.preferExternalGamepadPlayerOne.collectAsState(
        initial = preferences.preferExternalGamepadPlayerOneValue
    )

    ControlsActionRow(
        icon = Icons.Rounded.SwapHoriz,
        title = stringResource(R.string.controls_remap_title),
        subtitle = stringResource(R.string.controls_remap_desc),
        onClick = { showRemap = true }
    )
    if (touchSettingsShown()) {
        val touchThrough by preferences.touchThrough.collectAsState(initial = preferences.touchThroughValue)
        SettingToggleRow(
            title = stringResource(R.string.controls_touch_through),
            description = stringResource(R.string.controls_touch_through_desc),
            checked = touchThrough,
            onCheckedChange = preferences::setTouchThrough,
            onResetDefault = { preferences.setTouchThrough(ControlPreferences.DEFAULT_TOUCH_THROUGH) },
            icon = Icons.Rounded.TouchApp
        )
        ControlFeelEditor(feel = feel, onChange = preferences::setControlFeel)
    }
    SettingToggleRow(
        title = stringResource(R.string.controls_hotkeys),
        description = withHelp(stringResource(R.string.controls_hotkeys_desc_v), stringResource(R.string.controls_hotkeys_help)),
        checked = hotkeysEnabled,
        onCheckedChange = preferences::setGamepadHotkeysEnabled,
        onResetDefault = { preferences.setGamepadHotkeysEnabled(false) },
        icon = Icons.Rounded.Keyboard
    )
    if (hotkeysEnabled) {
        ControlsActionRow(
            icon = Icons.Rounded.Keyboard,
            title = stringResource(R.string.controls_hotkeys_configure),
            subtitle = stringResource(R.string.controls_hotkeys_configure_desc),
            onClick = { showHotkeys = true }
        )
    }
    SettingToggleRow(
        title = stringResource(R.string.settings_gamepad_external_player_one),
        description = withHelp(
            stringResource(R.string.settings_gamepad_external_player_one_desc),
            stringResource(R.string.settings_help_gamepad_external_player_one_v)
        ),
        checked = preferExternal,
        onCheckedChange = preferences::setPreferExternalGamepadPlayerOne,
        onResetDefault = {
            preferences.setPreferExternalGamepadPlayerOne(ControlPreferences.DEFAULT_PREFER_EXTERNAL_GAMEPAD_PLAYER_ONE)
        },
        icon = Icons.Rounded.Gamepad
    )

    if (showRemap) InputRemapDialog(gameKey = null, onDismiss = { showRemap = false })
    if (showHotkeys) HotkeysDialog(preferences = preferences, onDismiss = { showHotkeys = false })
}

/** On-screen stick feel and idle dimming; shared by Settings and the game manager. */
@Composable
private fun ControlFeelEditor(feel: ControlFeelOverride, onChange: (ControlFeelOverride) -> Unit) {
    val defaults = ControlFeelOverride()
    SettingToggleRow(
        title = stringResource(R.string.controls_floating_left_stick),
        description = stringResource(R.string.controls_floating_stick_desc),
        checked = feel.floatingLeft,
        onCheckedChange = { onChange(feel.copy(floatingLeft = it)) },
        onResetDefault = { onChange(feel.copy(floatingLeft = defaults.floatingLeft)) },
        icon = Icons.Rounded.TouchApp
    )
    SettingToggleRow(
        title = stringResource(R.string.controls_floating_right_stick),
        description = stringResource(R.string.controls_floating_stick_desc),
        checked = feel.floatingRight,
        onCheckedChange = { onChange(feel.copy(floatingRight = it)) },
        onResetDefault = { onChange(feel.copy(floatingRight = defaults.floatingRight)) },
        icon = Icons.Rounded.TouchApp
    )
    SettingSliderRow(
        title = stringResource(R.string.controls_touch_stick_deadzone),
        description = stringResource(R.string.controls_touch_stick_deadzone_help),
        valueText = "${feel.deadzonePercent}%",
        onResetDefault = { onChange(feel.copy(deadzonePercent = defaults.deadzonePercent)) }
    ) {
        SyncedSlider(
            value = feel.deadzonePercent.toFloat(),
            onValueChange = { onChange(feel.copy(deadzonePercent = it.roundToInt())) },
            valueRange = 0f..ControlPreferences.MAX_TOUCH_STICK_DEADZONE.toFloat(),
            steps = ControlPreferences.MAX_TOUCH_STICK_DEADZONE - 1
        )
    }
    SettingChoiceRow(
        title = stringResource(R.string.controls_touch_stick_response),
        description = stringResource(R.string.controls_touch_stick_response_help),
        onResetDefault = { onChange(feel.copy(response = defaults.response)) }
    ) {
        listOf(
            ControlPreferences.TOUCH_STICK_RESPONSE_LINEAR to R.string.controls_touch_stick_response_linear,
            ControlPreferences.TOUCH_STICK_RESPONSE_PRECISE to R.string.controls_touch_stick_response_precise,
            ControlPreferences.TOUCH_STICK_RESPONSE_FAST to R.string.controls_touch_stick_response_fast
        ).forEach { (value, label) ->
            ChoiceChip(selected = feel.response == value, label = stringResource(label)) { onChange(feel.copy(response = value)) }
        }
    }
    SettingToggleRow(
        title = stringResource(R.string.controls_touch_stick_snap8),
        description = stringResource(R.string.controls_touch_stick_snap8_desc),
        checked = feel.snap8,
        onCheckedChange = { onChange(feel.copy(snap8 = it)) },
        onResetDefault = { onChange(feel.copy(snap8 = defaults.snap8)) },
        icon = Icons.Rounded.Gamepad
    )
    SettingChoiceRow(
        title = stringResource(R.string.controls_overlay_auto_dim),
        description = stringResource(R.string.controls_overlay_auto_dim_help),
        onResetDefault = { onChange(feel.copy(autoDimSeconds = defaults.autoDimSeconds)) }
    ) {
        listOf(0, 3, 5, 10).forEach { seconds ->
            ChoiceChip(
                selected = feel.autoDimSeconds == seconds,
                label = if (seconds == 0) stringResource(R.string.controls_overlay_auto_dim_off)
                else stringResource(R.string.controls_seconds_value, seconds)
            ) { onChange(feel.copy(autoDimSeconds = seconds)) }
        }
    }
    if (feel.autoDimSeconds > 0) {
        SettingSliderRow(
            title = stringResource(R.string.controls_overlay_dim_opacity),
            description = stringResource(R.string.help_input_overlay_dim_opacity),
            valueText = "${feel.dimOpacity}%",
            onResetDefault = { onChange(feel.copy(dimOpacity = defaults.dimOpacity)) }
        ) {
            SyncedSlider(
                value = feel.dimOpacity.toFloat(),
                onValueChange = { onChange(feel.copy(dimOpacity = (it / 5f).roundToInt() * 5)) },
                valueRange = ControlPreferences.MIN_OVERLAY_DIM_OPACITY.toFloat()..90f,
                steps = (90 - ControlPreferences.MIN_OVERLAY_DIM_OPACITY) / 5 - 1
            )
        }
    }
}

@Composable
private fun ChoiceChip(selected: Boolean, label: String, enabled: Boolean = true, onClick: () -> Unit) {
    FilterChip(
        selected = selected,
        onClick = onClick,
        enabled = enabled,
        shape = neonChipShape(),
        colors = premiumFilterChipColors(),
        label = { Text(label) }
    )
}

/** A tappable row that opens a dialog, in the look of the settings rows. */
@Composable
internal fun ControlsActionRow(icon: androidx.compose.ui.graphics.vector.ImageVector, title: String, subtitle: String, onClick: () -> Unit) {
    Surface(
        modifier = Modifier.fillMaxWidth().padding(horizontal = SettingsRowHorizontalPadding).settingsJumpAnchor(title),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.22f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)),
        onClick = onClick
    ) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(horizontal = 14.dp, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Box(
                modifier = Modifier.size(38.dp).clip(neonShape(12.dp))
                    .background(MaterialTheme.colorScheme.primary.copy(alpha = 0.10f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(icon, contentDescription = null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(20.dp))
            }
            Column(modifier = Modifier.weight(1f)) {
                Text(title, style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.onSurface)
                Text(subtitle, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}

/** Game manager entry: the selected game's own stick feel and idle dimming. */
@Composable
internal fun PerGameControlFeelItem(gameKey: String) {
    if (!touchSettingsShown()) return
    var show by remember { mutableStateOf(false) }
    val context = LocalContext.current
    val repository = remember(context) { InputRemapRepository(context) }
    var hasOwn by remember(gameKey) { mutableStateOf(false) }
    LaunchedEffect(gameKey, show) {
        hasOwn = withContext(Dispatchers.IO) { gameKey in repository.read().feel }
    }
    ControlsActionRow(
        icon = Icons.Rounded.TouchApp,
        title = stringResource(R.string.controls_feel_title),
        subtitle = stringResource(if (hasOwn) R.string.controls_remap_game_own else R.string.controls_remap_game_global),
        onClick = { show = true }
    )
    if (show) PerGameControlFeelDialog(gameKey = gameKey, repository = repository, onDismiss = { show = false })
}

/** Game manager entry: do touches on the on-screen buttons reach this game's touch screen. */
@Composable
internal fun PerGameTouchThroughItem(gameKey: String) {
    if (!touchSettingsShown()) return
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val repository = remember(context) { InputRemapRepository(context) }
    var choice by remember(gameKey) { mutableStateOf<Boolean?>(null) }
    LaunchedEffect(gameKey) { choice = withContext(Dispatchers.IO) { repository.read().touchThrough[gameKey] } }
    val set = { next: Boolean? ->
        choice = next
        scope.launch { repository.setGameTouchThrough(gameKey, next) }
        Unit
    }
    SettingChoiceRow(
        title = stringResource(R.string.controls_touch_through),
        description = helpWithAuto(R.string.controls_touch_through_desc),
        onResetDefault = { set(null) }
    ) {
        for (value in listOf(null, true, false)) {
            ChoiceChip(selected = choice == value, label = stringResource(touchThroughLabel(value))) { set(value) }
        }
    }
}

@Composable
private fun PerGameControlFeelDialog(gameKey: String, repository: InputRemapRepository, onDismiss: () -> Unit) {
    val context = LocalContext.current
    val preferences = remember(context) { ControlPreferences(context) }
    val scope = rememberCoroutineScope()
    var loaded by remember { mutableStateOf(false) }
    var feel by remember { mutableStateOf<ControlFeelOverride?>(null) }
    LaunchedEffect(gameKey) {
        feel = withContext(Dispatchers.IO) { repository.read().feel[gameKey] }
        loaded = true
    }
    // A TV dialog puts the focus on what it shows first, so it opens with its content.
    if (!loaded && LocalTvUiEnvironment.current.enabled) return
    AppAlertDialog(
        onDismissRequest = onDismiss,
        icon = { Icon(Icons.Rounded.TouchApp, contentDescription = null, tint = MaterialTheme.colorScheme.primary) },
        title = { Text(stringResource(R.string.controls_feel_title)) },
        text = {
            if (!loaded) return@AppAlertDialog
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                SettingToggleRow(
                    title = stringResource(R.string.controls_feel_game_own_toggle),
                    description = stringResource(R.string.controls_feel_game_own_toggle_desc),
                    checked = feel != null,
                    onCheckedChange = { own ->
                        val next = if (own) preferences.controlFeel else null
                        feel = next
                        scope.launch { repository.setGameFeel(gameKey, next) }
                    },
                    onResetDefault = {
                        feel = null
                        scope.launch { repository.setGameFeel(gameKey, null) }
                    },
                    icon = Icons.Rounded.Gamepad
                )
                feel?.let { current ->
                    ControlFeelEditor(feel = current, onChange = { next ->
                        feel = next
                        scope.launch { repository.setGameFeel(gameKey, next) }
                    })
                }
            }
        },
        confirmButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.common_close)) } }
    )
}

/** Game manager entry: the selected game's own remap profile (or the global one). */
@Composable
internal fun PerGameInputRemapItem(gameKey: String) {
    var show by remember { mutableStateOf(false) }
    val context = LocalContext.current
    val repository = remember(context) { InputRemapRepository(context) }
    var hasOwn by remember(gameKey) { mutableStateOf(false) }
    LaunchedEffect(gameKey, show) {
        hasOwn = withContext(Dispatchers.IO) { gameKey in repository.read().games }
    }
    ControlsActionRow(
        icon = Icons.Rounded.SwapHoriz,
        title = stringResource(R.string.controls_remap_title),
        subtitle = stringResource(if (hasOwn) R.string.controls_remap_game_own else R.string.controls_remap_game_global),
        onClick = { show = true }
    )
    if (show) InputRemapDialog(gameKey = gameKey, onDismiss = { show = false })
}

@Composable
internal fun InputRemapDialog(gameKey: String?, onDismiss: () -> Unit) {
    val context = LocalContext.current
    val repository = remember(context) { InputRemapRepository(context) }
    val scope = rememberCoroutineScope()
    var loaded by remember { mutableStateOf(false) }
    var useOwn by remember { mutableStateOf(gameKey == null) }
    var profile by remember { mutableStateOf(InputRemapProfile()) }
    LaunchedEffect(gameKey) {
        val store = withContext(Dispatchers.IO) { repository.read() }
        if (gameKey == null) {
            profile = store.global
        } else {
            useOwn = gameKey in store.games
            profile = store.forGame(gameKey)
        }
        loaded = true
    }
    // A TV dialog puts the focus on what it shows first, so it opens with its content.
    if (!loaded && LocalTvUiEnvironment.current.enabled) return

    fun save(next: InputRemapProfile) {
        profile = next
        scope.launch {
            if (gameKey == null) repository.setGlobal(next) else repository.setGame(gameKey, next)
        }
    }

    AppAlertDialog(
        onDismissRequest = onDismiss,
        icon = { Icon(Icons.Rounded.SwapHoriz, contentDescription = null, tint = MaterialTheme.colorScheme.primary) },
        title = { Text(stringResource(R.string.controls_remap_title)) },
        text = {
            if (!loaded) return@AppAlertDialog
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text(
                    stringResource(R.string.controls_remap_help_v) + "\n\n" +
                        stringResource(if (gameKey == null) R.string.controls_remap_scope_global else R.string.controls_remap_scope_game),
                    style = MaterialTheme.typography.bodyMedium,
                    modifier = Modifier.padding(horizontal = ItemInset)
                )
                if (gameKey != null) {
                    SettingToggleRow(
                        title = stringResource(R.string.controls_remap_game_own_toggle),
                        description = stringResource(R.string.controls_remap_game_own_toggle_desc),
                        checked = useOwn,
                        onCheckedChange = { own ->
                            useOwn = own
                            scope.launch {
                                if (own) {
                                    repository.setGame(gameKey, profile)
                                } else {
                                    repository.setGame(gameKey, null)
                                    profile = withContext(Dispatchers.IO) { repository.read().global }
                                }
                            }
                        },
                        onResetDefault = {
                            useOwn = false
                            scope.launch { repository.setGame(gameKey, null) }
                        },
                        icon = Icons.Rounded.Gamepad
                    )
                }
                if (useOwn) RemapProfileEditor(profile = profile, onChange = ::save)
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss) { Text(stringResource(R.string.common_close)) }
        },
        dismissButton = if (useOwn && !profile.isDefault) {
            { TextButton(onClick = { save(InputRemapProfile()) }) { Text(stringResource(R.string.controls_remap_reset)) } }
        } else null
    )
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun RemapProfileEditor(profile: InputRemapProfile, onChange: (InputRemapProfile) -> Unit) {
    val defaults = InputRemapProfile()
    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        RemapGroupTitle(stringResource(R.string.controls_remap_swaps))
        SettingToggleRow(
            title = stringResource(R.string.controls_swap_confirm),
            description = stringResource(R.string.controls_swap_confirm_desc),
            checked = profile.swapConfirm,
            onCheckedChange = { onChange(profile.copy(swapConfirm = it)) },
            onResetDefault = { onChange(profile.copy(swapConfirm = defaults.swapConfirm)) },
            icon = Icons.Rounded.SwapHoriz
        )
        SettingToggleRow(
            title = stringResource(R.string.controls_swap_shoulders),
            description = stringResource(R.string.controls_swap_shoulders_desc),
            checked = profile.swapShoulders,
            onCheckedChange = { onChange(profile.copy(swapShoulders = it)) },
            onResetDefault = { onChange(profile.copy(swapShoulders = defaults.swapShoulders)) },
            icon = Icons.Rounded.SwapVert
        )
        SettingToggleRow(
            title = stringResource(R.string.controls_swap_sticks),
            description = stringResource(R.string.controls_swap_sticks_desc),
            checked = profile.swapSticks,
            onCheckedChange = { onChange(profile.copy(swapSticks = it)) },
            onResetDefault = { onChange(profile.copy(swapSticks = defaults.swapSticks)) },
            icon = Icons.Rounded.SwapHoriz
        )
        SettingToggleRow(
            title = stringResource(R.string.controls_dpad_as_stick),
            description = stringResource(R.string.controls_dpad_as_stick_desc),
            checked = profile.dpadAsLeftStick,
            onCheckedChange = { onChange(profile.copy(dpadAsLeftStick = it)) },
            onResetDefault = { onChange(profile.copy(dpadAsLeftStick = defaults.dpadAsLeftStick)) },
            icon = Icons.Rounded.Gamepad
        )
        SettingToggleRow(
            title = stringResource(R.string.controls_stick_as_dpad),
            description = stringResource(R.string.controls_stick_as_dpad_desc),
            checked = profile.leftStickAsDpad,
            onCheckedChange = { onChange(profile.copy(leftStickAsDpad = it)) },
            onResetDefault = { onChange(profile.copy(leftStickAsDpad = defaults.leftStickAsDpad)) },
            icon = Icons.Rounded.Gamepad
        )

        RemapGroupTitle(stringResource(R.string.controls_remap_buttons))
        RemapHint(stringResource(if (LocalTvUiEnvironment.current.enabled) R.string.controls_remap_buttons_desc_tv else R.string.controls_remap_buttons_desc))
        FlowRow(
            modifier = Modifier.padding(horizontal = ItemInset),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            PadKeys.BUTTONS.forEach { source ->
                RemapRow(
                    source = source,
                    target = profile.buttonRemap[source],
                    onSelect = { target ->
                        val next = if (target == null || target == source) profile.buttonRemap - source
                        else profile.buttonRemap + (source to target)
                        onChange(profile.copy(buttonRemap = next))
                    }
                )
            }
        }

        RemapGroupTitle(stringResource(R.string.controls_turbo))
        RemapHint(stringResource(R.string.controls_turbo_desc))
        KeyChips(selected = profile.turboKeys) { key ->
            onChange(profile.copy(turboKeys = profile.turboKeys.toggle(key), toggleKeys = profile.toggleKeys - key))
        }
        if (profile.turboKeys.isNotEmpty()) {
            SettingSliderRow(
                title = stringResource(R.string.controls_turbo_rate),
                description = stringResource(R.string.controls_turbo_desc),
                valueText = stringResource(R.string.controls_turbo_rate_value, profile.turboRateHz),
                onResetDefault = { onChange(profile.copy(turboRateHz = defaults.turboRateHz)) }
            ) {
                SyncedSlider(
                    value = profile.turboRateHz.toFloat(),
                    onValueChange = { onChange(profile.copy(turboRateHz = it.roundToInt())) },
                    valueRange = InputRemapProfile.MIN_TURBO_RATE_HZ.toFloat()..InputRemapProfile.MAX_TURBO_RATE_HZ.toFloat(),
                    steps = InputRemapProfile.MAX_TURBO_RATE_HZ - InputRemapProfile.MIN_TURBO_RATE_HZ - 1
                )
            }
        }

        RemapGroupTitle(stringResource(R.string.controls_toggle_buttons))
        RemapHint(stringResource(R.string.controls_toggle_buttons_desc))
        KeyChips(selected = profile.toggleKeys) { key ->
            onChange(profile.copy(toggleKeys = profile.toggleKeys.toggle(key), turboKeys = profile.turboKeys - key))
        }

        RemapGroupTitle(stringResource(R.string.controls_triggers))
        SettingSliderRow(
            title = stringResource(R.string.controls_trigger_deadzone),
            description = stringResource(R.string.controls_trigger_deadzone_help),
            valueText = "${profile.triggerDeadzonePercent}%",
            onResetDefault = { onChange(profile.copy(triggerDeadzonePercent = defaults.triggerDeadzonePercent)) }
        ) {
            SyncedSlider(
                value = profile.triggerDeadzonePercent.toFloat(),
                onValueChange = { onChange(profile.copy(triggerDeadzonePercent = (it / 5f).roundToInt() * 5)) },
                valueRange = 0f..InputRemapProfile.MAX_TRIGGER_DEADZONE_PERCENT.toFloat(),
                steps = InputRemapProfile.MAX_TRIGGER_DEADZONE_PERCENT / 5 - 1
            )
        }
        SettingToggleRow(
            title = stringResource(R.string.controls_digital_triggers),
            description = stringResource(R.string.controls_digital_triggers_desc),
            checked = profile.digitalTriggers,
            onCheckedChange = { onChange(profile.copy(digitalTriggers = it)) },
            onResetDefault = { onChange(profile.copy(digitalTriggers = defaults.digitalTriggers)) },
            icon = Icons.Rounded.Gamepad
        )
    }
}

/** Free text and chip rows line up with the settings rows. */
private val ItemInset: androidx.compose.ui.unit.Dp
    @Composable get() = SettingsRowHorizontalPadding

private fun Set<Int>.toggle(key: Int): Set<Int> = if (key in this) this - key else this + key

@Composable
private fun RemapGroupTitle(text: String) {
    Text(
        text,
        style = MaterialTheme.typography.titleSmall,
        fontWeight = FontWeight.SemiBold,
        color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.padding(start = ItemInset, end = ItemInset, top = 6.dp)
    )
}

@Composable
private fun RemapHint(text: String) {
    Text(
        text,
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(horizontal = ItemInset)
    )
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun KeyChips(selected: Set<Int>, onToggle: (Int) -> Unit) {
    FlowRow(
        modifier = Modifier.padding(horizontal = ItemInset),
        horizontalArrangement = Arrangement.spacedBy(6.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp)
    ) {
        PadKeys.BUTTONS.filter { it in PadKeys.TURBO_CAPABLE }.forEach { key ->
            ChoiceChip(selected = key in selected, label = PadKeys.label(key)) { onToggle(key) }
        }
    }
}

@Composable
private fun RemapRow(source: Int, target: Int?, onSelect: (Int?) -> Unit) {
    var expanded by remember { mutableStateOf(false) }
    val changed = target != null
    Box {
        Surface(
            onClick = { expanded = true },
            shape = neonShape(12.dp),
            color = if (changed) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerHigh,
            modifier = Modifier.widthIn(min = 96.dp)
        ) {
            Row(
                modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(6.dp)
            ) {
                Text(PadKeys.label(source), style = MaterialTheme.typography.titleSmall)
                Text("→", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                Text(
                    when (target) {
                        null -> PadKeys.label(source)
                        PadKeys.NONE -> stringResource(R.string.controls_remap_disabled)
                        else -> PadKeys.label(target)
                    },
                    style = MaterialTheme.typography.titleSmall,
                    color = if (changed) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onSurface
                )
            }
        }
        AppMenu(expanded = expanded, onDismissRequest = { expanded = false }, minWidth = 180.dp) {
            AppMenuItem(
                text = stringResource(R.string.controls_remap_default, PadKeys.label(source)),
                selected = target == null,
                onClick = { expanded = false; onSelect(null) }
            )
            AppMenuItem(
                text = stringResource(R.string.controls_remap_disabled),
                selected = target == PadKeys.NONE,
                onClick = { expanded = false; onSelect(PadKeys.NONE) }
            )
            (PadKeys.BUTTONS + PadKeys.LEFT_STICK + PadKeys.RIGHT_STICK).filter { it != source }.forEach { key ->
                AppMenuItem(
                    text = PadKeys.label(key),
                    selected = target == key,
                    onClick = { expanded = false; onSelect(key) }
                )
            }
        }
    }
}

@Composable
private fun HotkeysDialog(preferences: ControlPreferences, onDismiss: () -> Unit) {
    val hotkeys by preferences.gamepadHotkeys.collectAsState(initial = preferences.gamepadHotkeysValue)
    AppAlertDialog(
        onDismissRequest = onDismiss,
        icon = { Icon(Icons.Rounded.Keyboard, contentDescription = null, tint = MaterialTheme.colorScheme.primary) },
        title = { Text(stringResource(R.string.controls_hotkeys)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(
                    stringResource(R.string.controls_hotkeys_dialog_desc),
                    style = MaterialTheme.typography.bodyMedium,
                    modifier = Modifier.padding(horizontal = ItemInset)
                )
                ControlPreferences.HOTKEY_ACTIONS.forEach { action ->
                    HotkeyRow(
                        label = hotkeyActionLabel(action),
                        partner = hotkeys[action],
                        onSelect = { key -> preferences.setGamepadHotkey(action, key) }
                    )
                }
            }
        },
        confirmButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.common_close)) } }
    )
}

@Composable
private fun hotkeyActionLabel(action: String): String = when (action) {
    ControlPreferences.HOTKEY_QUICK_SAVE -> stringResource(R.string.emulation_quickbar_quick_save)
    ControlPreferences.HOTKEY_QUICK_LOAD -> stringResource(R.string.emulation_quickbar_quick_load)
    ControlPreferences.HOTKEY_PAUSE -> stringResource(R.string.emulation_pause)
    ControlPreferences.HOTKEY_OPEN_GUIDE -> stringResource(R.string.guide_open)
    ControlPreferences.HOTKEY_REAR_TOUCH -> stringResource(R.string.controls_hotkeys_rear_touch)
    else -> stringResource(R.string.emulation_quickbar_open_menu)
}

@Composable
private fun HotkeyRow(label: String, partner: Int?, onSelect: (Int?) -> Unit) {
    var expanded by remember { mutableStateOf(false) }
    var listening by remember { mutableStateOf(false) }
    val button = partner?.let(ControlPreferences::hotkeyButtonCode)
    if (listening) AppAlertDialog(
        onDismissRequest = { listening = false },
        icon = { Icon(Icons.Rounded.Gamepad, contentDescription = null) },
        title = { Text(label) },
        text = {
            CaptureGamepadInput(null, pstvMode = false, inGame = false, accepts = { ControlPreferences.hotkeyButton(it) != null }) { code ->
                listening = false
                onSelect(ControlPreferences.hotkeyButton(code))
            }
            Text(stringResource(R.string.controls_hotkeys_one_button_prompt))
        },
        confirmButton = { TextButton(onClick = { listening = false }) { Text(stringResource(R.string.cancel)) } }
    )
    Surface(
        onClick = { expanded = true },
        shape = neonShape(14.dp),
        color = MaterialTheme.colorScheme.surfaceContainerHigh,
        modifier = Modifier.fillMaxWidth().padding(horizontal = ItemInset)
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 14.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text(label, style = MaterialTheme.typography.titleSmall, modifier = Modifier.weight(1f))
            Box {
                Text(
                    when {
                        partner == null -> stringResource(R.string.controls_remap_disabled)
                        button != null -> gamepadKeyLabel(button)
                        else -> "Select + ${PadKeys.label(partner)}"
                    },
                    style = MaterialTheme.typography.titleSmall,
                    color = MaterialTheme.colorScheme.primary
                )
                AppMenu(expanded = expanded, onDismissRequest = { expanded = false }, minWidth = 180.dp) {
                    AppMenuItem(
                        text = stringResource(R.string.controls_remap_disabled),
                        selected = partner == null,
                        onClick = { expanded = false; onSelect(null) }
                    )
                    AppMenuItem(
                        text = stringResource(R.string.controls_hotkeys_one_button),
                        selected = button != null,
                        onClick = { expanded = false; listening = true }
                    )
                    ControlPreferences.HOTKEY_PARTNERS.forEach { key ->
                        AppMenuItem(
                            text = "Select + ${PadKeys.label(key)}",
                            selected = partner == key,
                            onClick = { expanded = false; onSelect(key) }
                        )
                    }
                }
            }
        }
    }
}

private val HandleStyleNames = listOf(
    ControlPreferences.GAME_MENU_HANDLE_STYLE_PILL to R.string.game_menu_handle_style_pill,
    ControlPreferences.GAME_MENU_HANDLE_STYLE_GLASS to R.string.game_menu_handle_style_glass,
    ControlPreferences.GAME_MENU_HANDLE_STYLE_NEON to R.string.game_menu_handle_style_neon,
    ControlPreferences.GAME_MENU_HANDLE_STYLE_TAB to R.string.game_menu_handle_style_tab,
    ControlPreferences.GAME_MENU_HANDLE_STYLE_DOTS to R.string.game_menu_handle_style_dots
)

/** The game-menu edge handle: on/off, then style (with live previews), gestures, dock, side, size, opacity and position. */
@Composable
internal fun GameMenuEdgeHandleSettingsContent() {
    val context = LocalContext.current
    val preferences = remember(context) { ControlPreferences(context) }
    val settings by preferences.gameMenuHandleSettings.collectAsState(initial = preferences.currentGameMenuHandleSettings)
    val skinId by preferences.gameMenuHandleSkin.collectAsState(initial = preferences.gameMenuHandleSkinValue)
    val hubSkins = rememberHubChoices(StoreKind.HANDLE) { app, id -> StoreHandleSkins.load(app, id) }
    val chooseHubSkin = rememberHubChooser()

    SettingToggleRow(
        title = stringResource(R.string.game_menu_edge_handle),
        description = withHelp(stringResource(R.string.game_menu_edge_handle_desc), stringResource(R.string.game_menu_edge_handle_help)),
        checked = settings.enabled,
        onCheckedChange = preferences::setGameMenuEdgeHandle,
        onResetDefault = { preferences.setGameMenuEdgeHandle(true) },
        icon = Icons.Rounded.Menu
    )
    if (!settings.enabled) return

    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text(
            text = stringResource(R.string.game_menu_handle_style),
            style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Medium),
            modifier = Modifier.padding(horizontal = ItemInset)
                .settingsJumpAnchor(stringResource(R.string.game_menu_handle_style))
        )
        FadingLazyRow(
            modifier = Modifier.fillMaxWidth().tvFocusGroup(),
            contentPadding = PaddingValues(horizontal = ItemInset),
            horizontalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            // An applied Hub skin replaces the built-in styles; picking a style switches back to it.
            items(hubSkins.orEmpty()) { hubSkin ->
                val skin = rememberGameMenuHandleSkin(hubSkin.id)
                HandleStylePreview(
                    look = skin?.let {
                        GameMenuHandleLook(
                            style = settings.style,
                            sizePercent = settings.sizePercent,
                            opacityPercent = settings.opacityPercent,
                            left = settings.left,
                            skin = it
                        )
                    },
                    label = hubSkin.name,
                    selected = hubSkin.id == skinId,
                    onClick = { chooseHubSkin(hubSkin) }
                )
            }
            items(HandleStyleNames) { (value, label) ->
                HandleStylePreview(
                    look = GameMenuHandleLook(style = value, sizePercent = settings.sizePercent, opacityPercent = settings.opacityPercent, left = settings.left),
                    label = stringResource(label),
                    selected = !hubSkins.isInUse(skinId) && value == settings.style,
                    onClick = {
                        preferences.setGameMenuHandleStyle(value)
                        preferences.setGameMenuHandleSkin(null)
                    }
                )
            }
        }
        StoreEntryButton(tab = "gamemenu", horizontalPadding = ItemInset)
    }
    SettingChoiceRow(
        title = stringResource(R.string.game_menu_handle_gestures),
        description = stringResource(R.string.game_menu_handle_gestures_help_v),
        onResetDefault = { preferences.setGameMenuHandleGestures(ControlPreferences.GAME_MENU_HANDLE_GESTURES_TAP_DOCK) }
    ) {
        listOf(
            ControlPreferences.GAME_MENU_HANDLE_GESTURES_TAP_DOCK to R.string.game_menu_handle_gestures_tap_dock,
            ControlPreferences.GAME_MENU_HANDLE_GESTURES_PULL_DOCK to R.string.game_menu_handle_gestures_pull_dock,
            ControlPreferences.GAME_MENU_HANDLE_GESTURES_MENU_ONLY to R.string.game_menu_handle_gestures_menu_only,
            ControlPreferences.GAME_MENU_HANDLE_GESTURES_DOCK_ONLY to R.string.game_menu_handle_gestures_dock_only
        ).forEach { (value, label) ->
            ChoiceChip(selected = settings.gestures == value, label = stringResource(label)) { preferences.setGameMenuHandleGestures(value) }
        }
    }
    if (settings.gestures != ControlPreferences.GAME_MENU_HANDLE_GESTURES_MENU_ONLY) {
        QuickDockActionsEditor(
            entries = settings.dock,
            menuLocked = settings.gestures == ControlPreferences.GAME_MENU_HANDLE_GESTURES_DOCK_ONLY,
            onChange = preferences::setQuickDockActions
        )
    }
    SettingChoiceRow(
        title = stringResource(R.string.game_menu_handle_side),
        description = stringResource(R.string.help_input_handle_side),
        onResetDefault = { preferences.setGameMenuHandleLeft(false) }
    ) {
        ChoiceChip(selected = !settings.left, label = stringResource(R.string.game_menu_handle_side_right)) { preferences.setGameMenuHandleLeft(false) }
        ChoiceChip(selected = settings.left, label = stringResource(R.string.game_menu_handle_side_left)) { preferences.setGameMenuHandleLeft(true) }
    }
    SettingSliderRow(
        title = stringResource(R.string.game_menu_handle_size),
        description = stringResource(R.string.help_input_handle_size),
        valueText = "${settings.sizePercent}%",
        onResetDefault = { preferences.setGameMenuHandleSize(ControlPreferences.DEFAULT_GAME_MENU_HANDLE_SIZE) }
    ) {
        SyncedSlider(
            value = settings.sizePercent.toFloat(),
            onValueChange = { preferences.setGameMenuHandleSize((it / 10f).roundToInt() * 10) },
            valueRange = ControlPreferences.MIN_GAME_MENU_HANDLE_SIZE.toFloat()..ControlPreferences.MAX_GAME_MENU_HANDLE_SIZE.toFloat(),
            steps = (ControlPreferences.MAX_GAME_MENU_HANDLE_SIZE - ControlPreferences.MIN_GAME_MENU_HANDLE_SIZE) / 10 - 1
        )
    }
    SettingSliderRow(
        title = stringResource(R.string.game_menu_handle_opacity),
        description = stringResource(R.string.help_input_handle_opacity),
        valueText = "${settings.opacityPercent}%",
        onResetDefault = { preferences.setGameMenuHandleOpacity(ControlPreferences.DEFAULT_GAME_MENU_HANDLE_OPACITY) }
    ) {
        SyncedSlider(
            value = settings.opacityPercent.toFloat(),
            onValueChange = { preferences.setGameMenuHandleOpacity((it / 5f).roundToInt() * 5) },
            valueRange = ControlPreferences.MIN_GAME_MENU_HANDLE_OPACITY.toFloat()..ControlPreferences.MAX_GAME_MENU_HANDLE_OPACITY.toFloat(),
            steps = (ControlPreferences.MAX_GAME_MENU_HANDLE_OPACITY - ControlPreferences.MIN_GAME_MENU_HANDLE_OPACITY) / 5 - 1
        )
    }
    Column(modifier = Modifier.padding(horizontal = ItemInset)) {
        Text(
            text = stringResource(R.string.game_menu_handle_move_hint),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        if (settings.position != ControlPreferences.DEFAULT_GAME_MENU_HANDLE_POSITION) {
            TextButton(onClick = {
                preferences.setGameMenuHandlePosition(ControlPreferences.DEFAULT_GAME_MENU_HANDLE_POSITION)
            }) { Text(stringResource(R.string.game_menu_handle_reset_position)) }
        }
    }
}

/** A tiny "game screen" with the handle drawn on its edge, so each style can be judged before choosing it. */
@Composable
private fun HandleStylePreview(
    /** Null while its pictures are being read: the card stays empty. */
    look: GameMenuHandleLook?,
    label: String,
    selected: Boolean,
    onClick: () -> Unit
) {
    val scheme = MaterialTheme.colorScheme
    val shape = neonShape(16.dp)
    Column(
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(6.dp)
    ) {
        Surface(
            modifier = Modifier
                .size(width = 76.dp, height = 96.dp)
                .tvChosen(selected)
                .focusFrame(shape, outlined = selected)
                .selectable(selected = selected, role = Role.RadioButton, onClick = onClick),
            shape = shape,
            color = Color.Transparent,
            border = BorderStroke(
                if (selected) 2.dp else 1.dp,
                if (selected) scheme.primary else scheme.outlineVariant.copy(alpha = 0.6f)
            )
        ) {
            Box(
                modifier = Modifier
                    .clip(shape)
                    .background(Brush.linearGradient(listOf(Color(0xFF1B2433), Color(0xFF0B0E14), Color(0xFF1E1A2B)))),
                contentAlignment = if (look?.left == true) AbsoluteAlignment.CenterLeft else AbsoluteAlignment.CenterRight
            ) {
                // Previews draw at a fixed size so the cards stay comparable; the size slider still shows live.
                if (look != null) GameMenuHandleGlyph(look = look.copy(sizePercent = look.sizePercent.coerceAtMost(110)), progress = 0f)
            }
        }
        Text(
            text = label,
            style = MaterialTheme.typography.labelMedium,
            color = if (selected) scheme.primary else scheme.onSurfaceVariant,
            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
            textAlign = TextAlign.Center,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.width(76.dp)
        )
    }
}

/** Which buttons the quick-actions dock shows and in what order. */
@Composable
private fun QuickDockActionsEditor(
    entries: List<QuickDockEntry>,
    menuLocked: Boolean,
    onChange: (List<QuickDockEntry>) -> Unit
) {
    val tv = LocalTvUiEnvironment.current.enabled
    val enabledCount = entries.count { it.enabled }
    val description: @Composable () -> Unit = {
        Text(
            text = stringResource(R.string.game_dock_actions_desc),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(horizontal = ItemInset)
        )
    }
    val buttons: @Composable () -> Unit = {
        entries.forEachIndexed { index, entry ->
            // With "quick actions only" the dock is the handle's only way to the menu, so it stays.
            val locked = menuLocked && entry.id == QuickDockActionId.MENU
            QuickDockEditorRow(
                entry = entry,
                visible = entry.enabled || locked,
                required = locked || (entry.enabled && enabledCount <= 1),
                canMoveUp = index > 0,
                canMoveDown = index < entries.lastIndex,
                onVisibleChange = { onChange(QuickDockConfig.setEnabled(entries, entry.id, it)) },
                onMoveUp = { onChange(QuickDockConfig.move(entries, index, -1)) },
                onMoveDown = { onChange(QuickDockConfig.move(entries, index, 1)) },
                // A sixth button cannot be switched on; turn another one off first.
                switchEnabled = entry.enabled || enabledCount < QuickDockConfig.MAX_VISIBLE
            )
        }
        if (entries != QuickDockConfig.DEFAULT) {
            TextButton(
                onClick = { onChange(QuickDockConfig.DEFAULT) },
                modifier = Modifier.padding(horizontal = ItemInset)
            ) { Text(stringResource(R.string.game_dock_actions_reset)) }
        }
    }
    if (!tv) {
        FoldingListCard(
            key = "quick-dock",
            icon = Icons.Rounded.Bolt,
            title = stringResource(R.string.game_dock_actions_title),
            summary = stringResource(R.string.game_dock_actions_count, enabledCount, QuickDockConfig.MAX_VISIBLE),
            modifier = Modifier.padding(horizontal = ItemInset)
        ) {
            description()
            buttons()
        }
        return
    }
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text(
            text = stringResource(R.string.game_dock_actions_title),
            style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Medium),
            modifier = Modifier.padding(horizontal = ItemInset)
        )
        description()
        Text(
            text = stringResource(R.string.game_dock_actions_count, enabledCount, QuickDockConfig.MAX_VISIBLE),
            style = MaterialTheme.typography.labelMedium,
            color = if (enabledCount >= QuickDockConfig.MAX_VISIBLE) MaterialTheme.colorScheme.primary
            else MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(horizontal = ItemInset)
        )
        buttons()
    }
}

/** A card with a list that would take a whole screen: a press unfolds it, and it stays as it was left. */
@Composable
internal fun FoldingListCard(
    key: String,
    icon: ImageVector,
    title: String,
    summary: String,
    modifier: Modifier = Modifier,
    content: @Composable ColumnScope.() -> Unit
) {
    var open by rememberSaveable(key) { mutableStateOf(false) }
    val turn by animateFloatAsState(if (open) 180f else 0f, label = "fold")
    val shape = neonShape(20.dp)
    Surface(
        modifier = modifier.fillMaxWidth().settingsJumpAnchor(title),
        shape = shape,
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.32f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.5f))
    ) {
        Column {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .focusFrame(shape)
                    .clip(shape)
                    .clickable { open = !open }
                    .semantics { stateDescription = summary }
                    .padding(horizontal = 16.dp, vertical = 14.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Icon(icon, null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(24.dp))
                Column(Modifier.weight(1f).padding(horizontal = 14.dp)) {
                    Text(title, style = MaterialTheme.typography.titleSmall.copy(fontWeight = FontWeight.SemiBold))
                    Text(summary, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
                Icon(
                    Icons.Rounded.KeyboardArrowDown, null, tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.graphicsLayer { rotationZ = turn }
                )
            }
            AnimatedVisibility(open, enter = expandVertically() + fadeIn(), exit = shrinkVertically() + fadeOut()) {
                Column(
                    modifier = Modifier.fillMaxWidth().padding(bottom = 14.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                    content = content
                )
            }
        }
    }
}

@Composable
private fun QuickDockEditorRow(
    entry: QuickDockEntry,
    visible: Boolean,
    required: Boolean,
    canMoveUp: Boolean,
    canMoveDown: Boolean,
    onVisibleChange: (Boolean) -> Unit,
    onMoveUp: () -> Unit,
    onMoveDown: () -> Unit,
    switchEnabled: Boolean
) {
    Surface(
        modifier = Modifier.fillMaxWidth().padding(horizontal = ItemInset),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.32f)
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Icon(quickDockIcon(entry.id), null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(22.dp))
            Text(quickDockLabel(entry.id), modifier = Modifier.weight(1f).padding(start = 12.dp), style = MaterialTheme.typography.bodyLarge)
            IconButton(onClick = onMoveUp, enabled = canMoveUp) { Icon(Icons.Rounded.KeyboardArrowUp, null) }
            IconButton(onClick = onMoveDown, enabled = canMoveDown) { Icon(Icons.Rounded.KeyboardArrowDown, null) }
            if (required) {
                Icon(
                    Icons.Rounded.Lock,
                    stringResource(R.string.settings_game_menu_required),
                    modifier = Modifier.padding(12.dp).size(20.dp)
                )
            } else {
                Switch(checked = visible, onCheckedChange = onVisibleChange, enabled = switchEnabled)
            }
        }
    }
}

/**
 * Gamepad stick tuning (EmuCoreX): negative dead zone, anti-dead zone and response curve for each
 * stick. They are VitaCoreConfig fields, so a game's profile can override them like any other setting.
 */
@Composable
internal fun GamepadStickTuningRows(
    config: com.sbro.emucorev.core.VitaCoreConfig,
    defaults: com.sbro.emucorev.core.VitaCoreConfig,
    enabled: Boolean,
    onChange: ((com.sbro.emucorev.core.VitaCoreConfig) -> com.sbro.emucorev.core.VitaCoreConfig) -> Unit
) {
    data class Row(
        val title: Int,
        val help: Int,
        val value: Int,
        val range: IntRange,
        val step: Int,
        val reset: (com.sbro.emucorev.core.VitaCoreConfig) -> com.sbro.emucorev.core.VitaCoreConfig,
        val set: (com.sbro.emucorev.core.VitaCoreConfig, Int) -> com.sbro.emucorev.core.VitaCoreConfig
    )
    val rows = listOf(
        Row(R.string.settings_gamepad_left_stick_negative_deadzone, R.string.settings_help_gamepad_stick_negative_deadzone,
            config.gamepadLeftStickNegativeDeadzone, 0..30, 1,
            { it.copy(gamepadLeftStickNegativeDeadzone = defaults.gamepadLeftStickNegativeDeadzone) },
            { c, v -> c.copy(gamepadLeftStickNegativeDeadzone = v) }),
        Row(R.string.settings_gamepad_right_stick_negative_deadzone, R.string.settings_help_gamepad_stick_negative_deadzone,
            config.gamepadRightStickNegativeDeadzone, 0..30, 1,
            { it.copy(gamepadRightStickNegativeDeadzone = defaults.gamepadRightStickNegativeDeadzone) },
            { c, v -> c.copy(gamepadRightStickNegativeDeadzone = v) }),
        Row(R.string.settings_gamepad_left_stick_anti_deadzone, R.string.settings_help_gamepad_stick_anti_deadzone,
            config.gamepadLeftStickAntiDeadzone, 0..50, 1,
            { it.copy(gamepadLeftStickAntiDeadzone = defaults.gamepadLeftStickAntiDeadzone) },
            { c, v -> c.copy(gamepadLeftStickAntiDeadzone = v) }),
        Row(R.string.settings_gamepad_right_stick_anti_deadzone, R.string.settings_help_gamepad_stick_anti_deadzone,
            config.gamepadRightStickAntiDeadzone, 0..50, 1,
            { it.copy(gamepadRightStickAntiDeadzone = defaults.gamepadRightStickAntiDeadzone) },
            { c, v -> c.copy(gamepadRightStickAntiDeadzone = v) }),
        Row(R.string.settings_gamepad_left_stick_curve, R.string.settings_help_gamepad_stick_curve,
            config.gamepadLeftStickCurve, 50..200, 5,
            { it.copy(gamepadLeftStickCurve = defaults.gamepadLeftStickCurve) },
            { c, v -> c.copy(gamepadLeftStickCurve = v) }),
        Row(R.string.settings_gamepad_right_stick_curve, R.string.settings_help_gamepad_stick_curve,
            config.gamepadRightStickCurve, 50..200, 5,
            { it.copy(gamepadRightStickCurve = defaults.gamepadRightStickCurve) },
            { c, v -> c.copy(gamepadRightStickCurve = v) })
    )
    rows.forEach { row ->
        SettingSliderRow(
            title = stringResource(row.title),
            description = stringResource(row.help),
            valueText = "${row.value}%",
            onResetDefault = { onChange(row.reset) }
        ) {
            SyncedSlider(
                enabled = enabled,
                value = row.value.toFloat(),
                onValueChange = { raw ->
                    val snapped = ((raw / row.step).roundToInt() * row.step).coerceIn(row.range.first, row.range.last)
                    onChange { config -> row.set(config, snapped) }
                },
                valueRange = row.range.first.toFloat()..row.range.last.toFloat(),
                steps = (row.range.last - row.range.first) / row.step - 1
            )
        }
    }
}
