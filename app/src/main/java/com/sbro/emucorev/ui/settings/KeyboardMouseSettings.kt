// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import com.sbro.emucorev.core.LocalTvUiEnvironment
import androidx.compose.ui.unit.Dp
import com.sbro.emucorev.ui.theme.CardContentPadding
import com.sbro.emucorev.ui.common.horizontalBleed
import com.sbro.emucorev.ui.common.sliderHelp
import com.sbro.emucorev.ui.common.sliderGroup
import com.sbro.emucorev.ui.common.SliderFocus
import com.sbro.emucorev.ui.common.helpAside
import com.sbro.emucorev.ui.common.HelpAside
import com.sbro.emucorev.ui.common.NameAndChoices
import androidx.compose.foundation.BorderStroke
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.compose.ui.window.DialogWindowProvider
import com.sbro.emucorev.ui.common.AppAlertDialog
import com.sbro.emucorev.ui.common.SettingsStyledDialog
import com.sbro.emucorev.ui.common.controllerFocus
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Keyboard
import androidx.compose.material.icons.rounded.Mouse
import androidx.compose.material.icons.rounded.SettingsSuggest
import com.sbro.emucorev.ui.common.tvFocusGroup
import com.sbro.emucorev.ui.theme.style.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.common.SyncedSlider
import androidx.compose.material3.SliderDefaults
import com.sbro.emucorev.ui.theme.style.Surface
import com.sbro.emucorev.ui.theme.style.Switch
import androidx.compose.material3.Text
import com.sbro.emucorev.ui.theme.style.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.core.KeyboardMouseActions
import com.sbro.emucorev.core.KeyboardMouseBindings
import com.sbro.emucorev.core.KeyboardMouseManager
import com.sbro.emucorev.core.input.DialogInputCallback
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.KeyboardMouseSettings
import com.sbro.emucorev.ui.common.SectionCard
import com.sbro.emucorev.ui.common.TitleWithHelp
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.common.fadingHorizontalScroll

private enum class KeyboardMouseMappingSource {
    KEYBOARD,
    MOUSE
}

@Composable
fun GlobalKeyboardMouseSettingsSection(showTitle: Boolean = true) {
    val context = LocalContext.current
    val preferences = remember(context) { AppPreferences(context.applicationContext) }
    val settings by KeyboardMouseManager.globalSettings.collectAsState()
    val connection by KeyboardMouseManager.connection.collectAsState()

    KeyboardMouseSettingsContent(
        settings = settings,
        onSettingsChange = { updated -> preferences.keyboardMouseSettings = updated },
        connection = connection,
        showTitle = showTitle,
        contextNote = stringResource(R.string.settings_keyboard_mouse_global_note)
    )
}

@Composable
fun PerGameKeyboardMouseSettingsSection(
    override: KeyboardMouseSettings?,
    globalSettings: KeyboardMouseSettings,
    onOverrideChange: (KeyboardMouseSettings?) -> Unit,
    showTitle: Boolean = true
) {
    val connection by KeyboardMouseManager.connection.collectAsState()
    KeyboardMouseSettingsContent(
        settings = override ?: globalSettings,
        onSettingsChange = onOverrideChange,
        connection = connection,
        showTitle = showTitle,
        contextNote = stringResource(
            if (override == null) {
                R.string.settings_keyboard_mouse_global_note
            } else {
                R.string.settings_keyboard_mouse_game_desc
            }
        ),
        onUseGlobal = if (override != null) {
            { onOverrideChange(null) }
        } else {
            null
        }
    )
}

@Composable
fun KeyboardMouseSettingsDialog(
    settings: KeyboardMouseSettings,
    onSettingsChange: (KeyboardMouseSettings) -> Unit,
    onDismiss: () -> Unit,
    onUseGlobal: (() -> Unit)? = null
) {
    val connection by KeyboardMouseManager.connection.collectAsState()
    SettingsStyledDialog(
        title = stringResource(R.string.settings_keyboard_mouse_section),
        eyebrow = stringResource(R.string.app_name_emucorev),
        icon = Icons.Rounded.Keyboard,
        onDismissRequest = onDismiss,
        edgeToEdgeContent = true
    ) {
        KeyboardMouseSettingsContent(
            settings = settings,
            onSettingsChange = onSettingsChange,
            connection = connection,
            showTitle = false,
            contextNote = stringResource(R.string.settings_keyboard_mouse_game_desc),
            onUseGlobal = onUseGlobal
        )
        TextButton(onClick = onDismiss, modifier = Modifier.fillMaxWidth()) {
            Text(stringResource(R.string.close))
        }
    }
}

