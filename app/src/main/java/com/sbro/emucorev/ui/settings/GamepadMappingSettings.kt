// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import androidx.compose.ui.unit.Dp
import com.sbro.emucorev.ui.theme.CardContentPadding
import com.sbro.emucorev.ui.common.horizontalBleed
import com.sbro.emucorev.ui.common.tvFocusGroup
import android.hardware.input.InputManager
import android.os.Handler
import android.os.Looper
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.compose.foundation.BorderStroke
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
import androidx.compose.material.icons.rounded.Gamepad
import androidx.compose.material.icons.rounded.Restore
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogWindowProvider
import com.sbro.emucorev.R
import com.sbro.emucorev.core.GamepadBindingRules
import com.sbro.emucorev.core.GamepadBindings
import com.sbro.emucorev.core.VitaCoreConfig
import com.sbro.emucorev.core.input.DialogInputCallback
import com.sbro.emucorev.core.input.InputDeviceClassifier
import com.sbro.emucorev.core.vita.HostGamepads
import com.sbro.emucorev.ui.common.AppAlertDialog
import com.sbro.emucorev.ui.common.SectionCard
import com.sbro.emucorev.ui.common.SettingsStyledDialog
import com.sbro.emucorev.ui.common.controllerFocus
import com.sbro.emucorev.ui.common.premiumFilterChipColors
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.FilterChip
import com.sbro.emucorev.ui.theme.style.Surface
import com.sbro.emucorev.ui.theme.style.TextButton
import kotlinx.coroutines.delay
import com.sbro.emucorev.ui.common.fadingHorizontalScroll

@Composable
internal fun GlobalGamepadMappingSection(config: VitaCoreConfig, onChange: (GamepadBindings) -> Unit) {
    SectionCard(title = stringResource(R.string.settings_gamepad_mapping_title)) {
        GamepadMappingContent(config, emptyMap(), perGame = false, inGame = false, rowInset = CardContentPadding, onChange = onChange)
    }
}

