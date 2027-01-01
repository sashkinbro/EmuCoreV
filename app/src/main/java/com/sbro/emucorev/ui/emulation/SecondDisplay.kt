// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-3.0-or-later
package com.sbro.emucorev.ui.emulation

import com.sbro.emucorev.core.NativePerformanceStats
import com.sbro.emucorev.ui.common.helpAside
import com.sbro.emucorev.ui.common.HelpAside
import android.util.DisplayMetrics
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Density
import com.sbro.emucorev.core.InterfaceScale
import com.sbro.emucorev.ui.common.tvFocusFrame
import com.sbro.emucorev.ui.common.focusFrame
import android.app.Activity
import android.app.Presentation
import android.content.Context
import android.content.ContextWrapper
import android.hardware.display.DisplayManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.view.Display
import android.view.SurfaceView
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.widget.FrameLayout
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.neverEqualPolicy
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.platform.ViewCompositionStrategy
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.setViewTreeLifecycleOwner
import androidx.savedstate.findViewTreeSavedStateRegistryOwner
import androidx.savedstate.setViewTreeSavedStateRegistryOwner
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.size
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.DesktopAccessDisabled
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.runtime.mutableFloatStateOf
import com.sbro.emucorev.ui.common.TitleWithHelp
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.BuildConfig
import com.sbro.emucorev.R
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.CompanionDisplayMode
import com.sbro.emucorev.data.CompanionDisplaySettings
import coil3.compose.AsyncImage
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

internal val CompanionDisplayMode.label: Int
    get() = when (this) {
        CompanionDisplayMode.Dashboard -> R.string.settings_companion_mode_dashboard
        CompanionDisplayMode.Info -> R.string.settings_companion_mode_info
        CompanionDisplayMode.Off -> R.string.settings_companion_mode_off
        CompanionDisplayMode.Gamepad -> R.string.companion_mode_gamepad
        CompanionDisplayMode.Touchpad -> R.string.companion_mode_touchpad
        CompanionDisplayMode.Saves -> R.string.companion_mode_saves
        CompanionDisplayMode.Monitor -> R.string.companion_mode_monitor
        CompanionDisplayMode.Ambient -> R.string.companion_mode_ambient
    }

private val CompanionDisplayMode.description: Int
    get() = when (this) {
        CompanionDisplayMode.Dashboard -> R.string.settings_companion_mode_dashboard_note
        CompanionDisplayMode.Info -> R.string.settings_companion_mode_info_note
        CompanionDisplayMode.Off -> R.string.settings_companion_mode_off_note
        CompanionDisplayMode.Gamepad -> R.string.companion_mode_gamepad_note
        CompanionDisplayMode.Touchpad -> R.string.companion_mode_touchpad_note
        CompanionDisplayMode.Saves -> R.string.companion_mode_saves_note
        CompanionDisplayMode.Monitor -> R.string.companion_mode_monitor_note
        CompanionDisplayMode.Ambient -> R.string.companion_mode_ambient_note
    }

private tailrec fun Context.hostActivity(): Activity? = when (this) {
    is Activity -> this
    is ContextWrapper -> baseContext.hostActivity()
    else -> null
}

@Suppress("DEPRECATION")
private fun Activity.hostDisplayId(): Int =
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) display?.displayId ?: Display.DEFAULT_DISPLAY
    else windowManager.defaultDisplay.displayId