@Composable
private fun KeyboardMouseSettingsContent(
    settings: KeyboardMouseSettings,
    onSettingsChange: (KeyboardMouseSettings) -> Unit,
    connection: KeyboardMouseManager.ConnectionState,
    showTitle: Boolean,
    contextNote: String,
    onUseGlobal: (() -> Unit)? = null
) {
    var mappingSource by remember { mutableStateOf<KeyboardMouseMappingSource?>(null) }

    // How far the card keeps the rows of chips from its edges; a TV has the name beside them.
    val rowInset = if (LocalTvUiEnvironment.current.enabled) 0.dp else if (showTitle) CardContentPadding else 16.dp
    val content: @Composable () -> Unit = {
        KeyboardMouseToggleRow(
            icon = Icons.Rounded.Keyboard,
            title = stringResource(R.string.settings_keyboard_input),
            subtitle = stringResource(R.string.settings_keyboard_input_desc),
            checked = settings.keyboardEnabled,
            onCheckedChange = { enabled ->
                onSettingsChange(settings.copy(keyboardEnabled = enabled))
            }
        )
        if (settings.keyboardEnabled) {
            KeyboardMouseChoiceSection(
                rowInset = rowInset,
                title = stringResource(R.string.settings_keyboard_target_player),
                options = listOf(
                    0 to stringResource(R.string.settings_gamepad_player_1),
                    1 to stringResource(R.string.settings_gamepad_player_2)
                ),
                selectedValue = settings.keyboardTargetPad,
                onSelect = { padIndex ->
                    onSettingsChange(settings.copy(keyboardTargetPad = padIndex))
                },
                helpText = stringResource(R.string.help_input_keyboard_player)
            )
            KeyboardMouseClickRow(
                icon = Icons.Rounded.Keyboard,
                label = stringResource(R.string.settings_keyboard_mapping_title),
                value = stringResource(R.string.settings_keyboard_mapping_desc),
                onClick = { mappingSource = KeyboardMouseMappingSource.KEYBOARD }
            )
        }
        KeyboardMouseToggleRow(
            icon = Icons.Rounded.Mouse,
            title = stringResource(R.string.settings_mouse_input),
            subtitle = stringResource(R.string.settings_mouse_input_desc),
            checked = settings.mouseEnabled,
            onCheckedChange = { enabled ->
                onSettingsChange(settings.copy(mouseEnabled = enabled))
            }
        )
        if (settings.mouseEnabled) {
            KeyboardMouseChoiceSection(
                rowInset = rowInset,
                title = stringResource(R.string.settings_mouse_target_player),
                options = listOf(
                    0 to stringResource(R.string.settings_gamepad_player_1),
                    1 to stringResource(R.string.settings_gamepad_player_2)
                ),
                selectedValue = settings.mouseTargetPad,
                onSelect = { padIndex ->
                    onSettingsChange(settings.copy(mouseTargetPad = padIndex))
                },
                helpText = stringResource(R.string.help_input_mouse_player)
            )
            KeyboardMouseClickRow(
                icon = Icons.Rounded.Mouse,
                label = stringResource(R.string.settings_mouse_mapping_title),
                value = stringResource(R.string.settings_mouse_mapping_desc),
                onClick = { mappingSource = KeyboardMouseMappingSource.MOUSE }
            )
            KeyboardMouseToggleRow(
                icon = Icons.Rounded.Mouse,
                title = stringResource(R.string.settings_mouse_capture),
                subtitle = stringResource(R.string.settings_mouse_capture_desc),
                checked = settings.mouseCaptureCursor,
                onCheckedChange = { enabled ->
                    onSettingsChange(settings.copy(mouseCaptureCursor = enabled))
                }
            )
            KeyboardMouseToggleRow(
                icon = Icons.Rounded.Mouse,
                title = stringResource(R.string.settings_mouse_left_handed),
                subtitle = stringResource(R.string.settings_mouse_left_handed_desc),
                checked = settings.mouseLeftHanded,
                onCheckedChange = { enabled ->
                    onSettingsChange(settings.copy(mouseLeftHanded = enabled))
                }
            )
            KeyboardMouseChoiceSection(
                rowInset = rowInset,
                title = stringResource(R.string.settings_mouse_wheel),
                options = listOf(
                    AppPreferences.MOUSE_WHEEL_OFF to stringResource(R.string.settings_mouse_wheel_off),
                    AppPreferences.MOUSE_WHEEL_DPAD to stringResource(R.string.settings_mouse_wheel_dpad),
                    AppPreferences.MOUSE_WHEEL_TRIGGERS to stringResource(R.string.settings_mouse_wheel_triggers),
                    AppPreferences.MOUSE_WHEEL_LEFT_STICK to stringResource(R.string.settings_mouse_wheel_left_stick),
                    AppPreferences.MOUSE_WHEEL_RIGHT_STICK to stringResource(R.string.settings_mouse_wheel_right_stick),
                    AppPreferences.MOUSE_WHEEL_SHOULDERS to stringResource(R.string.settings_mouse_wheel_shoulders)
                ),
                selectedValue = settings.mouseWheelMode,
                onSelect = { mode ->
                    onSettingsChange(settings.copy(mouseWheelMode = mode))
                },
                helpText = stringResource(R.string.help_input_mouse_wheel)
            )
            if (settings.mouseWheelMode != AppPreferences.MOUSE_WHEEL_OFF) {
                KeyboardMouseSliderItem(
                    title = stringResource(R.string.settings_mouse_wheel_pulse),
                    helpText = stringResource(R.string.help_input_mouse_wheel_pulse),
                    value = settings.mouseWheelPulseMs,
                    range = AppPreferences.MOUSE_WHEEL_PULSE_MIN_MS.toFloat()..
                        AppPreferences.MOUSE_WHEEL_PULSE_MAX_MS.toFloat(),
                    valueSuffix = " ms",
                    onValueChange = { value ->
                        onSettingsChange(settings.copy(mouseWheelPulseMs = value))
                    }
                )
            }
            KeyboardMouseChoiceSection(
                rowInset = rowInset,
                title = stringResource(R.string.settings_mouse_aim_mode),
                options = listOf(
                    AppPreferences.MOUSE_AIM_OFF to stringResource(R.string.settings_mouse_aim_off),
                    AppPreferences.MOUSE_AIM_RIGHT_STICK to stringResource(R.string.settings_mouse_aim_right_stick),
                    AppPreferences.MOUSE_AIM_LEFT_STICK to stringResource(R.string.settings_mouse_aim_left_stick)
                ),
                selectedValue = settings.mouseAimMode,
                onSelect = { mode ->
                    onSettingsChange(settings.copy(mouseAimMode = mode))
                },
                helpText = stringResource(R.string.settings_mouse_aim_mode_desc)
            )
            if (settings.mouseAimMode != KeyboardMouseBindings.MOUSE_AIM_OFF) {
                KeyboardMouseSliderItem(
                    title = stringResource(R.string.settings_mouse_sensitivity),
                    helpText = stringResource(R.string.settings_mouse_sensitivity_desc),
                    value = settings.mouseSensitivity,
                    range = AppPreferences.MOUSE_SENSITIVITY_MIN.toFloat()..
                        AppPreferences.MOUSE_SENSITIVITY_MAX.toFloat(),
                    onValueChange = { value ->
                        onSettingsChange(settings.copy(mouseSensitivity = value))
                    }
                )
                KeyboardMouseSliderItem(
                    title = stringResource(R.string.settings_mouse_vertical_sensitivity),
                    helpText = stringResource(R.string.help_input_mouse_vertical_sensitivity),
                    value = settings.mouseVerticalSensitivity,
                    range = AppPreferences.MOUSE_VERTICAL_SENSITIVITY_MIN.toFloat()..
                        AppPreferences.MOUSE_VERTICAL_SENSITIVITY_MAX.toFloat(),
                    onValueChange = { value ->
                        onSettingsChange(settings.copy(mouseVerticalSensitivity = value))
                    }
                )
                KeyboardMouseSliderItem(
                    title = stringResource(R.string.settings_mouse_smoothing),
                    helpText = stringResource(R.string.settings_mouse_smoothing_desc),
                    value = settings.mouseSmoothing,
                    range = AppPreferences.MOUSE_SMOOTHING_MIN.toFloat()..
                        AppPreferences.MOUSE_SMOOTHING_MAX.toFloat(),
                    onValueChange = { value ->
                        onSettingsChange(settings.copy(mouseSmoothing = value))
                    }
                )
                KeyboardMouseSliderItem(
                    title = stringResource(R.string.settings_mouse_deadzone),
                    helpText = stringResource(R.string.help_input_mouse_deadzone),
                    value = settings.mouseAimDeadzone,
                    range = AppPreferences.MOUSE_DEADZONE_MIN.toFloat()..
                        AppPreferences.MOUSE_DEADZONE_MAX.toFloat(),
                    onValueChange = { value ->
                        onSettingsChange(settings.copy(mouseAimDeadzone = value))
                    }
                )
                KeyboardMouseToggleRow(
                    icon = Icons.Rounded.Mouse,
                    title = stringResource(R.string.settings_mouse_invert_x),
                    subtitle = stringResource(R.string.settings_mouse_invert_x_desc),
                    checked = settings.mouseInvertX,
                    onCheckedChange = { enabled ->
                        onSettingsChange(settings.copy(mouseInvertX = enabled))
                    }
                )
                KeyboardMouseToggleRow(
                    icon = Icons.Rounded.Mouse,
                    title = stringResource(R.string.settings_mouse_invert_y),
                    subtitle = stringResource(R.string.settings_mouse_invert_y_desc),
                    checked = settings.mouseInvertY,
                    onCheckedChange = { enabled ->
                        onSettingsChange(settings.copy(mouseInvertY = enabled))
                    }
                )
            }
        }
        if (settings.keyboardEnabled || settings.mouseEnabled) {
            KeyboardMouseNote(text = contextNote)
        }
        if (connection.keyboardConnected) {
            KeyboardMouseNote(text = stringResource(R.string.settings_keyboard_connected))
        }
        if (connection.mouseConnected) {
            KeyboardMouseNote(text = stringResource(R.string.settings_mouse_connected))
        }
        KeyboardMouseClickRow(
            icon = Icons.Rounded.SettingsSuggest,
            label = stringResource(R.string.settings_keyboard_mouse_mapping_reset_title),
            value = stringResource(R.string.settings_keyboard_mouse_mapping_reset_desc),
            onClick = {
                onSettingsChange(
                    settings.copy(
                        keyboardBindingsByPad = settings.keyboardBindingsByPad - settings.keyboardTargetPad,
                        mouseBindingsByPad = settings.mouseBindingsByPad - settings.mouseTargetPad
                    )
                )
            }
        )
        onUseGlobal?.let { useGlobal ->
            KeyboardMouseClickRow(
                icon = Icons.Rounded.SettingsSuggest,
                label = stringResource(R.string.settings_keyboard_mouse_use_global),
                value = stringResource(R.string.settings_keyboard_mouse_use_global_desc),
                onClick = useGlobal
            )
        }
    }

    if (showTitle) {
        SectionCard(title = stringResource(R.string.settings_keyboard_mouse_section)) {
            content()
        }
    } else {
        Column(modifier = Modifier.padding(horizontal = 16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            content()
        }
    }

    mappingSource?.let { source ->
        KeyboardMouseMappingDialog(
            settings = settings,
            onSettingsChange = onSettingsChange,
            initialSource = source,
            onDismiss = { mappingSource = null }
        )
    }
}

@Composable
private fun KeyboardMouseMappingDialog(
    settings: KeyboardMouseSettings,
    onSettingsChange: (KeyboardMouseSettings) -> Unit,
    initialSource: KeyboardMouseMappingSource,
    onDismiss: () -> Unit
) {
    val capture by KeyboardMouseManager.bindingCapture.collectAsState()
    var selectedPad by rememberSaveable {
        mutableIntStateOf(
            if (initialSource == KeyboardMouseMappingSource.MOUSE) {
                settings.mouseTargetPad
            } else {
                settings.keyboardTargetPad
            }
        )
    }
    var source by rememberSaveable { mutableIntStateOf(initialSource.ordinal) }
    val mappingSource = if (source == KeyboardMouseMappingSource.MOUSE.ordinal) {
        KeyboardMouseMappingSource.MOUSE
    } else {
        KeyboardMouseMappingSource.KEYBOARD
    }

    SettingsStyledDialog(
        title = stringResource(if (mappingSource == KeyboardMouseMappingSource.MOUSE) R.string.settings_mouse_mapping_title else R.string.settings_keyboard_mapping_title),
        eyebrow = stringResource(R.string.app_name_emucorev),
        icon = if (mappingSource == KeyboardMouseMappingSource.MOUSE) Icons.Rounded.Mouse else Icons.Rounded.Keyboard,
        onDismissRequest = onDismiss,
        edgeToEdgeContent = true
    ) {
        Row(modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            listOf(0, 1).forEach { padIndex ->
                FilterChip(
                    shape = neonChipShape(),
                    selected = selectedPad == padIndex,
                    onClick = { selectedPad = padIndex },
                    colors = keyboardMouseChipColors(),
                    label = {
                        Text(
                            stringResource(
                                if (padIndex == 0) {
                                    R.string.settings_gamepad_player_1
                                } else {
                                    R.string.settings_gamepad_player_2
                                }
                            )
                        )
                    }
                )
            }
        }
        Row(modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            FilterChip(
                shape = neonChipShape(),
                selected = mappingSource == KeyboardMouseMappingSource.KEYBOARD,
                onClick = { source = KeyboardMouseMappingSource.KEYBOARD.ordinal },
                colors = keyboardMouseChipColors(),
                label = { Text(stringResource(R.string.settings_keyboard_mouse_source_keyboard)) }
            )
            FilterChip(
                shape = neonChipShape(),
                selected = mappingSource == KeyboardMouseMappingSource.MOUSE,
                onClick = { source = KeyboardMouseMappingSource.MOUSE.ordinal },
                colors = keyboardMouseChipColors(),
                label = { Text(stringResource(R.string.settings_keyboard_mouse_source_mouse)) }
            )
        }
        Text(
            modifier = Modifier.padding(horizontal = 16.dp),
            text = stringResource(
                if (mappingSource == KeyboardMouseMappingSource.MOUSE) {
                    R.string.settings_mouse_mapping_desc
                } else {
                    R.string.settings_keyboard_mapping_desc
                }
            ),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        val customBindings = if (mappingSource == KeyboardMouseMappingSource.MOUSE) {
            settings.mouseBindingsByPad[selectedPad].orEmpty()
        } else {
            settings.keyboardBindingsByPad[selectedPad].orEmpty()
        }
        for (action in KeyboardMouseActions.all) {
            val resolved = if (mappingSource == KeyboardMouseMappingSource.MOUSE) {
                KeyboardMouseBindings.resolveMouseBinding(action.id, customBindings)
            } else {
                KeyboardMouseBindings.resolveKeyboardBinding(action.id, customBindings)
            }
            val hasCustom = customBindings.containsKey(action.id)
            val value = when {
                resolved == null -> stringResource(R.string.settings_not_set)
                mappingSource == KeyboardMouseMappingSource.MOUSE ->
                    KeyboardMouseBindings.mouseButtonLabel(resolved)
                else -> KeyboardMouseBindings.keyboardKeyLabel(resolved)
            }
            KeyboardMouseBindingRow(
                title = keyboardMouseActionLabel(action.id),
                value = value,
                autoLabel = if (!hasCustom && resolved != null) {
                    stringResource(R.string.settings_gamepad_mapping_auto_format)
                } else {
                    null
                },
                icon = if (mappingSource == KeyboardMouseMappingSource.MOUSE) {
                    Icons.Rounded.Mouse
                } else {
                    Icons.Rounded.Keyboard
                },
                onBindClick = {
                    if (mappingSource == KeyboardMouseMappingSource.MOUSE) {
                        KeyboardMouseManager.startMouseBindingCapture(selectedPad, action.id) { button ->
                            val updated = KeyboardMouseBindings.assign(customBindings, action.id, button)
                            onSettingsChange(
                                settings.copy(
                                    mouseBindingsByPad = settings.mouseBindingsByPad +
                                        (selectedPad to updated)
                                )
                            )
                        }
                    } else {
                        KeyboardMouseManager.startKeyboardBindingCapture(selectedPad, action.id) { keyCode ->
                            val updated = KeyboardMouseBindings.assign(customBindings, action.id, keyCode)
                            onSettingsChange(
                                settings.copy(
                                    keyboardBindingsByPad = settings.keyboardBindingsByPad +
                                        (selectedPad to updated)
                                )
                            )
                        }
                    }
                },
                onClearClick = if (hasCustom || resolved != null) {
                    {
                        val updated = KeyboardMouseBindings.clear(customBindings, action.id)
                        onSettingsChange(
                            if (mappingSource == KeyboardMouseMappingSource.MOUSE) {
                                settings.copy(
                                    mouseBindingsByPad = settings.mouseBindingsByPad +
                                        (selectedPad to updated)
                                )
                            } else {
                                settings.copy(
                                    keyboardBindingsByPad = settings.keyboardBindingsByPad +
                                        (selectedPad to updated)
                                )
                            }
                        )
                    }
                } else {
                    null
                }
            )
        }
        KeyboardMouseBindingRow(
            title = stringResource(R.string.settings_keyboard_mouse_mapping_reset_title),
            value = stringResource(R.string.settings_keyboard_mouse_mapping_reset_desc),
            autoLabel = null,
            icon = Icons.Rounded.SettingsSuggest,
            valueColor = MaterialTheme.colorScheme.onSurfaceVariant,
            onBindClick = {
                onSettingsChange(
                    if (mappingSource == KeyboardMouseMappingSource.MOUSE) {
                        settings.copy(mouseBindingsByPad = settings.mouseBindingsByPad - selectedPad)
                    } else {
                        settings.copy(keyboardBindingsByPad = settings.keyboardBindingsByPad - selectedPad)
                    }
                )
            },
            onClearClick = null
        )
        TextButton(onClick = onDismiss, modifier = Modifier.fillMaxWidth()) {
            Text(stringResource(R.string.close))
        }

    }

    val activeCapture = capture
    if (activeCapture != null) {
        KeyboardMouseCapturePrompt(activeCapture)
    }
}

@Composable
private fun KeyboardMouseCapturePrompt(capture: KeyboardMouseManager.BindingCapture) {
    AppAlertDialog(
        onDismissRequest = { KeyboardMouseManager.cancelBindingCapture() },
        icon = {
            Icon(
                imageVector = if (capture.source == KeyboardMouseManager.BindingSource.MOUSE) Icons.Rounded.Mouse else Icons.Rounded.Keyboard,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary
            )
        },
        title = {
            Text(stringResource(if (capture.source == KeyboardMouseManager.BindingSource.MOUSE) R.string.settings_mouse_mapping_listening_title else R.string.settings_keyboard_mapping_listening_title))
        },
        text = {
            CaptureKeyboardMouseInput()
            Text(stringResource(if (capture.source == KeyboardMouseManager.BindingSource.MOUSE) R.string.settings_mouse_mapping_listening_desc else R.string.settings_keyboard_mapping_listening_desc))
        },
        confirmButton = {
            TextButton(onClick = { KeyboardMouseManager.cancelBindingCapture() }, modifier = Modifier.fillMaxWidth()) {
                Text(stringResource(R.string.close))
            }
        }
    )
}

/** Keys and mouse buttons go to the binding that waits; a finger still reaches the dialog's own buttons. */
@Composable
private fun CaptureKeyboardMouseInput() {
    val window = (LocalView.current.parent as? DialogWindowProvider)?.window
    DisposableEffect(window) {
        val original = window?.callback
        if (window == null || original == null) return@DisposableEffect onDispose {}
        val interceptor = object : DialogInputCallback(original) {
            override fun dispatchKeyEvent(event: KeyEvent): Boolean =
                KeyboardMouseManager.handleKeyBindingCapture(event) || original.dispatchKeyEvent(event)

            override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean =
                KeyboardMouseManager.handleMouseBindingCapture(event) || original.dispatchGenericMotionEvent(event)

            override fun dispatchTouchEvent(event: MotionEvent): Boolean =
                KeyboardMouseManager.handleMouseBindingCapture(event) || original.dispatchTouchEvent(event)
        }
        window.callback = interceptor
        onDispose { if (window.callback === interceptor) window.callback = original }
    }
}

@Composable
private fun KeyboardMouseToggleRow(
    icon: ImageVector,
    title: String,
    subtitle: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit
) {
    val aside = remember { HelpAside() }
    Surface(
        modifier = (Modifier.fillMaxWidth().helpAside(aside, true)).settingsJumpAnchor(title).controllerFocus(shape = neonShape(18.dp)),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.22f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)),
        onClick = { onCheckedChange(!checked) }
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 12.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            KeyboardMouseIconBox(icon)
            Column(modifier = Modifier.weight(1f)) {
                TitleWithHelp(
                    text = title,
                    helpText = subtitle,
                    focusRequester = aside.button,
                    returnFocusRequester = aside.row,
                    resetTip = false,
                    style = MaterialTheme.typography.bodyLarge,
                    color = MaterialTheme.colorScheme.onSurface
                )
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            Switch(checked = checked, onCheckedChange = null)
        }
    }
}