@Composable
internal fun PerGameGamepadMappingSection(
    config: VitaCoreConfig,
    globalBindings: GamepadBindings,
    onChange: (GamepadBindings) -> Unit
) {
    var showMapping by remember { mutableStateOf(false) }
    SectionCard(title = stringResource(R.string.settings_gamepad_mapping_title)) {
        Text(
            stringResource(R.string.settings_gamepad_mapping_game_desc),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        GamepadBindingRow(
            title = stringResource(R.string.settings_gamepad_mapping_configure),
            onClick = { showMapping = true }
        )
        if (config.gamepadBindings.isNotEmpty()) {
            GamepadBindingRow(
                title = stringResource(R.string.settings_gamepad_mapping_use_global),
                icon = Icons.Rounded.Restore,
                onClick = { onChange(emptyMap()) }
            )
        }
    }
    if (showMapping) GamepadMappingDialog(config, globalBindings, onChange) { showMapping = false }
}

@Composable
internal fun GamepadMappingDialog(
    config: VitaCoreConfig,
    globalBindings: GamepadBindings,
    onChange: (GamepadBindings) -> Unit,
    inGame: Boolean = false,
    onDismiss: () -> Unit
) {
    SettingsStyledDialog(
        title = stringResource(R.string.settings_gamepad_mapping_title),
        eyebrow = stringResource(R.string.app_name_emucorev),
        icon = Icons.Rounded.Gamepad,
        onDismissRequest = onDismiss
    ) {
        Text(
            stringResource(R.string.settings_gamepad_mapping_game_desc),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        GamepadMappingContent(config, globalBindings, perGame = true, inGame = inGame, onChange = onChange)
        TextButton(onClick = onDismiss, modifier = Modifier.fillMaxWidth()) {
            Text(stringResource(R.string.close))
        }
    }
}

@Composable
private fun GamepadMappingContent(
    config: VitaCoreConfig,
    globalBindings: GamepadBindings,
    perGame: Boolean,
    inGame: Boolean,
    /** How far the card the content stands in keeps it from its edges; 0 outside of a card. */
    rowInset: Dp = 0.dp,
    onChange: (GamepadBindings) -> Unit
) {
    val bindings = config.gamepadBindings
    val controllers = connectedGamepads(config.pstvMode, inGame)
    var selectedPort by remember(config.pstvMode) { mutableIntStateOf(0) }
    var pendingAction by remember { mutableStateOf<GamepadBindingRules.Action?>(null) }
    val effectiveBindings = remember(bindings, globalBindings) { GamepadBindingRules.merge(globalBindings, bindings) }
    val overrides = bindings[selectedPort].orEmpty()
    val effective = effectiveBindings[selectedPort].orEmpty()
    val controllerName = if (config.pstvMode) controllers[selectedPort]
        else controllers.values.joinToString().takeIf(String::isNotEmpty)

    if (config.pstvMode) {
        Row(
            // Up to the edges of the card; what is in the row keeps the distance.
            modifier = Modifier.fillMaxWidth().horizontalBleed(rowInset).tvFocusGroup()
                .fadingHorizontalScroll(rememberScrollState()).padding(horizontal = rowInset),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            repeat(GamepadBindingRules.PSTV_PORT_COUNT) { port ->
                FilterChip(
                    shape = neonChipShape(),
                    selected = selectedPort == port,
                    onClick = { selectedPort = port },
                    label = { Text(stringResource(R.string.settings_gamepad_mapping_port, port + 1)) },
                    colors = premiumFilterChipColors()
                )
            }
        }
    }
    Text(
        text = if (controllerName != null) {
            stringResource(R.string.settings_gamepad_mapping_connected, controllerName)
        } else stringResource(R.string.settings_gamepad_mapping_disconnected),
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant
    )
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        for (action in GamepadBindingRules.actions) {
            val key = GamepadBindingRules.shownKey(action, effective, config.gamepadButtonProfile)
            val assigned = action.id in overrides
            val value = key?.let { gamepadKeyLabel(it) } ?: stringResource(R.string.settings_not_set)
            val autoLabel = if (key != null && !assigned) {
                stringResource(R.string.settings_gamepad_mapping_auto_format)
            } else null
            GamepadBindingRow(
                title = gamepadActionLabel(action),
                value = value,
                autoLabel = autoLabel,
                highlight = pendingAction == action,
                onClick = { pendingAction = action },
                onClear = if (assigned) {
                    { onChange(GamepadBindingRules.replacePort(bindings, selectedPort, overrides - action.id)) }
                } else null
            )
        }
        GamepadBindingRow(
            title = stringResource(if (perGame) R.string.settings_gamepad_mapping_use_global else R.string.settings_gamepad_mapping_reset_title),
            value = stringResource(if (perGame) R.string.settings_gamepad_mapping_use_global_desc else R.string.settings_gamepad_mapping_reset_desc),
            icon = Icons.Rounded.Restore,
            onClick = { onChange(if (perGame) emptyMap() else bindings - selectedPort) }
        )
    }

    pendingAction?.let { action ->
        GamepadCapturePrompt(
            selectedPort = selectedPort,
            pstvMode = config.pstvMode,
            inGame = inGame,
            actionLabel = gamepadActionLabel(action),
            onCaptured = { code ->
                val updated = GamepadBindingRules.assign(overrides, action.id, code)
                onChange(GamepadBindingRules.replacePort(bindings, selectedPort, updated))
                pendingAction = null
            },
            onDismiss = { pendingAction = null }
        )
    }
}

@Composable
private fun GamepadBindingRow(
    title: String,
    onClick: () -> Unit,
    value: String? = null,
    autoLabel: String? = null,
    highlight: Boolean = false,
    icon: ImageVector = Icons.Rounded.Gamepad,
    onClear: (() -> Unit)? = null
) {
    val shape = neonShape(16.dp)
    Surface(
        onClick = onClick,
        modifier = Modifier.fillMaxWidth().controllerFocus(shape = shape),
        shape = shape,
        color = if (highlight) MaterialTheme.colorScheme.primaryContainer
            else MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.22f),
        border = if (highlight) BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.45f)) else null
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 12.dp, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            Box(
                modifier = Modifier.size(38.dp).clip(neonShape(12.dp))
                    .background(MaterialTheme.colorScheme.primary.copy(alpha = 0.10f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(icon, contentDescription = null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(20.dp))
            }
            Column(Modifier.weight(1f)) {
                Text(title, style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.SemiBold)
                if (value != null) {
                    Text(
                        if (autoLabel == null) value else "$value · $autoLabel",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
            }
            if (onClear != null) {
                TextButton(onClick = onClear) { Text(stringResource(R.string.settings_gamepad_mapping_clear)) }
            }
        }
    }
}

@Composable
private fun GamepadCapturePrompt(
    selectedPort: Int,
    pstvMode: Boolean,
    inGame: Boolean,
    actionLabel: String,
    onCaptured: (Int) -> Unit,
    onDismiss: () -> Unit
) {
    AppAlertDialog(
        onDismissRequest = onDismiss,
        icon = { Icon(Icons.Rounded.Gamepad, contentDescription = null) },
        title = { Text(stringResource(R.string.settings_gamepad_mapping_listening_title)) },
        text = {
            CaptureGamepadInput(selectedPort, pstvMode, inGame, onCaptured = onCaptured)
            Text(stringResource(R.string.settings_gamepad_mapping_listening_desc, actionLabel))
        },
        confirmButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.cancel)) } }
    )
}