@Composable
internal fun rememberSecondaryDisplay(): Display? {
    val context = LocalContext.current
    val activity = remember(context) { context.hostActivity() }
    val manager = remember(context) { context.getSystemService(DisplayManager::class.java) }
    val configuration = LocalConfiguration.current
    var displays by remember(manager, activity, configuration) {
        mutableStateOf(manager?.displays.orEmpty().toList(), neverEqualPolicy())
    }

    DisposableEffect(manager, activity, configuration) {
        val listener = object : DisplayManager.DisplayListener {
            private fun refresh() { displays = manager?.displays.orEmpty().toList() }
            override fun onDisplayAdded(displayId: Int) = refresh()
            override fun onDisplayRemoved(displayId: Int) = refresh()
            override fun onDisplayChanged(displayId: Int) = refresh()
        }
        manager?.registerDisplayListener(listener, Handler(Looper.getMainLooper()))
        displays = manager?.displays.orEmpty().toList()
        onDispose { manager?.unregisterDisplayListener(listener) }
    }

    val hostId = activity?.hostDisplayId() ?: Display.DEFAULT_DISPLAY
    return displays.asSequence()
        .filter {
            it.displayId != hostId && it.isValid && it.state != Display.STATE_OFF &&
                it.flags and Display.FLAG_PRIVATE == 0 &&
                (it.flags and Display.FLAG_PRESENTATION != 0 || it.displayId == Display.DEFAULT_DISPLAY)
        }
        .mapNotNull { display ->
            // Android localizes the overlay's name. Public Display APIs do not expose its type.
            val details = display.toString()
            val simulated = "type OVERLAY" in details || "uniqueId \"overlay:" in details ||
                display.name.contains("Overlay", ignoreCase = true)
            val virtual = "type VIRTUAL" in details || "uniqueId \"virtual:" in details ||
                display.name.contains("Virtual", ignoreCase = true)
            when {
                simulated -> if (BuildConfig.DEBUG) display to true else null
                virtual -> null
                else -> display to false
            }
        }
        .minWithOrNull(compareBy<Pair<Display, Boolean>> { it.second }.thenBy { it.first.displayId })
        ?.first
}

internal class SecondaryDisplaySession {
    var requestedDisplayId by mutableStateOf<Int?>(null)
    var gameplaySurface by mutableStateOf<SurfaceView?>(null)
    /** True while the second display shows the touch gamepad, so the main overlay can step aside. */
    var gamepadShown by mutableStateOf(false)
}

internal val LocalSecondaryDisplaySession = compositionLocalOf<SecondaryDisplaySession?> { null }