@Composable
private fun KeyboardMouseChoiceSection(
    rowInset: Dp,
    title: String,
    options: List<Pair<Int, String>>,
    selectedValue: Int,
    onSelect: (Int) -> Unit,
    helpText: String
) {
    NameAndChoices(8.dp, Modifier.settingsJumpAnchor(title)) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            TitleWithHelp(
                text = title,
                helpText = helpText,
                resetTip = false,
                style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.Bold),
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .horizontalBleed(rowInset)
                .tvFocusGroup().fadingHorizontalScroll(rememberScrollState())
                .padding(horizontal = rowInset),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            options.forEach { (value, label) ->
                FilterChip(
                    shape = neonChipShape(),
                    selected = selectedValue == value,
                    onClick = { onSelect(value) },
                    colors = keyboardMouseChipColors(),
                    label = { Text(label) }
                )
            }
        }
    }
}

@Composable
private fun KeyboardMouseClickRow(
    icon: ImageVector,
    label: String,
    value: String,
    onClick: () -> Unit
) {
    Surface(
        modifier = (Modifier.fillMaxWidth()).settingsJumpAnchor(label).controllerFocus(shape = neonChipShape()),
        shape = neonChipShape(),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.22f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)),
        onClick = onClick
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 12.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            KeyboardMouseIconBox(icon)
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = label,
                    style = MaterialTheme.typography.bodyLarge,
                    color = MaterialTheme.colorScheme.onSurface
                )
                Text(
                    text = value,
                    style = MaterialTheme.typography.bodySmall.copy(fontWeight = FontWeight.SemiBold),
                    color = MaterialTheme.colorScheme.primary
                )
            }
        }
    }
}