/** [selectedPort] null takes any gamepad; [accepts] leaves out inputs that make no sense for the caller. */
@Composable
internal fun CaptureGamepadInput(selectedPort: Int?, pstvMode: Boolean, inGame: Boolean, accepts: (Int) -> Boolean = { true }, onCaptured: (Int) -> Unit) {
    val window = (LocalView.current.parent as? DialogWindowProvider)?.window
    val callback by rememberUpdatedState(onCaptured)
    DisposableEffect(window, selectedPort, pstvMode, inGame) {
        val original = window?.callback
        if (window == null || original == null) return@DisposableEffect onDispose {}
        val motionCapture = HostGamepads.MotionBindingCapture()
        var captured = false
        var unnamedKey: Int? = null
        fun capture(code: Int) {
            captured = true
            callback(code)
        }
        // The dialog owns focus, including when gameplay stays in a different window.
        val interceptor = object : DialogInputCallback(original) {
            override fun dispatchKeyEvent(event: KeyEvent): Boolean {
                val port = HostGamepads.controllerPort(event.device, pstvMode, inGame) ?: return original.dispatchKeyEvent(event)
                val code = GamepadBindingRules.captureKey(event) ?: return original.dispatchKeyEvent(event)
                if (captured || selectedPort != null && port != selectedPort || !accepts(code)) return true
                if (event.action == KeyEvent.ACTION_UP && code == unnamedKey) {
                    capture(code)
                } else if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) {
                    // Xbox pads over Bluetooth send a key without a name with every pull, just before the trigger's axis
                    // moves. Such a key waits: a moving trigger is what is meant, a release without one is a real button.
                    if (GamepadBindingRules.scanCode(code) != null && HostGamepads.hasTriggerAxes(event.device)) unnamedKey = code
                    else capture(code)
                }
                return true
            }

            override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
                if (!event.isFromSource(android.view.InputDevice.SOURCE_JOYSTICK)) {
                    return original.dispatchGenericMotionEvent(event)
                }
                val port = HostGamepads.controllerPort(event.device, pstvMode, inGame) ?: return original.dispatchGenericMotionEvent(event)
                if (!captured && (selectedPort == null || port == selectedPort)) {
                    motionCapture.key(event, unnamedKeyPressed = unnamedKey != null)?.takeIf(accepts)?.let(::capture)
                }
                return true
            }
        }
        window.callback = interceptor
        onDispose { if (window.callback === interceptor) window.callback = original }
    }
}

@Composable
private fun connectedGamepads(pstvMode: Boolean, inGame: Boolean): Map<Int, String> {
    val context = LocalContext.current
    var controllers by remember(pstvMode, inGame) { mutableStateOf(HostGamepads.connectedControllers(pstvMode, inGame)) }
    DisposableEffect(context, pstvMode, inGame) {
        val input = context.getSystemService(InputManager::class.java)
        val listener = object : InputManager.InputDeviceListener {
            private fun refresh(id: Int) {
                InputDeviceClassifier.invalidateDevice(id)
                controllers = HostGamepads.connectedControllers(pstvMode, inGame)
            }
            override fun onInputDeviceAdded(deviceId: Int) = refresh(deviceId)
            override fun onInputDeviceRemoved(deviceId: Int) = refresh(deviceId)
            override fun onInputDeviceChanged(deviceId: Int) = refresh(deviceId)
        }
        input?.registerInputDeviceListener(listener, Handler(Looper.getMainLooper()))
        controllers = HostGamepads.connectedControllers(pstvMode, inGame)
        onDispose { input?.unregisterInputDeviceListener(listener) }
    }
    LaunchedEffect(pstvMode, inGame) {
        // The core assigns ports on its own thread after Android reports a new device.
        while (pstvMode && inGame) {
            delay(400)
            controllers = HostGamepads.connectedControllers(pstvMode, inGame)
        }
    }
    return controllers
}

@Composable
private fun gamepadActionLabel(action: GamepadBindingRules.Action): String = when (action.id) {
    "cross" -> stringResource(R.string.controls_button_cross)
    "circle" -> stringResource(R.string.controls_button_circle)
    "square" -> stringResource(R.string.controls_button_square)
    "triangle" -> stringResource(R.string.controls_button_triangle)
    "ps" -> "PS"
    else -> keyboardMouseActionLabel(action.id)
}

@Composable
internal fun gamepadKeyLabel(code: Int): String {
    if (code == KeyEvent.KEYCODE_BUTTON_A) return "A"
    if (code == KeyEvent.KEYCODE_BUTTON_B) return "B"
    if (code == KeyEvent.KEYCODE_BUTTON_X) return "X"
    if (code == KeyEvent.KEYCODE_BUTTON_Y) return "Y"
    GamepadBindingRules.actions.firstOrNull { it.keyCode == code }?.let { return gamepadActionLabel(it) }
    GamepadBindingRules.scanCode(code)?.let { return "#$it" }
    GamepadBindingRules.buttonAxis(code)?.let { return MotionEvent.axisToString(it).removePrefix("AXIS_").replace('_', ' ') }
    return KeyEvent.keyCodeToString(code).removePrefix("KEYCODE_").replace('_', ' ')
}