@Composable
internal fun SecondaryDisplaySettingsRows(
    display: Display,
    modifier: Modifier = Modifier
) {
    val context = LocalContext.current
    val preferences = remember(context) { AppPreferences(context) }
    val settings by preferences.companionDisplaySettings.collectAsState(initial = CompanionDisplaySettings())
    val scope = rememberCoroutineScope()
    val session = LocalSecondaryDisplaySession.current
    val showGameHere = session?.requestedDisplayId == display.displayId
    val mode = display.mode
    val displaySummary = "${display.name} (${mode.physicalWidth}×${mode.physicalHeight} • ${mode.refreshRate.roundToInt()} Hz)"
    val scheme = MaterialTheme.colorScheme
    Column(modifier, verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Text(
            stringResource(R.string.settings_external_display_connected, displaySummary),
            style = MaterialTheme.typography.titleMedium
        )
        if (session != null) {
            DisplayToggle(
                title = stringResource(R.string.settings_dual_screen_gameplay),
                help = stringResource(R.string.help_dual_show_game),
                checked = showGameHere,
                enabled = session.gameplaySurface != null,
                onChange = { session.requestedDisplayId = if (it) display.displayId else null }
            )
        }
        DisplayToggle(
            title = stringResource(R.string.dual_start_on_second),
            help = stringResource(R.string.help_dual_start_on_second),
            checked = settings.startOnSecondDisplay,
            enabled = true,
            onChange = { scope.launch { preferences.setCompanionStartOnSecondDisplay(it) } }
        )
        SettingTitle(
            stringResource(R.string.settings_companion_display_mode),
            stringResource(R.string.help_dual_mode)
        )
        Text(stringResource(R.string.settings_companion_display_mode_desc), style = MaterialTheme.typography.bodySmall)
        val pickerModes = CompanionTabs + listOf(CompanionDisplayMode.Info, CompanionDisplayMode.Off)
        FlowRow(
            Modifier.fillMaxWidth().selectableGroup(),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            for (option in pickerModes) {
                val selected = settings.mode == option
                Surface(
                    shape = neonShape(16.dp),
                    color = if (selected) scheme.primaryContainer else scheme.surfaceVariant.copy(alpha = 0.6f),
                    border = BorderStroke(if (selected) 2.dp else 1.dp, if (selected) scheme.primary else scheme.outline.copy(alpha = 0.3f)),
                    modifier = Modifier.widthIn(min = 132.dp).focusFrame(neonShape(16.dp), outlined = selected).selectable(
                        selected = selected,
                        role = Role.RadioButton,
                        onClick = { scope.launch { preferences.setCompanionDisplayMode(option) } }
                    )
                ) {
                    Row(
                        Modifier.padding(horizontal = 12.dp, vertical = 10.dp),
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Icon(
                            if (option == CompanionDisplayMode.Off) Icons.Rounded.DesktopAccessDisabled
                            else if (option == CompanionDisplayMode.Info) Icons.Rounded.Info else option.icon,
                            contentDescription = null,
                            tint = if (selected) scheme.primary else scheme.onSurfaceVariant,
                            modifier = Modifier.size(20.dp)
                        )
                        Text(
                            stringResource(option.label),
                            color = if (selected) scheme.onPrimaryContainer else scheme.onSurface,
                            style = MaterialTheme.typography.labelLarge
                        )
                    }
                }
            }
        }
        Text(stringResource(settings.mode.description), style = MaterialTheme.typography.bodySmall)
        DisplayToggle(
            title = stringResource(R.string.settings_companion_show_performance),
            help = stringResource(R.string.settings_companion_show_performance_desc),
            checked = settings.showPerformance,
            enabled = settings.mode != CompanionDisplayMode.Off,
            onChange = { scope.launch { preferences.setCompanionShowPerformance(it) } }
        )
        DisplayToggle(
            title = stringResource(R.string.dual_keep_main_overlay),
            help = stringResource(R.string.help_dual_keep_main_overlay),
            checked = settings.keepMainOverlay,
            enabled = true,
            onChange = { scope.launch { preferences.setCompanionKeepMainOverlay(it) } }
        )
        SettingTitle(
            stringResource(R.string.dual_touchpad_sensitivity) + "  ·  ${settings.touchpadSensitivity}%",
            stringResource(R.string.help_dual_touchpad_sensitivity)
        )
        var sensitivity by remember(settings.touchpadSensitivity) { mutableFloatStateOf(settings.touchpadSensitivity.toFloat()) }
        // Deprecated overload kept: the SliderState replacement is not a verified drop-in for these value updates.
        @Suppress("DEPRECATION")
        Slider(
            value = sensitivity,
            onValueChange = { sensitivity = it },
            onValueChangeFinished = { scope.launch { preferences.setCompanionTouchpadSensitivity(sensitivity.roundToInt()) } },
            valueRange = CompanionDisplaySettings.TOUCHPAD_MIN.toFloat()..CompanionDisplaySettings.TOUCHPAD_MAX.toFloat(),
            steps = (CompanionDisplaySettings.TOUCHPAD_MAX - CompanionDisplaySettings.TOUCHPAD_MIN) / 25 - 1
        )
        SettingTitle(stringResource(R.string.dual_dim_after), stringResource(R.string.help_dual_dim_after))
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            for (seconds in CompanionDisplaySettings.DIM_CHOICES) {
                FilterChip(
                    shape = com.sbro.emucorev.ui.theme.neon.neonChipShape(),
                    colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                    selected = settings.dimAfterSeconds == seconds,
                    onClick = { scope.launch { preferences.setCompanionDimAfterSeconds(seconds) } },
                    label = {
                        Text(
                            if (seconds == 0) stringResource(R.string.dual_dim_never)
                            else stringResource(R.string.controls_seconds_value, seconds)
                        )
                    }
                )
            }
        }
    }
}

@Composable
private fun SettingTitle(title: String, help: String) {
    Row(
        Modifier.fillMaxWidth().padding(top = 8.dp),
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        TitleWithHelp(title, help, style = MaterialTheme.typography.titleMedium, modifier = Modifier.weight(1f), helpTitle = title.substringBefore("  ·  "))
    }
}