@Composable
private fun KeyboardMouseBindingRow(
    title: String,
    value: String,
    autoLabel: String?,
    icon: ImageVector,
    valueColor: Color? = null,
    onBindClick: () -> Unit,
    onClearClick: (() -> Unit)?
) {
    Surface(
        modifier = (Modifier.fillMaxWidth().padding(horizontal = 16.dp)).controllerFocus(shape = neonChipShape()),
        shape = neonChipShape(),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.22f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)),
        onClick = onBindClick
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 12.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            KeyboardMouseIconBox(icon)
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = title,
                    style = MaterialTheme.typography.bodyLarge,
                    color = MaterialTheme.colorScheme.onSurface
                )
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    Text(
                        text = value,
                        style = MaterialTheme.typography.bodySmall.copy(fontWeight = FontWeight.SemiBold),
                        color = valueColor ?: MaterialTheme.colorScheme.primary
                    )
                    autoLabel?.let {
                        Text(
                            text = it,
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                }
            }
            onClearClick?.let { clear ->
                TextButton(onClick = clear) {
                    Text(stringResource(R.string.settings_gamepad_mapping_clear))
                }
            }
        }
    }
}

@Composable
private fun KeyboardMouseIconBox(icon: ImageVector) {
    Box(
        modifier = Modifier
            .size(38.dp)
            .clip(neonShape(12.dp))
            .background(MaterialTheme.colorScheme.primary.copy(alpha = 0.10f)),
        contentAlignment = Alignment.Center
    ) {
        Icon(
            imageVector = icon,
            contentDescription = null,
            tint = MaterialTheme.colorScheme.primary,
            modifier = Modifier.size(20.dp)
        )
    }
}