@Composable
private fun DisplayToggle(title: String, help: String?, checked: Boolean, enabled: Boolean, onChange: (Boolean) -> Unit) {
    val aside = remember { HelpAside() }
    Row(
        Modifier.fillMaxWidth()
            .helpAside(aside, help != null)
            .focusFrame(neonShape(12.dp))
            .tvFocusFrame(neonShape(12.dp))
            .toggleable(checked, enabled = enabled, role = Role.Switch, onValueChange = onChange)
            .padding(vertical = 10.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Row(Modifier.weight(1f), horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            TitleWithHelp(title, help, focusRequester = aside.button, returnFocusRequester = aside.row, modifier = Modifier.weight(1f))
        }
        Switch(checked = checked, onCheckedChange = null, enabled = enabled)
    }
}

internal data class CompanionGame(
    val title: String,
    val artwork: String?,
    val paused: Boolean,
    val timePlayed: String,
    val fps: String? = null,
    /** With frame generation: pictures a second on the screen. */
    val screenFps: Int? = null,
    val speedPercent: Int? = null,
    val slotLabel: String? = null,
    /** The selected save slot number, for the gallery's highlight. */
    val slot: Int? = null
)

internal data class CompanionActions(
    val pause: () -> Unit,
    val openMenu: () -> Unit,
    val exit: () -> Unit,
    val save: (() -> Unit)?,
    val load: (() -> Unit)?,
    val toggleControls: (() -> Unit)? = null,
    val controlsVisible: Boolean = false,
    val changeSlot: ((Int) -> Unit)? = null,
    val toggleSound: (() -> Unit)? = null,
    val audioMuted: Boolean = false,
    val toggleSpeed: (() -> Unit)? = null,
    val speedLimited: Boolean = true,
    /** Moves the game to the second display; null when it cannot. */
    val swapScreens: (() -> Unit)? = null
)

@Composable
internal fun SecondDisplayHost(
    session: SecondaryDisplaySession,
    active: Boolean,
    game: CompanionGame,
    actions: CompanionActions,
    onPerformanceRequested: (Boolean) -> Unit = {},
    input: CompanionInput? = null,
    gamepad: (@Composable () -> Unit)? = null,
    sampleStats: (suspend () -> NativePerformanceStats)? = null
) {
    val context = LocalContext.current
    val activity = remember(context) { context.hostActivity() } ?: return
    val owner = LocalLifecycleOwner.current
    val display = rememberSecondaryDisplay()
    val preferences = remember(context) { AppPreferences(context) }
    val settings by preferences.companionDisplaySettings.collectAsState(initial = null)
    val currentSettings = settings
    val requestedDisplayId = session.requestedDisplayId
    val surface = session.gameplaySurface
    val showingGame = requestedDisplayId != null && requestedDisplayId == display?.displayId && surface != null
    val showingCompanion = currentSettings != null && currentSettings.mode != CompanionDisplayMode.Off && !showingGame
    var started by remember(owner) { mutableStateOf(owner.lifecycle.currentState.isAtLeast(Lifecycle.State.STARTED)) }
    DisposableEffect(owner) {
        val observer = LifecycleEventObserver { _, _ ->
            started = owner.lifecycle.currentState.isAtLeast(Lifecycle.State.STARTED)
        }
        owner.lifecycle.addObserver(observer)
        onDispose { owner.lifecycle.removeObserver(observer) }
    }

    LaunchedEffect(display?.displayId, requestedDisplayId) {
        if (requestedDisplayId != null && requestedDisplayId != display?.displayId) {
            session.requestedDisplayId = null
        }
    }

    var failed by remember(display?.displayId, currentSettings?.mode, showingGame) { mutableStateOf(false) }
    val performanceRequested = active && started && display != null && !failed &&
        showingCompanion && (currentSettings.showPerformance || currentSettings.mode == CompanionDisplayMode.Monitor)
    val gamepadShown = active && started && display != null && !failed && showingCompanion &&
        currentSettings.mode == CompanionDisplayMode.Gamepad && gamepad != null
    DisposableEffect(gamepadShown) {
        session.gamepadShown = gamepadShown
        onDispose { session.gamepadShown = false }
    }
    val scope = rememberCoroutineScope()
    DisposableEffect(performanceRequested, onPerformanceRequested) {
        onPerformanceRequested(performanceRequested)
        onDispose { onPerformanceRequested(false) }
    }

    var sampled by remember(performanceRequested) { mutableStateOf<NativePerformanceStats?>(null) }
    val latestSampler by rememberUpdatedState(sampleStats)
    LaunchedEffect(performanceRequested, game.paused, sampleStats != null) {
        if (!performanceRequested || game.paused || latestSampler == null) return@LaunchedEffect
        while (true) {
            sampled = latestSampler?.invoke()
            delay(500)
        }
    }

    val colors by rememberUpdatedState(MaterialTheme.colorScheme)
    val typography by rememberUpdatedState(MaterialTheme.typography)
    val shapes by rememberUpdatedState(MaterialTheme.shapes)
    val content by rememberUpdatedState<@Composable () -> Unit> {
        currentSettings?.let { config ->
            MaterialTheme(colorScheme = colors, typography = typography, shapes = shapes) {
                CompanionScreen(
                    game = game.copy(fps = game.fps ?: sampled?.fps?.toString(), screenFps = sampled?.screenFps),
                    actions = actions,
                    settings = config,
                    input = input,
                    gamepad = gamepad,
                    onMode = { mode -> scope.launch { preferences.setCompanionDisplayMode(mode) } }
                )
            }
        }
    }

    if (!active || display == null) return
    if (showingGame) {
        DisposableEffect(activity, display.displayId, surface, owner) {
            val home = surface.parent as? ViewGroup
            if (home == null) {
                session.requestedDisplayId = null
                return@DisposableEffect onDispose {}
            }
            val position = home.indexOfChild(surface)
            val homeLayout = surface.layoutParams
            var presentation: SecondaryWindow? = null

            fun restoreHome() {
                if (surface.parent === home) return
                (surface.parent as? ViewGroup)?.removeView(surface)
                home.addView(surface, position.coerceIn(0, home.childCount), homeLayout)
                // Compose does not re-measure the unchanged host, so the view would keep the second
                // display's size and sit hidden in a corner: lay it out over the host right away.
                fun fitHome() {
                    if (surface.parent !== home || home.width == 0 || home.height == 0) return
                    surface.measure(
                        View.MeasureSpec.makeMeasureSpec(home.width, View.MeasureSpec.EXACTLY),
                        View.MeasureSpec.makeMeasureSpec(home.height, View.MeasureSpec.EXACTLY)
                    )
                    surface.layout(0, 0, home.width, home.height)
                }
                fitHome()
                home.post { fitHome() }
                if (surface.isFocusableInTouchMode) surface.requestFocus()
            }

            val stop = observeDisplayWindow(
                owner.lifecycle,
                show = {
                    if (home.isAttachedToWindow && display.isValid) {
                        val window = SecondaryWindow(activity, display)
                        val target = FrameLayout(window.context)
                        window.setContentView(target)
                        if (window.tryShow()) {
                            window.setOnDismissListener {
                                if (presentation === window) {
                                    presentation = null
                                    restoreHome()
                                    if (session.requestedDisplayId == display.displayId) {
                                        session.requestedDisplayId = null
                                    }
                                }
                            }
                            presentation = window
                            home.removeView(surface)
                            target.addView(surface, FrameLayout.LayoutParams(
                                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT
                            ))
                        } else {
                            window.dismiss()
                            session.requestedDisplayId = null
                        }
                    }
                },
                dismiss = {
                    presentation?.let { window ->
                        presentation = null
                        window.setOnDismissListener(null)
                        restoreHome()
                        window.dismiss()
                    }
                }
            )
            onDispose { stop() }
        }
        LaunchedEffect(display.displayId, surface, started) {
            if (!started) return@LaunchedEffect
            delay(3_000)
            if (!surface.holder.surface.isValid || surface.display?.displayId != display.displayId) {
                session.requestedDisplayId = null
            }
        }
    } else if (showingCompanion && !failed) {
        val anchor = LocalView.current
        DisposableEffect(activity, display.displayId, owner, anchor) {
            var presentation: SecondaryWindow? = null
            var companionView: ComposeView? = null
            val stop = observeDisplayWindow(
                owner.lifecycle,
                show = {
                    if (display.isValid) {
                        val window = SecondaryWindow(activity, display)
                        val view = ComposeView(window.context).apply {
                            setViewTreeLifecycleOwner(owner)
                            setViewTreeSavedStateRegistryOwner(anchor.findViewTreeSavedStateRegistryOwner())
                            setViewCompositionStrategy(ViewCompositionStrategy.DisposeOnDetachedFromWindow)
                            setContent { ScaledForDisplay(display, content) }
                        }
                        presentation = window
                        companionView = view
                        window.setContentView(view)
                        if (!window.tryShow()) failed = true
                    }
                },
                dismiss = {
                    try {
                        companionView?.disposeComposition()
                    } finally {
                        presentation?.dismiss()
                        companionView = null
                        presentation = null
                    }
                }
            )
            onDispose { stop() }
        }
    }
}

/** The window of another display has resources of its own, which know nothing about [InterfaceScale]. */
@Suppress("DEPRECATION")
@Composable
private fun ScaledForDisplay(display: Display, content: @Composable () -> Unit) {
    val scale = InterfaceScale.current
    val density = LocalDensity.current
    val scaled = if (scale == InterfaceScale.NORMAL) density else {
        val metrics = remember(display) { DisplayMetrics().also(display::getRealMetrics) }
        Density(metrics.density * scale, density.fontScale)
    }
    CompositionLocalProvider(LocalDensity provides scaled, content = content)
}

private fun observeDisplayWindow(lifecycle: Lifecycle, show: () -> Unit, dismiss: () -> Unit): () -> Unit {
    val observer = LifecycleEventObserver { _, event ->
        when (event) {
            Lifecycle.Event.ON_START -> show()
            Lifecycle.Event.ON_STOP, Lifecycle.Event.ON_DESTROY -> dismiss()
            else -> Unit
        }
    }
    // Adding an observer to an already started owner delivers ON_START immediately.
    lifecycle.addObserver(observer)
    return {
        lifecycle.removeObserver(observer)
        dismiss()
    }
}

private class SecondaryWindow(activity: Activity, display: Display) : Presentation(activity, display) {
    init {
        setCancelable(false)
        window?.apply {
            addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or
                WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON or
                WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED)
            clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND)
            WindowCompat.setDecorFitsSystemWindows(this, false)
        }
    }

    fun tryShow(): Boolean = try {
        show()
        window?.let {
            it.setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
            WindowCompat.getInsetsController(it, it.decorView).hide(WindowInsetsCompat.Type.systemBars())
        }
        true
    } catch (error: RuntimeException) {
        Log.w("SecondDisplay", "Unable to open display ${display.displayId}", error)
        false
    }
}

@Composable
private fun CompanionScreen(
    game: CompanionGame,
    actions: CompanionActions,
    settings: CompanionDisplaySettings,
    input: CompanionInput?,
    gamepad: (@Composable () -> Unit)?,
    onMode: (CompanionDisplayMode) -> Unit
) {
    // Input-less hosts (no running game) fall back to the dashboard for input panels.
    val mode = when (settings.mode) {
        CompanionDisplayMode.Gamepad -> if (gamepad != null) settings.mode else CompanionDisplayMode.Dashboard
        CompanionDisplayMode.Touchpad, CompanionDisplayMode.Saves -> if (input != null) settings.mode else CompanionDisplayMode.Dashboard
        else -> settings.mode
    }
    if (input != null) {
        DisposableEffect(mode) { onDispose { if (mode == CompanionDisplayMode.Touchpad) releaseCompanionInput(input) } }
    }
    CompanionDimmer(settings.dimAfterSeconds) {
        Column(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background)) {
            CompanionModeTabs(
                current = mode,
                label = { stringResource(it.label) },
                onSelect = onMode,
                modifier = Modifier.fillMaxWidth().padding(top = 8.dp, bottom = 4.dp)
            )
            Box(Modifier.weight(1f).fillMaxWidth()) {
                when (mode) {
                    CompanionDisplayMode.Gamepad -> gamepad?.invoke()
                    CompanionDisplayMode.Touchpad -> CompanionTouchpad(
                        input = input!!,
                        sensitivityPercent = settings.touchpadSensitivity,
                        hint = stringResource(R.string.companion_touchpad_hint)
                    )
                    CompanionDisplayMode.Saves -> CompanionSaves(input!!, game.slot)
                    CompanionDisplayMode.Monitor -> CompanionMonitor(game)
                    CompanionDisplayMode.Ambient -> CompanionAmbient(game)
                    else -> CompanionDashboard(game, actions, settings.copy(mode = mode))
                }
            }
        }
    }
}