@Composable
private fun KeyboardMouseNote(text: String) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = neonShape(14.dp),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)),
        color = MaterialTheme.colorScheme.primaryContainer.copy(alpha = 0.28f)
    ) {
        Text(
            text = text,
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(horizontal = 12.dp, vertical = 10.dp)
        )
    }
}

@Composable
private fun KeyboardMouseSliderItem(
    title: String,
    helpText: String,
    value: Int,
    range: ClosedFloatingPointRange<Float>,
    valueSuffix: String = "%",
    onValueChange: (Int) -> Unit
) {
    var sliderValue by remember(value) { mutableFloatStateOf(value.toFloat()) }
    val sliderFocus = remember { SliderFocus() }
    Column(Modifier.settingsJumpAnchor(title).sliderGroup(sliderFocus), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            TitleWithHelp(
                text = title,
                helpText = helpText,
                resetTip = false,
                modifier = Modifier.weight(1f).sliderHelp(sliderFocus),
                style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.Bold),
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            Text(
                text = "${sliderValue.toInt()}$valueSuffix",
                style = MaterialTheme.typography.bodySmall.copy(fontWeight = FontWeight.Medium),
                color = MaterialTheme.colorScheme.primary
            )
        }
        SyncedSlider(
            value = sliderValue,
            onValueChange = { sliderValue = it },
            onValueChangeFinished = { onValueChange(sliderValue.toInt()) },
            valueRange = range,
            steps = 0,
            colors = SliderDefaults.colors(
                thumbColor = MaterialTheme.colorScheme.primary,
                activeTrackColor = MaterialTheme.colorScheme.primary
            )
        )
    }
}