@Composable
private fun CompanionDashboard(game: CompanionGame, actions: CompanionActions, settings: CompanionDisplaySettings) {
    BoxWithConstraints(Modifier.fillMaxSize()) {
        // Wide second screens put the game card beside the buttons so nothing has to scroll.
        val wide = maxWidth > maxHeight * 1.35f && maxWidth >= 560.dp
        if (wide) {
            Row(
                modifier = Modifier.fillMaxSize().padding(horizontal = 24.dp, vertical = 12.dp),
                horizontalArrangement = Arrangement.spacedBy(24.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column(
                    modifier = Modifier.weight(0.42f).verticalScroll(rememberScrollState()),
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(8.dp)
                ) { CompanionGameCard(game, settings) }
                Column(
                    modifier = Modifier.weight(0.58f).verticalScroll(rememberScrollState()),
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(8.dp)
                ) { CompanionDashboardButtons(game, actions, settings) }
            }
        } else {
            Column(
                modifier = Modifier.align(Alignment.Center).widthIn(max = 680.dp)
                    .verticalScroll(rememberScrollState()).padding(20.dp),
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                CompanionGameCard(game, settings)
                CompanionDashboardButtons(game, actions, settings)
            }
        }
    }
}

@Composable
private fun CompanionGameCard(game: CompanionGame, settings: CompanionDisplaySettings) {
    if (!game.artwork.isNullOrBlank()) {
        AsyncImage(
            model = game.artwork,
            contentDescription = null,
            modifier = Modifier.widthIn(max = 260.dp).heightIn(max = 180.dp),
            contentScale = ContentScale.Fit
        )
    }
    Text(
        game.title.ifBlank { stringResource(R.string.settings_game_menu_tab) },
        style = MaterialTheme.typography.headlineSmall,
        color = MaterialTheme.colorScheme.onBackground
    )
    Text(
        stringResource(if (game.paused) R.string.companion_status_paused else R.string.companion_status_running),
        color = MaterialTheme.colorScheme.onBackground
    )
    if (settings.showPerformance) {
        val metrics = listOfNotNull(
            game.fps?.let { own -> (game.screenFps?.let { "\u2066$own → $it\u2069" } ?: own) + " FPS" },
            game.speedPercent?.let { "$it%" },
            game.timePlayed
        )
        Text(metrics.joinToString("  •  "), color = MaterialTheme.colorScheme.onBackground)
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun CompanionDashboardButtons(game: CompanionGame, actions: CompanionActions, settings: CompanionDisplaySettings) {
    if (settings.mode == CompanionDisplayMode.Dashboard) {
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(6.dp, Alignment.CenterHorizontally),
            verticalArrangement = Arrangement.spacedBy(4.dp)
        ) {
            Button(shape = neonButtonShape(), onClick = actions.pause) {
                Text(stringResource(if (game.paused) R.string.emulation_resume else R.string.emulation_pause))
            }
            if (actions.save != null) Button(shape = neonButtonShape(), onClick = actions.save) { Text(stringResource(R.string.emulation_quickbar_quick_save)) }
            if (actions.load != null) Button(shape = neonButtonShape(), onClick = actions.load) { Text(stringResource(R.string.emulation_quickbar_quick_load)) }
            Button(shape = neonButtonShape(), onClick = actions.openMenu) { Text(stringResource(R.string.settings_game_menu_tab)) }
            if (actions.toggleControls != null) {
                Button(shape = neonButtonShape(), onClick = actions.toggleControls) {
                    Text(stringResource(if (actions.controlsVisible) R.string.emulation_menu_hide_controls else R.string.emulation_menu_show_controls))
                }
            }
            if (actions.toggleSound != null) {
                Button(shape = neonButtonShape(), onClick = actions.toggleSound) {
                    Text(stringResource(if (actions.audioMuted) R.string.companion_sound_muted else R.string.companion_sound_on))
                }
            }
            if (actions.toggleSpeed != null) {
                Button(shape = neonButtonShape(), onClick = actions.toggleSpeed) {
                    Text(stringResource(if (actions.speedLimited) R.string.companion_speed_normal else R.string.companion_speed_fast))
                }
            }
            if (actions.swapScreens != null) {
                Button(shape = neonButtonShape(), onClick = actions.swapScreens) { Text(stringResource(R.string.dual_swap_screens)) }
            }
            Button(shape = neonButtonShape(), onClick = actions.exit) { Text(stringResource(R.string.emulation_menu_exit_game)) }
        }
        if (game.slotLabel != null && actions.changeSlot != null) {
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically) {
                Button(shape = neonButtonShape(), onClick = { actions.changeSlot(-1) }) { Text("−") }
                Text(game.slotLabel, color = MaterialTheme.colorScheme.onBackground)
                Button(shape = neonButtonShape(), onClick = { actions.changeSlot(1) }) { Text("+") }
            }
        }
    }
}