@Composable
private fun keyboardMouseChipColors() = com.sbro.emucorev.ui.common.premiumFilterChipColors()

@Composable
internal fun keyboardMouseActionLabel(actionId: String): String = when (actionId) {
    "triangle" -> "\u25b3"
    "circle" -> "\u25cb"
    "cross" -> "\u2715"
    "square" -> "\u25a1"
    "dpad_up" -> stringResource(R.string.controls_button_up)
    "dpad_down" -> stringResource(R.string.controls_button_down)
    "dpad_left" -> stringResource(R.string.controls_button_left)
    "dpad_right" -> stringResource(R.string.controls_button_right)
    "left_stick_up" -> stringResource(R.string.controls_button_left_stick) + " " +
        stringResource(R.string.controls_button_up)
    "left_stick_down" -> stringResource(R.string.controls_button_left_stick) + " " +
        stringResource(R.string.controls_button_down)
    "left_stick_left" -> stringResource(R.string.controls_button_left_stick) + " " +
        stringResource(R.string.controls_button_left)
    "left_stick_right" -> stringResource(R.string.controls_button_left_stick) + " " +
        stringResource(R.string.controls_button_right)
    "right_stick_up" -> stringResource(R.string.controls_button_right_stick) + " " +
        stringResource(R.string.controls_button_up)
    "right_stick_down" -> stringResource(R.string.controls_button_right_stick) + " " +
        stringResource(R.string.controls_button_down)
    "right_stick_left" -> stringResource(R.string.controls_button_right_stick) + " " +
        stringResource(R.string.controls_button_left)
    "right_stick_right" -> stringResource(R.string.controls_button_right_stick) + " " +
        stringResource(R.string.controls_button_right)
    "l1" -> stringResource(R.string.controls_button_l1)
    "l2" -> stringResource(R.string.controls_button_l2)
    "r1" -> stringResource(R.string.controls_button_r1)
    "r2" -> stringResource(R.string.controls_button_r2)
    "select" -> stringResource(R.string.controls_button_select)
    "start" -> stringResource(R.string.controls_button_start)
    "l3" -> "L3"
    "r3" -> "R3"
    KeyboardMouseActions.ACTION_QUICK_SAVE -> stringResource(R.string.emulation_quickbar_quick_save)
    KeyboardMouseActions.ACTION_QUICK_LOAD -> stringResource(R.string.emulation_quickbar_quick_load)
    KeyboardMouseActions.ACTION_OPEN_GUIDE -> stringResource(R.string.guide_open)
    else -> actionId.replace('_', ' ')
}
