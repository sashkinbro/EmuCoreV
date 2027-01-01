// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package com.sbro.emucorev.ui.emulation

import com.sbro.emucorev.core.motionDelay
import com.sbro.emucorev.core.MotionKind
import com.sbro.emucorev.core.AppMotion
import com.sbro.emucorev.core.InterfaceScale
import com.sbro.emucorev.core.inOwnSize
import com.sbro.emucorev.core.ownSizeDensity
import com.sbro.emucorev.ui.common.steadyBarsPadding
import com.sbro.emucorev.ui.settings.touchSettingsShown
import com.sbro.emucorev.ui.common.ShoulderButtons
import androidx.compose.runtime.SideEffect
import com.sbro.emucorev.ui.common.formatPlayDuration
import com.sbro.emucorev.core.PerformanceStatsBridge
import com.sbro.emucorev.core.vita.HostActivity
import androidx.compose.runtime.CompositionLocalProvider
import com.sbro.emucorev.core.AppAnalytics
import com.sbro.emucorev.core.LabSession
import android.annotation.SuppressLint
import android.provider.OpenableColumns
import android.util.Log
import android.view.MotionEvent
import android.widget.Toast
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.MutableTransitionState
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsIgnoringVisibility
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.neon.LocalNeonTheme

import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.TouchApp
import androidx.compose.material.icons.rounded.Visibility
import androidx.compose.material.icons.rounded.VisibilityOff
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.pointerInteropFilter
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.sbro.emucorev.R
import com.sbro.emucorev.BuildConfig
import com.sbro.emucorev.core.LiveGraphicsSettings
import com.sbro.emucorev.core.LiveResolutionSwitch
import com.sbro.emucorev.core.applyResolutionAtFrameBoundary
import com.sbro.emucorev.core.AndroidGyroscopeInput
import com.sbro.emucorev.core.AndroidTouchHaptics
import com.sbro.emucorev.core.AndroidTouchHaptics.ButtonPhase
import com.sbro.emucorev.core.CHEATS_ENABLED
import com.sbro.emucorev.core.CheatBridge
import com.sbro.emucorev.core.CheatOperationQueue
import com.sbro.emucorev.ui.cheats.cheatPackFingerprint
import com.sbro.emucorev.core.KeyboardMouseManager
import com.sbro.emucorev.core.GamepadBindingRules
import com.sbro.emucorev.core.SaveStateResult
import com.sbro.emucorev.core.ScreenshotPublisher
import com.sbro.emucorev.core.vita.HostGamepads
import com.sbro.emucorev.data.CompanionDisplaySettings
import com.sbro.emucorev.data.ControlPreferences
import com.sbro.emucorev.data.InputRemapRepository
import com.sbro.emucorev.data.QuickDockActionId
import com.sbro.emucorev.data.QuickDockConfig
import com.sbro.emucorev.core.VitaLaunchBridge
import com.sbro.emucorev.core.SaveStateRepository
import com.sbro.emucorev.core.SaveStateSlot
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.core.VitaCheatSnapshot
import com.sbro.emucorev.core.VitaCoreConfig
import com.sbro.emucorev.core.VitaCoreConfigRepository
import com.sbro.emucorev.core.VitaGameSettingsRepository
import com.sbro.emucorev.core.vita.Emulator
import com.sbro.emucorev.core.vita.overlay.InputOverlay
import com.sbro.emucorev.data.InstalledGameRepository
import com.sbro.emucorev.data.CustomizationPreferences
import com.sbro.emucorev.data.KeyboardMouseSettings
import com.sbro.emucorev.data.TouchControlPressEffect
import com.sbro.emucorev.data.TouchControlVisualStyle
import com.sbro.emucorev.ui.common.VectorAnalogStick
import com.sbro.emucorev.ui.common.VectorOverlayButton
import com.sbro.emucorev.ui.settings.KeyboardMouseSettingsDialog
import com.sbro.emucorev.ui.settings.GamepadMappingDialog
import java.io.File
import com.sbro.emucorev.core.ConfigOverrides
import com.sbro.emucorev.core.ProfileWriteQueue
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.abs
import kotlin.math.roundToInt
import androidx.compose.material.icons.rounded.Save
import androidx.compose.material.icons.rounded.Restore
import androidx.compose.material.icons.rounded.Delete
import androidx.compose.material.icons.rounded.ErrorOutline
import androidx.compose.material.icons.automirrored.rounded.ExitToApp
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.unit.LayoutDirection
import kotlinx.coroutines.flow.collectLatest

private sealed interface SaveStateAction {
    val slot: Int

    data class Save(override val slot: Int, val overwrite: Boolean) : SaveStateAction
    data class Load(override val slot: Int) : SaveStateAction
    data class Delete(override val slot: Int) : SaveStateAction
}

@SuppressLint("ConfigurationScreenWidthHeight")
@Composable
fun EmulationOverlayHost(
    activity: Emulator,
    modifier: Modifier = Modifier
) {
    // Read currentGameId as Compose State — recomposes automatically when the
    // native core calls setCurrentGameId() after the game surface is ready.
    // Fall back to the intent-carried ID until the native callback fires.
    val nativeGameId = activity.currentGameId
    val gameId = nativeGameId.ifBlank { activity.currentGameIdOrIntent() }
    val launchStateLoading = activity.launchStateLoading
    val showRoutineStateFeedback = remember(activity) { !activity.returnsToNativeLibrary }
    val waitingForStateFrame = activity.stateFrameWaiting
    val autoSaving = activity.autoSaveInProgress
    val repository = remember(activity) { VitaGameSettingsRepository(activity) }
    val coreConfigRepository = remember(activity) { VitaCoreConfigRepository(activity) }
    val cheatWorkDispatcher = CheatOperationQueue.dispatcher
    val appPreferences = remember(activity) { AppPreferences(activity) }
    val confirmSaveStateActions by appPreferences.confirmSaveStateActionsFlow.collectAsState(
        initial = appPreferences.confirmSaveStateActions
    )
    val controlLayoutRepository = remember(activity) { TouchControlLayoutRepository(activity) }
    val controlPreferences = remember(activity) { ControlPreferences(activity) }
    val inputRemapRepository = remember(activity) { InputRemapRepository(activity) }
    // The button remap and a game's own stick feel follow the running title (Settings → Controls).
    LaunchedEffect(gameId) { inputRemapRepository.activateGame(gameId.ifBlank { null }) }
    DisposableEffect(activity) { onDispose { InputRemapRepository.deactivate() } }
    val gameControlFeel by InputRemapRepository.activeFeel.collectAsState()
    val globalControlFeel by controlPreferences.controlFeelFlow.collectAsState(initial = controlPreferences.controlFeel)
    val controlFeel = gameControlFeel ?: globalControlFeel
    val touchStickFeel = remember(controlFeel) { TouchStickFeel.from(controlFeel) }
    val gameTouchThrough by InputRemapRepository.activeTouchThrough.collectAsState()
    val globalTouchThrough by controlPreferences.touchThrough.collectAsState(initial = controlPreferences.touchThroughValue)
    val preferExternalPad by controlPreferences.preferExternalGamepadPlayerOne.collectAsState(
        initial = controlPreferences.preferExternalGamepadPlayerOneValue
    )
    LaunchedEffect(preferExternalPad) { HostGamepads.preferExternalPlayerOne = preferExternalPad }
    val gamepadHotkeysEnabled by controlPreferences.gamepadHotkeysEnabled.collectAsState(
        initial = controlPreferences.gamepadHotkeysEnabledValue
    )
    val gamepadHotkeys by controlPreferences.gamepadHotkeys.collectAsState(initial = controlPreferences.gamepadHotkeysValue)
    LaunchedEffect(gamepadHotkeysEnabled, gamepadHotkeys) {
        HostGamepads.Hotkeys.configure(gamepadHotkeysEnabled, gamepadHotkeys)
    }
    DisposableEffect(activity) { onDispose { HostGamepads.Hotkeys.configure(false, emptyMap()) } }
    val handleSettings by controlPreferences.gameMenuHandleSettings.collectAsState(
        initial = controlPreferences.currentGameMenuHandleSettings
    )
    val gameMenuHandleSkin = rememberGameMenuHandleSkin(
        controlPreferences.gameMenuHandleSkin.collectAsState(initial = controlPreferences.gameMenuHandleSkinValue).value
    )
    // How the menu opens and closes: Settings -> Customization, or an animation from the Store.
    val gameMenuMotion by controlPreferences.gameMenuMotion.collectAsState(initial = controlPreferences.gameMenuMotionValue)
    // Idle dimming is shared by the on-screen controls and the edge handle; touching either wakes both.
    // Every pointer event on the overlay stamps this. It is read only inside the effect below (through a
    // snapshot flow), never in composition: a keyed LaunchedEffect read it here and recomposed the whole
    // game screen on every touch move while playing.
    val lastOverlayTouchNanos = remember { mutableLongStateOf(0L) }
    var overlayIdle by remember { mutableStateOf(false) }
    LaunchedEffect(controlFeel.autoDimSeconds) {
        androidx.compose.runtime.snapshotFlow { lastOverlayTouchNanos.longValue }.collectLatest {
            overlayIdle = false
            if (controlFeel.autoDimSeconds > 0) {
                kotlinx.coroutines.delay(controlFeel.autoDimSeconds * 1000L)
                overlayIdle = true
            }
        }
    }
    val dimFactor by androidx.compose.animation.core.animateFloatAsState(
        targetValue = if (overlayIdle) controlFeel.dimOpacity / 100f else 1f,
        animationSpec = tween(durationMillis = if (overlayIdle) 600 else 120),
        label = "overlay_auto_dim"
    )
    val rearTouchRepository = remember(activity) { com.sbro.emucorev.core.input.RearTouchProfileRepository(activity) }
    var rearTouchProfile by remember(activity, gameId) { mutableStateOf(rearTouchRepository.effective(gameId)) }
    var showRearTouchSettings by remember(gameId) { mutableStateOf(false) }
    LaunchedEffect(rearTouchProfile) { activity.rearTouchInput.configure(rearTouchProfile) }
    val customizationPreferences = remember(activity) { CustomizationPreferences(activity) }
    val customization by customizationPreferences.settings.collectAsState()
    val overlayBridge = remember(activity) { activity.getmOverlay() }

    // A finger can be lifted while the controls are being hidden (menu opens,
    // IME shows, activity pauses); Android then never delivers ACTION_UP to the
    // stick and the axis would stay where it was. Zero both sticks on every
    // such edge so the game never keeps a direction pressed.
    fun resetOverlayAxes() {
        overlayBridge.sendAxis(InputOverlay.ControlId.axis_left_x, 0.toShort())
        overlayBridge.sendAxis(InputOverlay.ControlId.axis_left_y, 0.toShort())
        overlayBridge.sendAxis(InputOverlay.ControlId.axis_right_x, 0.toShort())
        overlayBridge.sendAxis(InputOverlay.ControlId.axis_right_y, 0.toShort())
    }
    val initialProfile = remember(activity, gameId) { repository.loadProfile(gameId) }
    var config by remember(activity, gameId) { mutableStateOf(initialProfile.config) }
    var frameGenerationOverride by remember(activity, gameId) {
        mutableStateOf(initialProfile.config.frameGeneration.takeIf { VitaCoreConfig::frameGeneration.name in initialProfile.overrides.orEmpty() })
    }
    var keyboardMouseOverride by remember(activity, gameId) {
        mutableStateOf<KeyboardMouseSettings?>(initialProfile.keyboardMouse)
    }
    val globalKeyboardMouseSettings by KeyboardMouseManager.globalSettings.collectAsState()
    var showKeyboardMouseSettings by remember(gameId) { mutableStateOf(false) }
    var showGamepadMapping by remember(gameId) { mutableStateOf(false) }
    val guide = remember { GameGuide() }
    LaunchedEffect(keyboardMouseOverride) {
        KeyboardMouseManager.setPerGameOverride(keyboardMouseOverride)
    }
    var controlLayout by remember(activity) { mutableStateOf(controlLayoutRepository.load()) }
    var controlsEditMode by remember { mutableStateOf(false) }
    var editorProfileRevision by remember { mutableIntStateOf(0) }
    var menuOpen by remember { mutableStateOf(false) }
    // Per-game frame rate (game default / 30 / 60). Kept in its own controller: this composable is already at the
    // size where ART's verifier rejects it when more locals and lambdas are added here.
    val frameRate = rememberGameFrameRateController(activity, gameId, menuOpen)
    val secondDisplaySession = remember(activity, gameId) {
        SecondaryDisplaySession().apply {
            gameplaySurface = HostActivity.mSurface
        }
    }
    val companionSettings by appPreferences.companionDisplaySettings.collectAsState(initial = CompanionDisplaySettings())
    val companionDisplay = rememberSecondaryDisplay()
    // While the second display shows the touch gamepad, the main overlay steps aside unless kept.
    val companionGamepadTakesOver = secondDisplaySession.gamepadShown && !companionSettings.keepMainOverlay
    val swapScreens: (() -> Unit)? = companionDisplay?.let { display ->
        {
            secondDisplaySession.requestedDisplayId =
                if (secondDisplaySession.requestedDisplayId == display.displayId) null else display.displayId
        }
    }
    // "Start games on the second display": move the game over once, when its surface first exists.
    var movedToSecondDisplay by remember(gameId) { mutableStateOf(false) }
    LaunchedEffect(companionDisplay?.displayId, companionSettings.startOnSecondDisplay, secondDisplaySession.gameplaySurface, gameId) {
        val display = companionDisplay ?: return@LaunchedEffect
        if (!movedToSecondDisplay && companionSettings.startOnSecondDisplay && gameId.isNotBlank() &&
            secondDisplaySession.gameplaySurface != null
        ) {
            movedToSecondDisplay = true
            secondDisplaySession.requestedDisplayId = display.displayId
        }
    }
    // Largest internal resolution the running session can switch to (0 = not switchable live).
    var liveResolutionLimit by remember { mutableFloatStateOf(0f) }
    var screenFilterMask by remember { mutableIntStateOf(LiveGraphicsSettings.BASIC_FILTER_MASK) }
    var resolutionApplying by remember { mutableStateOf(false) }
    var liveResolution by remember { mutableFloatStateOf(0f) }
    val showQuickBar by appPreferences.showEmulationQuickBarFlow.collectAsState(
        initial = appPreferences.showEmulationQuickBar
    )
    var menuButtonVisible by remember { mutableStateOf(false) }
    var userPaused by remember { mutableStateOf(false) }
    // Vita shell sessions draw the loading dialog from the firmware resource pack.
    val vitaDialogMode = remember(activity) { activity.returnsToNativeLibrary }
    var vitaDialogAssets by remember { mutableStateOf<VitaDialogAssets?>(null) }
    var vitaDialogResolved by remember { mutableStateOf(!vitaDialogMode) }
    LaunchedEffect(vitaDialogMode) {
        if (!vitaDialogMode) return@LaunchedEffect
        vitaDialogAssets = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) {
            VitaDialogAssets.packDirectory(activity)?.let(VitaDialogAssets::load)
        }
        vitaDialogResolved = true
    }
    var saveStateBusyLoading by remember { mutableStateOf(false) }
    var saveStateBusySaving by remember { mutableStateOf(false) }
    // A save that did not complete: shown as a dialog, so the closing progress dialog never reads as success.
    var saveStateFailure by remember { mutableStateOf<SaveStateFailure?>(null) }
    var pendingSaveStateAction by remember { mutableStateOf<SaveStateAction?>(null) }
    // Remembered per game (applied again at session start); only meaningful while the touch switch is shown.
    var touchMode by remember(gameId) {
        mutableIntStateOf(if (initialProfile.config.overlayShowTouchSwitch) rearTouchRepository.touchMode(gameId) else 0)
    }
    LaunchedEffect(gameId) { if (touchMode != 0) overlayBridge.sendTouchState(touchMode) }
    fun setTouchModePersisted(mode: Int) {
        touchMode = mode
        overlayBridge.sendTouchState(mode)
        rearTouchRepository.setTouchMode(gameId, mode)
    }
    var exitDialogVisible by remember { mutableStateOf(false) }
    var cheatSnapshot by remember(activity) { mutableStateOf(VitaCheatSnapshot.EMPTY) }
    var sessionElapsedMs by remember(activity) { mutableLongStateOf(activity.currentPlayTimeElapsedMs()) }
    val installedGame = remember(activity, gameId) {
        InstalledGameRepository().findByTitleId(activity, gameId)
    }
    val gameTitle = remember(activity, gameId, installedGame) {
        installedGame?.title
            ?.takeIf { it.isNotBlank() && !it.equals(gameId, ignoreCase = true) }
            ?: activity.getRunningGameTitle().takeIf { it.isNotBlank() && !it.equals(gameId, ignoreCase = true) }
            ?: gameId
    }
    val gameIconPath = installedGame?.iconPath
    val hasPhysicalGamepad = activity.hasPhysicalGamepad
    val nativeImeActive = activity.nativeKeyboardRequested && activity.nativeImeState?.active == true
    var showControlsWithGamepad by remember { mutableStateOf(false) }
    val controlsSuppressedByGamepad = hasPhysicalGamepad && !showControlsWithGamepad
    val controlsVisible = config.enableGamepadOverlay && !controlsSuppressedByGamepad
    val touchControlsActive = !nativeImeActive && (controlsEditMode || (config.enableGamepadOverlay && !controlsSuppressedByGamepad))
    val showTouchControls = !activity.exitInProgress && !nativeImeActive && !menuOpen && !saveStateBusyLoading && !waitingForStateFrame &&
        !companionGamepadTakesOver &&
        !saveStateBusySaving && pendingSaveStateAction == null && saveStateFailure == null &&
        (
            controlsEditMode ||
                (
                    touchControlsActive &&
                        overlayBridge.effectiveOverlayMask != 0
                )
            )
    val effectivePaused = userPaused || menuOpen || guide.isOpen || controlsEditMode || saveStateBusyLoading ||
        saveStateBusySaving || autoSaving || activity.exitInProgress || pendingSaveStateAction != null || saveStateFailure != null
    val lifecycleOwner = LocalLifecycleOwner.current
    var inputResumed by remember(lifecycleOwner) {
        mutableStateOf(lifecycleOwner.lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED))
    }
    DisposableEffect(lifecycleOwner) {
        val observer = LifecycleEventObserver { _, event ->
            inputResumed = lifecycleOwner.lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)
            if (event == Lifecycle.Event.ON_PAUSE || event == Lifecycle.Event.ON_STOP) {
                resetOverlayAxes()
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose { lifecycleOwner.lifecycle.removeObserver(observer) }
    }
    LaunchedEffect(effectivePaused, inputResumed, nativeImeActive, showRearTouchSettings, waitingForStateFrame) {
        activity.rearTouchInput.setActive(inputResumed && !effectivePaused && !nativeImeActive && !showRearTouchSettings && !waitingForStateFrame)
        activity.setPeripheralsSuspended(!inputResumed || effectivePaused || showRearTouchSettings)
    }
    DisposableEffect(activity) {
        onDispose { activity.rearTouchInput.setActive(false); activity.rearTouchInput.capture = null }
    }
    LaunchedEffect(showTouchControls, menuOpen, nativeImeActive) {
        if (!showTouchControls || menuOpen || nativeImeActive) resetOverlayAxes()
    }
    LaunchedEffect(menuOpen, gameId) {
        if (menuOpen && CHEATS_ENABLED && gameId.isNotBlank()) {
            cheatSnapshot = withContext(cheatWorkDispatcher) { CheatBridge.snapshot(gameId) }
        }
    }

    val saveStateRepository = remember(activity) { SaveStateRepository(activity) }
    var saveStateSlots by remember(activity, gameId) { mutableStateOf(emptyList<SaveStateSlot>()) }
    var selectedSaveStateSlot by remember(activity) { mutableIntStateOf(SaveStateRepository.QUICK_SLOT) }
    var saveStateBusy by remember { mutableStateOf(false) }
    var saveStatesRefreshKey by remember { mutableIntStateOf(0) }

    LaunchedEffect(gameId, saveStatesRefreshKey) {
        if (gameId.isBlank()) {
            saveStateSlots = emptyList()
            return@LaunchedEffect
        }
        saveStateSlots = withContext(Dispatchers.IO) { saveStateRepository.listSlots(gameId) }
    }

    fun saveStateSlotName(slot: Int): String =
        if (slot == SaveStateRepository.QUICK_SLOT) {
            activity.getString(R.string.emulation_savestate_quick_label)
        } else {
            activity.getString(R.string.emulation_savestate_slot_label, slot)
        }

    val overlayScope = rememberCoroutineScope()

    fun performSaveStateAction(action: SaveStateAction) {
        val refusal = saveStateRefusalReason(
            gameIdBlank = gameId.isBlank(),
            exitInProgress = activity.exitInProgress,
            launchStateLoading = launchStateLoading.active,
            waitingForStateFrame = waitingForStateFrame,
            saveStateBusy = saveStateBusy
        )
        if (refusal != null) {
            Log.w("SaveStateOverlay", "${action.javaClass.simpleName} refused: $refusal")
            Toast.makeText(activity, refusal.messageRes, Toast.LENGTH_SHORT).show()
            return
        }
        // Claim the busy state before the coroutine is dispatched: a second tap or quick-save shortcut in the same
        // frame must hit the refusal check above instead of starting a second operation.
        saveStateBusy = true
        saveStateBusySaving = action is SaveStateAction.Save
        saveStateBusyLoading = action is SaveStateAction.Load
        overlayScope.launch {
            val restoreMenuOnFailure = menuOpen
            withSaveStateMenuPause(
                setPaused = activity::setMenuPausedAndAwait,
                pausedAfter = {
                    saveStateBusy = false
                    saveStateBusySaving = false
                    saveStateBusyLoading = false
                    activity.exitInProgress || activity.autoSaveInProgress || userPaused || menuOpen || guide.isOpen ||
                        controlsEditMode || pendingSaveStateAction != null
                }
            ) {
                if (saveStateBusyLoading) {
                    menuOpen = false
                }
                val result = try {
                    withContext(Dispatchers.IO) {
                        when (action) {
                            is SaveStateAction.Save -> saveStateRepository.save(gameId, action.slot, BuildConfig.VERSION_NAME)
                            is SaveStateAction.Load -> saveStateRepository.load(gameId, action.slot)
                            is SaveStateAction.Delete -> saveStateRepository.delete(gameId, action.slot)
                        }
                    }
                } catch (cancelled: CancellationException) {
                    if (action is SaveStateAction.Load) menuOpen = restoreMenuOnFailure
                    saveStateBusy = false
                    saveStateBusySaving = false
                    saveStateBusyLoading = false
                    throw cancelled
                } catch (error: Exception) {
                    Log.e("SaveStateOverlay", "Save-state action failed before returning a result", error)
                    SaveStateResult(
                        status = SaveStateResult.STATUS_IO_ERROR,
                        error = error.message ?: "save state operation failed",
                        bytes = 0L,
                        titleId = gameId,
                        appVersion = "",
                        engineVersion = 0,
                        sessionMatch = true,
                        timestamp = 0L
                    )
                }
                saveStatesRefreshKey++
                when (action) {
                    is SaveStateAction.Save -> AppAnalytics.logSaveStateAction("save", false, result.isOk)
                    is SaveStateAction.Load ->
                        if (!result.requiresRendererRestart) AppAnalytics.logSaveStateAction("load", false, result.isOk)
                    is SaveStateAction.Delete -> Unit
                }
                if (!result.isOk) {
                    Log.e("SaveStateOverlay", "${action.javaClass.simpleName} failed (${result.status}): ${result.error}")
                }
                if (action is SaveStateAction.Load && result.requiresRendererRestart) {
                    // Preflight has not touched the guest. Recreate the renderer
                    // with the archived session settings, then perform a cold restore.
                    val launch = VitaLaunchBridge.launchInstalledTitleWithSaveState(
                        activity, gameId, saveStateRepository.stateFile(gameId, action.slot).absolutePath
                    )
                    if (launch == VitaLaunchBridge.LaunchResult.Success) {
                        menuOpen = false
                        userPaused = false
                        return@withSaveStateMenuPause
                    }
                }
                val messageRes = when {
                    result.isOk -> when (action) {
                        is SaveStateAction.Save -> R.string.emulation_savestate_saved_toast
                        is SaveStateAction.Load -> R.string.emulation_savestate_loaded_toast
                        is SaveStateAction.Delete -> R.string.emulation_savestate_deleted_toast
                    }
                    result.isSessionMismatch -> R.string.emulation_savestate_session_mismatch_toast
                    result.isTitleMismatch -> R.string.emulation_savestate_title_mismatch_toast
                    result.isUnsupportedVersion -> R.string.emulation_savestate_other_version_toast
                    else -> R.string.emulation_savestate_failed_toast
                }
                if (!result.sessionUsable && action is SaveStateAction.Load) {
                    menuOpen = false
                    saveStateBusy = false
                    saveStateBusySaving = false
                    saveStateBusyLoading = false
                    Toast.makeText(activity, messageRes, Toast.LENGTH_SHORT).show()
                    activity.exitEmulation(autoSave = false)
                    return@withSaveStateMenuPause
                }
                if (result.isOk && action is SaveStateAction.Load) {
                    // A load restores the save's internal resolution; the per-game profile is
                    // never rewritten from a save. Switch back live to the configured resolution
                    // (same path as the menu) so the menu shows what renders.
                    val liveResolution = withContext(Dispatchers.Default) { activity.getLiveResolutionMultiplier() }
                    val limit = withContext(Dispatchers.Default) { activity.getLiveResolutionLimit() }
                    val target = LiveGraphicsSettings.resolutionAfterLoad(config.resolutionMultiplier, liveResolution, limit)
                    if (target != null && !withContext(Dispatchers.Default) { activity.setLiveResolutionMultiplier(target) })
                        Toast.makeText(activity, R.string.emulation_menu_resolution_failed, Toast.LENGTH_SHORT).show()
                    menuOpen = false
                    userPaused = false
                } else if (action is SaveStateAction.Load) {
                    menuOpen = restoreMenuOnFailure
                }
                saveStateBusy = false
                saveStateBusySaving = false
                saveStateBusyLoading = false
                if (action is SaveStateAction.Save && !result.isOk) {
                    saveStateFailure = saveStateFailureReason(result.status)
                } else if (showRoutineStateFeedback || !result.isOk || action is SaveStateAction.Delete) {
                    Toast.makeText(activity, messageRes, Toast.LENGTH_SHORT).show()
                }
            }
        }
    }

    fun requestQuickSave() {
        val exists = saveStateSlots.firstOrNull { it.slot == SaveStateRepository.QUICK_SLOT }?.exists == true
        if (exists && confirmSaveStateActions) {
            pendingSaveStateAction = SaveStateAction.Save(SaveStateRepository.QUICK_SLOT, overwrite = true)
        } else {
            performSaveStateAction(SaveStateAction.Save(SaveStateRepository.QUICK_SLOT, overwrite = exists))
        }
    }

    fun requestQuickLoad() {
        val quick = saveStateSlots.firstOrNull { it.slot == SaveStateRepository.QUICK_SLOT }
        if (quick == null || !quick.exists) {
            Toast.makeText(activity, R.string.emulation_savestate_empty, Toast.LENGTH_SHORT).show()
        } else {
            if (confirmSaveStateActions) {
                pendingSaveStateAction = SaveStateAction.Load(SaveStateRepository.QUICK_SLOT)
            } else {
                performSaveStateAction(SaveStateAction.Load(SaveStateRepository.QUICK_SLOT))
            }
        }
    }

    val keyboardMouseInputActive = inputResumed && !menuOpen && !guide.isOpen && !controlsEditMode && !userPaused &&
        !nativeImeActive && !activity.exitInProgress && !saveStateBusy && !waitingForStateFrame &&
        pendingSaveStateAction == null && saveStateFailure == null && !launchStateLoading.active
    LaunchedEffect(keyboardMouseInputActive) {
        KeyboardMouseManager.setEmulationInputEnabled(keyboardMouseInputActive)
    }
    DisposableEffect(Unit) {
        onDispose {
            KeyboardMouseManager.setEmulationInputEnabled(false)
            KeyboardMouseManager.setPerGameOverride(null)
        }
    }
    LaunchedEffect(activity) {
        KeyboardMouseManager.shortcuts.collect { shortcut ->
            when (shortcut) {
                KeyboardMouseManager.ShortcutAction.QUICK_SAVE -> requestQuickSave()
                KeyboardMouseManager.ShortcutAction.QUICK_LOAD -> requestQuickLoad()
                KeyboardMouseManager.ShortcutAction.OPEN_GUIDE -> guide.open()
            }
        }
    }

    DisposableEffect(activity, gameId) {
        activity.setCheatImportHandler { uri ->
            overlayScope.launch {
                val imported = withContext(Dispatchers.IO) {
                    runCatching {
                        val displayName = activity.contentResolver
                            .query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
                            ?.use { cursor -> if (cursor.moveToFirst()) cursor.getString(0) else null }
                        val temp = File(activity.cacheDir, "cheat_import.tmp")
                        activity.contentResolver.openInputStream(uri)?.use { input ->
                            temp.outputStream().use { output -> input.copyTo(output) }
                        }
                        CheatBridge.importFile(gameId, temp.absolutePath, displayName ?: "cheats.psv")
                    }.getOrDefault(VitaCheatSnapshot.EMPTY)
                }
                if (imported.cheats.isNotEmpty()) {
                    cheatSnapshot = imported
                    Toast.makeText(activity, R.string.emulation_cheats_import_success, Toast.LENGTH_SHORT).show()
                } else {
                    Toast.makeText(activity, R.string.emulation_cheats_import_failed, Toast.LENGTH_SHORT).show()
                }
            }
        }
        onDispose { activity.setCheatImportHandler(null) }
    }
    val gyroController = remember(activity, overlayBridge) {
        AndroidGyroscopeInput(activity) { emittedMode, x, y ->
            val rightStick = emittedMode == VitaCoreConfig.GYRO_MODE_AIM
            val axisX = if (rightStick) {
                InputOverlay.ControlId.axis_right_x
            } else {
                InputOverlay.ControlId.axis_left_x
            }
            val axisY = if (rightStick) {
                InputOverlay.ControlId.axis_right_y
            } else {
                InputOverlay.ControlId.axis_left_y
            }
            fun quantize(value: Float): Short = (value * Short.MAX_VALUE)
                .roundToInt()
                .coerceIn(Short.MIN_VALUE.toInt(), Short.MAX_VALUE.toInt())
                .toShort()
            overlayBridge.sendAxis(axisX, quantize(x))
            overlayBridge.sendAxis(axisY, quantize(y))
        }
    }

    // Menu changes are stored as per-game overrides (only the fields the user changed) by one background writer;
    // the UI thread never touches the disk. The scope is not tied to the composition so a pending write finishes.
    val profileWriter = remember(activity, gameId) {
        ProfileWriteQueue(CoroutineScope(SupervisorJob() + Dispatchers.IO), Dispatchers.IO) { latest, changed, released ->
            // Blank ids (core has not reported the title yet) are ignored by the repository.
            repository.saveOverrides(gameId, latest, changed, released)
        }
    }
    val keyboardMouseWriter = remember(activity, gameId) {
        CoroutineScope(SupervisorJob() + Dispatchers.IO.limitedParallelism(1))
    }

    fun persistConfig(transform: (VitaCoreConfig) -> VitaCoreConfig) {
        val before = config
        val after = transform(before)
        config = after
        profileWriter.submit(after, ConfigOverrides.changed(before, after))
        activity.updateGamepadRuntimeInputSettings(after.copy(gamepadBindings = GamepadBindingRules.merge(
            initialProfile.globalGamepadBindings, after.gamepadBindings
        )))
    }

    /** The overlay follows the global settings again: the game no longer has values of its own for [fields]. */
    fun followGlobalSettings(fields: Set<String>) {
        overlayScope.launch {
            val global = withContext(Dispatchers.IO) { coreConfigRepository.load() }
            config = ConfigOverrides.merge(config, global, fields)
            profileWriter.submit(config, emptySet(), released = fields)
        }
    }

    // The core takes these between two operations on the session (a quick load can last seconds): one after another, never on the UI thread.
    val coreSettingsDispatcher = remember { Dispatchers.Default.limitedParallelism(1) }

    fun applyRuntimeCoreSettings() {
        val now = config
        overlayScope.launch(coreSettingsDispatcher) {
            activity.applyRuntimeCoreSettings(
                now.vSync,
                now.stretchDisplayArea,
                now.frameLimit,
                now.showCompileShaders,
                now.pstvMode
            )
        }
    }

    // Read once at session start (so the row is ready when the menu opens) and again on every open.
    LaunchedEffect(menuOpen) {
        liveResolutionLimit = withContext(Dispatchers.Default) { activity.getLiveResolutionLimit() }
        screenFilterMask = withContext(Dispatchers.Default) { activity.getLiveScreenFilterMask() }
        liveResolution = withContext(Dispatchers.Default) { activity.getLiveResolutionMultiplier() }
        if (menuOpen && BuildConfig.DEBUG) Log.d("EmulationMenu", "menu resolution live=$liveResolution profile=${config.resolutionMultiplier} limit=$liveResolutionLimit")
    }

    DisposableEffect(config) {
        activity.rearTouchInput.stretchDisplay = config.stretchDisplayArea
        overlayBridge.synchronizeConfig(config)
        applyRuntimeCoreSettings()
        onDispose {}
    }

    DisposableEffect(
        lifecycleOwner,
        effectivePaused,
        nativeImeActive,
        config.gyroMode,
        config.gyroSensitivity,
        config.gyroSmoothing,
        config.gyroInvertX,
        config.gyroInvertY
    ) {
        fun startGyroscope() {
            if (!effectivePaused && !nativeImeActive && config.gyroMode != VitaCoreConfig.GYRO_MODE_OFF) {
                gyroController.start(
                    mode = config.gyroMode,
                    sensitivityPercent = config.gyroSensitivity,
                    smoothingPercent = config.gyroSmoothing,
                    invertX = config.gyroInvertX,
                    invertY = config.gyroInvertY
                )
            }
        }
        val observer = LifecycleEventObserver { _, event ->
            when (event) {
                Lifecycle.Event.ON_RESUME -> startGyroscope()
                Lifecycle.Event.ON_PAUSE,
                Lifecycle.Event.ON_STOP -> gyroController.stop()
                else -> Unit
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        if (lifecycleOwner.lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)) {
            startGyroscope()
        }
        onDispose {
            lifecycleOwner.lifecycle.removeObserver(observer)
            gyroController.stop()
        }
    }

    LaunchedEffect(effectivePaused) {
        activity.setMenuPaused(effectivePaused)
    }

    LaunchedEffect(nativeImeActive) {
        if (nativeImeActive) {
            menuOpen = false
            controlsEditMode = false
            userPaused = false // Vita must keep running to consume text/Enter callbacks.
            overlayBridge.setIsInEditMode(false)
        }
    }

    LaunchedEffect(touchControlsActive) {
        overlayBridge.setTouchControlsActive(touchControlsActive)
    }

    LaunchedEffect(showTouchControls, inputResumed) {
        while (showTouchControls && inputResumed) {
            // The native session drops the virtual controller on an in-process relaunch
            // (LoadExec, e.g. the God of War Collection menu), so keep watching instead
            // of attaching once and assuming it stays attached.
            kotlinx.coroutines.delay(if (overlayBridge.ensureControllerAttached()) 1_000 else 350)
        }
    }

    LaunchedEffect(menuOpen, controlsEditMode) {
        if (menuOpen || controlsEditMode) {
            menuButtonVisible = true
        }
    }

    LaunchedEffect(activity) {
        while (true) {
            activity.heartbeatPlayTimeSession()
            kotlinx.coroutines.delay(1_000)
        }
    }

    LaunchedEffect(activity, menuOpen) {
        while (menuOpen) {
            sessionElapsedMs = activity.currentPlayTimeElapsedMs()
            kotlinx.coroutines.delay(1_000)
        }
    }

    LaunchedEffect(menuOpen, menuButtonVisible) {
        if (!menuOpen && menuButtonVisible) {
            kotlinx.coroutines.delay(5_000)
            if (!menuOpen) {
                menuButtonVisible = false
            }
        }
    }

    DisposableEffect(activity) {
        activity.setOverlayBackHandler {
            if (activity.exitInProgress || saveStateBusyLoading || saveStateBusySaving || activity.stateFrameWaiting || activity.launchStateLoading.active) {
                true
            } else if (exitDialogVisible) {
                exitDialogVisible = false
                true
            } else if (saveStateFailure != null) {
                saveStateFailure = null
                true
            } else if (pendingSaveStateAction != null) {
                pendingSaveStateAction = null
                true
            } else if (controlsEditMode) {
                controlsEditMode = false
                overlayBridge.setIsInEditMode(false)
                true
            } else {
                menuOpen = !menuOpen
                menuButtonVisible = true
                true
            }
        }
        activity.setOverlayMenuButtonRevealHandler {
            menuButtonVisible = true
        }
        activity.setOverlayPauseMenuOpenHandler {
            if (!activity.exitInProgress && !activity.launchStateLoading.active && !activity.stateFrameWaiting && !saveStateBusy) {
                menuOpen = true
                menuButtonVisible = true
            }
        }
        onDispose {
            activity.setOverlayBackHandler(null)
            activity.setOverlayMenuButtonRevealHandler(null)
            activity.setOverlayPauseMenuOpenHandler(null)
            activity.setOverlayMenuKeyHandler(null)
            customizationPreferences.close()
        }
    }

    // Confirmation dialogs are drawn in the same window as whatever opened them: the pause menu
    // is its own window, so its dialogs must live inside it (as the top layer) to be visible.
    @Composable
    fun ConfirmDialogs() {
        pendingSaveStateAction?.let { action ->
            val titleRes = when (action) {
                is SaveStateAction.Save -> R.string.emulation_savestate_confirm_save_title
                is SaveStateAction.Load -> R.string.emulation_savestate_confirm_load_title
                is SaveStateAction.Delete -> R.string.emulation_savestate_confirm_delete_title
            }
            val bodyRes = when (action) {
                is SaveStateAction.Save -> R.string.emulation_savestate_confirm_save_body
                is SaveStateAction.Load -> R.string.emulation_savestate_confirm_load_body
                is SaveStateAction.Delete -> R.string.emulation_savestate_confirm_delete_body
            }
            val confirmRes = when (action) {
                is SaveStateAction.Save -> R.string.emulation_savestate_save_action
                is SaveStateAction.Load -> R.string.emulation_savestate_load_action
                is SaveStateAction.Delete -> R.string.emulation_savestate_delete_action
            }
            OverlayConfirmDialog(
                title = stringResource(titleRes),
                body = stringResource(bodyRes, saveStateSlotName(action.slot)),
                confirmText = stringResource(confirmRes),
                dismissText = stringResource(R.string.common_cancel),
                icon = when (action) {
                    is SaveStateAction.Save -> Icons.Rounded.Save
                    is SaveStateAction.Load -> Icons.Rounded.Restore
                    is SaveStateAction.Delete -> Icons.Rounded.Delete
                },
                destructive = action is SaveStateAction.Delete,
                onConfirm = {
                    pendingSaveStateAction = null
                    performSaveStateAction(action)
                },
                onDismiss = { pendingSaveStateAction = null }
            )
        }

        saveStateFailure?.let { failure ->
            OverlayConfirmDialog(
                title = stringResource(R.string.emulation_savestate_save_failed_title),
                body = stringResource(failure.messageRes),
                confirmText = stringResource(R.string.common_close),
                dismissText = "",
                icon = Icons.Rounded.ErrorOutline,
                destructive = true,
                onConfirm = { saveStateFailure = null },
                onDismiss = { saveStateFailure = null }
            )
        }

        if (exitDialogVisible) {
            OverlayConfirmDialog(
                title = stringResource(R.string.emulation_exit_confirm_title),
                body = stringResource(R.string.emulation_exit_confirm_body),
                confirmText = stringResource(R.string.emulation_exit_confirm_action),
                dismissText = stringResource(R.string.emulation_exit_cancel_action),
                icon = Icons.AutoMirrored.Rounded.ExitToApp,
                destructive = true,
                onConfirm = {
                    exitDialogVisible = false
                    activity.exitEmulation()
                },
                onDismiss = { exitDialogVisible = false }
            )
        }
    }

    // Here, not around the controls: they go away for the menu, and would load the skin again,
    // first showing the ordinary controls, each time they come back.
    val controlSkin = com.sbro.emucorev.ui.common.rememberAppliedControlSkin()
    val quickDockTapGuard = remember { QuickDockTapGuard() }
    var quickDockOpen by remember { mutableStateOf(false) }
    // A full-screen pointerInput node becomes the Android touch target and can keep raw Vita
    // touchscreen gestures from reaching the SurfaceView. Only observe outside taps while the
    // dock is actually open; leave the game surface unobstructed during play.
    Box(
        modifier = modifier.fillMaxSize().then(
            if (quickDockOpen) Modifier.closeQuickDockOnOutsideTap(quickDockTapGuard) else Modifier
        )
    ) {
        PerformanceStatsOverlay(visible = inputResumed && !menuOpen && !controlsEditMode && !nativeImeActive &&
            !activity.exitInProgress && !saveStateBusy && !waitingForStateFrame && !launchStateLoading.active && pendingSaveStateAction == null &&
            LabSession.statsOverlayAllowed,
            titleId = gameId)
        if (showTouchControls && inputResumed && controlSkin.loaded) {
            // while the touch switch sends fingers to the back panel, the buttons stay buttons only
            val touchThroughActive = (gameTouchThrough ?: globalTouchThrough) && touchMode == 0 && !controlsEditMode && !menuOpen
            val touchThrough = remember(touchThroughActive) {
                if (touchThroughActive) TouchThrough { type, finger, x, y ->
                    com.sbro.emucorev.core.vita.HostBridge.finger(type, TOUCH_THROUGH_DEVICE, finger, x, y, 1f)
                } else null
            }
            DisposableEffect(touchThrough) { onDispose { touchThrough?.releaseAll() } }
            androidx.compose.runtime.CompositionLocalProvider(
                com.sbro.emucorev.ui.common.LocalControlSkin provides controlSkin.bitmaps,
                LocalTouchStickFeel provides touchStickFeel,
                LocalTouchThrough provides touchThrough
            ) {
            OnScreenControls(
                modifier = Modifier
                    .fillMaxSize()
                    .graphicsLayer(alpha = if (controlsEditMode) 1f else dimFactor),
                overlayScale = config.overlayScale,
                overlayOpacity = config.overlayOpacity,
                showTouchSwitch = config.overlayShowTouchSwitch,
                touchMode = touchMode,
                visualStyle = customization.touchControlVisualStyle,
                pressEffect = customization.touchControlPressEffect,
                touchHaptics = config.touchHaptics,
                touchHapticsPreset = config.touchHapticsPreset,
                touchHapticsStrength = config.touchHapticsStrength,
                editMode = controlsEditMode,
                savedLayout = controlLayout,
                editorProfileRevision = editorProfileRevision,
                titleId = gameId,
                appName = gameTitle,
                editorSubtitle = if (gameId.isNotBlank()) {
                    stringResource(R.string.controls_editor_game_scope, gameTitle)
                } else {
                    stringResource(R.string.controls_editor_global_scope)
                },
                onLayoutChange = { updated ->
                    controlLayout = updated
                    controlLayoutRepository.save(updated)
                },
                onEditDone = {
                    controlsEditMode = false
                    overlayBridge.setIsInEditMode(false)
                },
                onEditReset = {
                    editorProfileRevision++
                    controlLayoutRepository.reset()
                    controlLayout = controlLayoutRepository.load()
                    followGlobalSettings(setOf("overlayScale", "overlayOpacity"))
                },
                onBackTouchToggle = {
                    lastOverlayTouchNanos.longValue = System.nanoTime()
                    setTouchModePersisted((touchMode + 1) % 3)
                },
                onButtonChange = { button, pressed ->
                    if (pressed) lastOverlayTouchNanos.longValue = System.nanoTime()
                    overlayBridge.sendButton(button, pressed)
                },
                onAxisChange = { axis, value ->
                    lastOverlayTouchNanos.longValue = System.nanoTime()
                    overlayBridge.sendAxis(axis, value)
                }
            )
            }
        }

        if (inputResumed && !effectivePaused && !nativeImeActive && !waitingForStateFrame && !activity.exitInProgress) {
            RearTouchControls(rearTouchProfile, activity.rearTouchInput)
        }
        if (showRearTouchSettings) {
            RearTouchSettingsDialog(rearTouchRepository, gameId, activity.rearTouchInput,
                onProfileChanged = { rearTouchProfile = it }, onDismiss = { showRearTouchSettings = false })
        }

        val configuration = LocalConfiguration.current
        val useSidePanel = configuration.screenWidthDp > configuration.screenHeightDp

        val menuCallbacks = EmulationMenuCallbacks(
            onCloseMenu = { menuOpen = false },
            onRearTouchSettings = { showRearTouchSettings = true },
            onEdgeHandleChange = controlPreferences::setGameMenuEdgeHandle,
            onOpenGuide = guide::open,
            onPauseToggle = {
                if (effectivePaused) {
                    userPaused = false
                    menuOpen = false
                    if (controlsEditMode) {
                        controlsEditMode = false
                        overlayBridge.setIsInEditMode(false)
                    }
                } else {
                    userPaused = true
                    menuButtonVisible = true
                }
            },
            onExit = { exitDialogVisible = true },
            onEditControls = {
                persistConfig { it.copy(enableGamepadOverlay = true) }
                menuOpen = false
                menuButtonVisible = true
                controlsEditMode = true
                overlayBridge.setIsInEditMode(true)
            },
            onControlsVisibility = {
                if (controlsVisible) {
                    // A gamepad caused the auto-hide, so only clear the session override
                    // and keep the user's persisted preference for when it disconnects.
                    if (hasPhysicalGamepad) {
                        showControlsWithGamepad = false
                    } else {
                        persistConfig { it.copy(enableGamepadOverlay = false) }
                    }
                } else {
                    showControlsWithGamepad = true
                    if (!config.enableGamepadOverlay) {
                        persistConfig { it.copy(enableGamepadOverlay = true) }
                    }
                }
            },
            onOpenKeyboardMouseSettings = { showKeyboardMouseSettings = true },
            onOpenGamepadMapping = { showGamepadMapping = true },
            onResetOverlay = {
                editorProfileRevision++
                controlLayoutRepository.reset()
                controlLayout = controlLayoutRepository.load()
                persistConfig { it.copy(enableGamepadOverlay = true) }
                followGlobalSettings(setOf("overlayShowTouchSwitch", "overlayScale", "overlayOpacity"))
                setTouchModePersisted(0)
            },
            onTouchSwitch = { enabled ->
                persistConfig { it.copy(overlayShowTouchSwitch = enabled) }
                if (!enabled) setTouchModePersisted(0)
            },
            onOverlayScale = { value -> persistConfig { it.copy(overlayScale = value) } },
            onOverlayOpacity = { value -> persistConfig { it.copy(overlayOpacity = value) } },
            onAudioVolume = { volume ->
                persistConfig { it.copy(audioVolume = volume) }
                activity.setAudioVolume(volume)
            },
            screenFilterMask = screenFilterMask,
            liveResolutionLimit = liveResolutionLimit,
            resolutionApplying = resolutionApplying,
            liveResolution = liveResolution,
            onResolutionMultiplier = { value ->
                if (!resolutionApplying) {
                    resolutionApplying = true
                    overlayScope.launch {
                        try {
                            val outcome = LiveResolutionSwitch(
                                ensurePaused = { activity.setMenuPausedAndAwait(true) },
                                applyToCore = { target ->
                                    applyResolutionAtFrameBoundary(
                                        maxAttempts = 8,
                                        tryApply = { allowMidScene ->
                                            withContext(Dispatchers.Default) { activity.setLiveResolutionMultiplierAtBoundary(target, allowMidScene) }
                                        },
                                        advanceFrame = {
                                            activity.setMenuPausedAndAwait(false)
                                            kotlinx.coroutines.delay(24)
                                            activity.setMenuPausedAndAwait(true)
                                        }
                                    )
                                },
                                persist = { target ->
                                    liveResolution = target
                                    persistConfig { it.copy(resolutionMultiplier = target) }
                                }
                            ).switchTo(LiveGraphicsSettings.displayedResolution(config.resolutionMultiplier, liveResolution, liveResolutionLimit),
                                value, liveResolutionLimit)
                            if (outcome == LiveResolutionSwitch.Outcome.FAILED)
                                Toast.makeText(activity, R.string.emulation_menu_resolution_failed, Toast.LENGTH_SHORT).show()
                        } finally {
                            resolutionApplying = false
                            // the menu may have closed while a frame was let through: its own unpause came before the last pause here
                            withContext(NonCancellable) {
                                activity.setMenuPausedAndAwait(userPaused || menuOpen || controlsEditMode || saveStateBusyLoading ||
                                    saveStateBusySaving || autoSaving || activity.exitInProgress || pendingSaveStateAction != null ||
                                    saveStateFailure != null)
                            }
                        }
                    }
                }
            },
            onScreenFilter = { filter ->
                persistConfig { it.copy(screenFilter = filter) }
                overlayScope.launch(coreSettingsDispatcher) { activity.setLiveScreenFilter(filter) }
            },
            frameGenerationOverride = frameGenerationOverride,
            onFrameGeneration = { mode ->
                frameGenerationOverride = mode
                overlayScope.launch {
                    val value = mode ?: withContext(Dispatchers.IO) { coreConfigRepository.load() }.frameGeneration
                    config = config.copy(frameGeneration = value)
                    val field = setOf(VitaCoreConfig::frameGeneration.name)
                    profileWriter.submit(config, if (mode == null) emptySet() else field, released = if (mode == null) field else emptySet())
                    activity.showFramesMadeBetween(value)
                    withContext(coreSettingsDispatcher) { activity.setLiveFrameGeneration(value) }
                }
            },
            touchThroughOverride = gameTouchThrough,
            onTouchThrough = { enabled -> overlayScope.launch { inputRemapRepository.setGameTouchThrough(gameId, enabled) } },
            onStretchDisplay = { enabled -> persistConfig { it.copy(stretchDisplayArea = enabled) } },
            onFrameLimit = { limit -> persistConfig { it.copy(frameLimit = limit) } },
            frameRate = frameRate.state,
            onFrameRateMode = frameRate::select,
            onShowShaderNotice = { enabled -> persistConfig { it.copy(showCompileShaders = enabled) } },
            onPstvMode = { enabled -> persistConfig { it.copy(pstvMode = enabled) } },
            onGamepadDeadzone = { value -> persistConfig { it.copy(gamepadDeadzone = value) } },
            onGamepadAnalogMultiplier = { value -> persistConfig { it.copy(analogMultiplier = value) } },
            onGamepadTriggerThreshold = { value -> persistConfig { it.copy(gamepadTriggerThreshold = value) } },
            onGamepadButtonProfile = { value -> persistConfig { it.copy(gamepadButtonProfile = value) } },
            onGamepadVibration = { enabled -> persistConfig { it.copy(gamepadVibration = enabled) } },
            onGamepadVibrationStrength = { value -> persistConfig { it.copy(gamepadVibrationStrength = value) } },
            onDeviceVibrationFallback = { enabled -> persistConfig { it.copy(deviceVibrationFallback = enabled) } },
            onGamepadSwapSticks = { enabled -> persistConfig { it.copy(gamepadSwapSticks = enabled) } },
            onGamepadInvertLeftY = { enabled -> persistConfig { it.copy(gamepadInvertLeftY = enabled) } },
            onGamepadInvertRightY = { enabled -> persistConfig { it.copy(gamepadInvertRightY = enabled) } },
            onCheatsMaster = { enabled ->
                overlayScope.launch {
                    cheatSnapshot = withContext(cheatWorkDispatcher) {
                        CheatBridge.setCheatsEnabled(enabled)
                        coreConfigRepository.save(coreConfigRepository.load().copy(enableCheats = enabled))
                        CheatBridge.snapshot(gameId)
                    }
                }
            },
            onCheatToggle = { expectedPack, index, enabled ->
                overlayScope.launch {
                    val result = CheatOperationQueue.mutate(expectedPack,
                        { cheatPackFingerprint(CheatBridge.snapshot(gameId)) }) {
                        val applied = CheatBridge.setCheatEnabled(gameId, index, enabled)
                        val saved = CheatBridge.saveCheats(gameId)
                        CheatBridge.snapshot(gameId) to (applied && saved)
                    }
                    cheatSnapshot = result?.first ?: withContext(cheatWorkDispatcher) { CheatBridge.snapshot(gameId) }
                    if (result != null && !result.second)
                        Toast.makeText(activity, R.string.emulation_cheats_save_failed, Toast.LENGTH_SHORT).show()
                }
            },
            onCheatsGroupToggle = { expectedPack, indices, enabled ->
                overlayScope.launch {
                    val result = CheatOperationQueue.mutate(expectedPack,
                        { cheatPackFingerprint(CheatBridge.snapshot(gameId)) }) {
                        val applied = indices.map { CheatBridge.setCheatEnabled(gameId, it, enabled) }.all { it }
                        val saved = CheatBridge.saveCheats(gameId)
                        CheatBridge.snapshot(gameId) to (applied && saved)
                    }
                    cheatSnapshot = result?.first ?: withContext(cheatWorkDispatcher) { CheatBridge.snapshot(gameId) }
                    if (result != null && !result.second)
                        Toast.makeText(activity, R.string.emulation_cheats_save_failed, Toast.LENGTH_SHORT).show()
                }
            },
            onCheatsImport = { activity.requestCheatImport() },
            onCheatsReload = {
                cheatSnapshot = withContext(cheatWorkDispatcher) { CheatBridge.snapshot(gameId) }
            },
            // One save, load or delete at a time: the buttons keep their look meanwhile, so a second press ends here.
            onSaveStateSlotSelected = { slot -> if (!saveStateBusy) selectedSaveStateSlot = slot },
            onSaveStateSave = { slot ->
                val exists = saveStateSlots.firstOrNull { it.slot == slot }?.exists == true
                if (saveStateBusy) Unit
                else if (exists && confirmSaveStateActions) {
                    pendingSaveStateAction = SaveStateAction.Save(slot, overwrite = true)
                } else {
                    performSaveStateAction(SaveStateAction.Save(slot, overwrite = exists))
                }
            },
            onSaveStateLoad = { slot ->
                val target = saveStateSlots.firstOrNull { it.slot == slot }
                if (!saveStateBusy && target != null && target.exists) {
                    if (confirmSaveStateActions) pendingSaveStateAction = SaveStateAction.Load(slot)
                    else performSaveStateAction(SaveStateAction.Load(slot))
                }
            },
            onSaveStateDelete = { slot -> if (!saveStateBusy) pendingSaveStateAction = SaveStateAction.Delete(slot) },
            onQuickSaveState = { if (!saveStateBusy) requestQuickSave() },
            onQuickLoadState = { if (!saveStateBusy) requestQuickLoad() }
        )

        // Gamepad hotkeys (Settings → Controls) run the same actions as the menu.
        val currentPauseToggle by rememberUpdatedState(menuCallbacks.onPauseToggle)
        LaunchedEffect(activity) {
            HostGamepads.Hotkeys.actions.collect { action ->
                val blocked = activity.exitInProgress || saveStateBusy || waitingForStateFrame ||
                    launchStateLoading.active || nativeImeActive || pendingSaveStateAction != null
                if (blocked) return@collect
                when (action) {
                    ControlPreferences.HOTKEY_QUICK_SAVE -> if (!menuOpen && !controlsEditMode) requestQuickSave()
                    ControlPreferences.HOTKEY_QUICK_LOAD -> if (!menuOpen && !controlsEditMode) requestQuickLoad()
                    ControlPreferences.HOTKEY_PAUSE -> currentPauseToggle()
                    ControlPreferences.HOTKEY_OPEN_GUIDE -> if (!controlsEditMode) guide.open()
                    ControlPreferences.HOTKEY_REAR_TOUCH -> if (!menuOpen && !controlsEditMode) {
                        setTouchModePersisted(if (touchMode == 0) 1 else 0)
                        Toast.makeText(activity, if (touchMode == 0) R.string.rear_touch_off_toast else R.string.rear_touch_on_toast, Toast.LENGTH_SHORT).show()
                    }
                    ControlPreferences.HOTKEY_OPEN_MENU -> if (!controlsEditMode) {
                        menuOpen = !menuOpen
                        menuButtonVisible = true
                    }
                }
            }
        }

        val companionSaveReady = gameId.isNotBlank() && !launchStateLoading.active
        SecondDisplayHost(
            session = secondDisplaySession,
            active = activity.isGameSession && gameId.isNotBlank() && !activity.exitInProgress,
            game = CompanionGame(
                title = gameTitle,
                artwork = gameIconPath,
                paused = effectivePaused,
                timePlayed = stringResource(R.string.play_time_current_session, formatPlayDuration(sessionElapsedMs)),
                slot = selectedSaveStateSlot.takeIf { companionSaveReady },
                slotLabel = when {
                    !companionSaveReady -> null
                    selectedSaveStateSlot == SaveStateRepository.QUICK_SLOT -> stringResource(R.string.emulation_savestate_quick_label)
                    else -> stringResource(R.string.companion_slot_label, selectedSaveStateSlot)
                }
            ),
            actions = CompanionActions(
                pause = menuCallbacks.onPauseToggle,
                openMenu = {
                    menuOpen = !menuOpen
                    menuButtonVisible = true
                },
                exit = menuCallbacks.onExit,
                save = { menuCallbacks.onSaveStateSave(selectedSaveStateSlot) }.takeIf { companionSaveReady },
                load = { menuCallbacks.onSaveStateLoad(selectedSaveStateSlot) }.takeIf {
                    companionSaveReady && saveStateSlots.any { it.slot == selectedSaveStateSlot && it.exists }
                },
                changeSlot = { offset ->
                    val slots = SaveStateRepository.SLOT_ORDER
                    val index = slots.indexOf(selectedSaveStateSlot).coerceAtLeast(0)
                    menuCallbacks.onSaveStateSlotSelected(slots[(index + offset).coerceIn(slots.indices)])
                },
                toggleControls = menuCallbacks.onControlsVisibility,
                controlsVisible = controlsVisible,
                swapScreens = swapScreens
            ),
            input = CompanionInput(
                rightStick = { x, y ->
                    overlayBridge.sendAxis(InputOverlay.ControlId.axis_right_x, (x * Short.MAX_VALUE).roundToInt().coerceIn(-32767, 32767).toShort())
                    overlayBridge.sendAxis(InputOverlay.ControlId.axis_right_y, (y * Short.MAX_VALUE).roundToInt().coerceIn(-32767, 32767).toShort())
                },
                padKey = { key, pressed -> overlayBridge.sendButton(key, pressed) },
                loadSlots = {
                    saveStateSlots.map { slot ->
                        CompanionSaveSlot(
                            slot = slot.slot,
                            modified = if (slot.exists) slot.timestamp else 0L,
                            previewPath = slot.thumbnailPath.takeIf { slot.exists },
                            quick = slot.isQuick
                        )
                    }
                },
                selectSlot = menuCallbacks.onSaveStateSlotSelected,
                save = { menuCallbacks.onSaveStateSave(selectedSaveStateSlot) }.takeIf { companionSaveReady },
                load = { menuCallbacks.onSaveStateLoad(selectedSaveStateSlot) }.takeIf {
                    companionSaveReady && saveStateSlots.any { it.slot == selectedSaveStateSlot && it.exists }
                },
                slotsRevision = saveStateSlots.sumOf { if (it.exists) it.timestamp else 0L } + saveStateSlots.size
            ),
            gamepad = {
                if (controlSkin.loaded) CompositionLocalProvider(
                    androidx.compose.ui.platform.LocalLayoutDirection provides androidx.compose.ui.unit.LayoutDirection.Ltr,
                    com.sbro.emucorev.ui.common.LocalControlSkin provides controlSkin.bitmaps,
                    LocalTouchStickFeel provides touchStickFeel
                ) {
                    OnScreenControls(
                        modifier = Modifier.fillMaxSize(),
                        overlayScale = config.overlayScale,
                        overlayOpacity = 100,
                        showTouchSwitch = config.overlayShowTouchSwitch,
                        touchMode = touchMode,
                        visualStyle = customization.touchControlVisualStyle,
                        pressEffect = customization.touchControlPressEffect,
                        touchHaptics = false,
                        touchHapticsPreset = config.touchHapticsPreset,
                        touchHapticsStrength = config.touchHapticsStrength,
                        editMode = false,
                        savedLayout = controlLayout,
                        onLayoutChange = {},
                        onEditDone = {},
                        onEditReset = {},
                        onBackTouchToggle = { setTouchModePersisted((touchMode + 1) % 3) },
                        onButtonChange = { button, pressed -> overlayBridge.sendButton(button, pressed) },
                        onAxisChange = { axis, value -> overlayBridge.sendAxis(axis, value) }
                    )
                }
            },
            sampleStats = { PerformanceStatsBridge.snapshot() }
        )

        AnimatedVisibility(
            visible = showQuickBar && !activity.exitInProgress && !nativeImeActive && !controlsEditMode && menuButtonVisible &&
                !saveStateBusy && !waitingForStateFrame && pendingSaveStateAction == null,
            enter = fadeIn(tween(AppMotion.millis(MotionKind.GAME_MENU, 180))),
            exit = fadeOut(tween(AppMotion.millis(MotionKind.GAME_MENU, 140))),
            modifier = Modifier.align(Alignment.TopCenter)
        ) {
            EmulationQuickBar(
                paused = effectivePaused,
                quickActionsEnabled = gameId.isNotBlank(),
                onPauseToggle = menuCallbacks.onPauseToggle,
                onQuickSave = menuCallbacks.onQuickSaveState,
                onQuickLoad = menuCallbacks.onQuickLoadState,
                onScreenshot = {
                    overlayScope.launch {
                        val saved = withContext(Dispatchers.IO) { ScreenshotPublisher.capture(activity, activity) }
                        Toast.makeText(
                            activity,
                            if (saved) R.string.emulation_screenshot_saved else R.string.emulation_screenshot_failed,
                            Toast.LENGTH_SHORT
                        ).show()
                    }
                },
                onOpenMenu = {
                    menuOpen = !menuOpen
                    menuButtonVisible = true
                }
            )
        }

        val ownWindowEmpty = OverlayContent(
            menuOpen = menuOpen,
            systemKeyboard = nativeImeActive && !activity.useBuiltInKeyboard,
            builtInKeyboard = nativeImeActive && activity.useBuiltInKeyboard,
            quickBar = showQuickBar && menuButtonVisible,
            controlsEditor = controlsEditMode,
            guide = guide.isOpen,
            question = exitDialogVisible || pendingSaveStateAction != null || saveStateFailure != null,
            busy = activity.exitInProgress || saveStateBusy || autoSaving || waitingForStateFrame || launchStateLoading.active
        ).nothing
        DisposableEffect(activity, ownWindowEmpty) {
            activity.setOverlayEmpty(ownWindowEmpty)
            onDispose { activity.setOverlayEmpty(false) }
        }

        // The game-menu edge handle and its quick-actions dock (EmuCoreX); set up in Settings → Controls.
        SideEffect {
            quickDockTapGuard.open = quickDockOpen
            quickDockTapGuard.onClose = { quickDockOpen = false }
        }
        var quickDockTouchNanos by remember { mutableLongStateOf(0L) }
        val handleAvailable = handleSettings.enabled && touchSettingsShown() && !menuOpen && !controlsEditMode && !activity.exitInProgress &&
            !nativeImeActive && !saveStateBusy && !waitingForStateFrame && !launchStateLoading.active &&
            pendingSaveStateAction == null && saveStateFailure == null && inputResumed
        // The dock closes by itself a few seconds after the last touch, and whenever the menu opens.
        // While the game is paused it stays, so the Resume button is right where the player left it.
        LaunchedEffect(quickDockOpen, quickDockTouchNanos, effectivePaused) {
            if (quickDockOpen && !effectivePaused) {
                kotlinx.coroutines.delay(QUICK_DOCK_AUTO_CLOSE_MILLIS)
                quickDockOpen = false
            }
        }
        LaunchedEffect(handleAvailable) {
            if (!handleAvailable) quickDockOpen = false
        }
        val handleOpen: (HandleTarget) -> Unit = { target ->
            when (target) {
                HandleTarget.MENU -> {
                    quickDockOpen = false
                    menuOpen = true
                    menuButtonVisible = true
                }
                HandleTarget.DOCK -> {
                    quickDockTouchNanos = System.nanoTime()
                    quickDockOpen = !quickDockOpen
                }
            }
        }
        val takeDockScreenshot: () -> Unit = {
            val surface = HostActivity.mSurface
            overlayScope.launch {
                // Let the dock fade first; PixelCopy reads only the game surface, never the overlay.
                motionDelay(MotionKind.GAME_MENU, 160)
                val saved = (surface != null && captureGameScreenshot(activity, surface, gameTitle)) ||
                    withContext(Dispatchers.IO) { ScreenshotPublisher.capture(activity, activity) }
                Toast.makeText(
                    activity,
                    if (saved) R.string.emulation_screenshot_saved else R.string.emulation_screenshot_failed,
                    Toast.LENGTH_SHORT
                ).show()
            }
        }
        val quickDockActions = QuickDockConfig.visible(
            handleSettings.dock,
            menuReachableOtherwise = handleSettings.gestures != ControlPreferences.GAME_MENU_HANDLE_GESTURES_DOCK_ONLY
        ).filter { it != QuickDockActionId.SWAP_SCREENS || swapScreens != null }.map { id ->
            val paused = effectivePaused
            QuickDockAction(
                icon = quickDockIcon(id, paused),
                label = quickDockLabel(id, paused),
                enabled = when (id) {
                    QuickDockActionId.SAVE, QuickDockActionId.LOAD -> gameId.isNotBlank()
                    else -> true
                },
                active = when (id) {
                    QuickDockActionId.PAUSE -> paused
                    QuickDockActionId.CONTROLS -> !controlsVisible
                    QuickDockActionId.SWAP_SCREENS -> secondDisplaySession.requestedDisplayId != null
                    else -> false
                },
                onClick = {
                    when (id) {
                        QuickDockActionId.SAVE -> { quickDockOpen = false; if (!saveStateBusy) requestQuickSave() }
                        QuickDockActionId.LOAD -> { quickDockOpen = false; if (!saveStateBusy) requestQuickLoad() }
                        QuickDockActionId.SCREENSHOT -> { quickDockOpen = false; takeDockScreenshot() }
                        QuickDockActionId.PAUSE -> menuCallbacks.onPauseToggle()
                        QuickDockActionId.CONTROLS -> menuCallbacks.onControlsVisibility()
                        QuickDockActionId.MENU -> handleOpen(HandleTarget.MENU)
                        QuickDockActionId.GUIDE -> { quickDockOpen = false; guide.open() }
                        QuickDockActionId.SWAP_SCREENS -> { quickDockOpen = false; swapScreens?.invoke() }
                    }
                }
            )
        }
        AnimatedVisibility(
            visible = handleAvailable,
            enter = fadeIn(tween(AppMotion.millis(MotionKind.GAME_MENU, 220))),
            exit = fadeOut(tween(AppMotion.millis(MotionKind.GAME_MENU, 140))),
            modifier = Modifier.fillMaxSize()
        ) {
            GameMenuEdgeHandleHost(
                look = GameMenuHandleLook(
                    style = handleSettings.style,
                    sizePercent = handleSettings.sizePercent,
                    opacityPercent = handleSettings.opacityPercent,
                    left = handleSettings.left,
                    skin = gameMenuHandleSkin
                ),
                position = handleSettings.position,
                dimFactor = if (showTouchControls) dimFactor else 1f,
                contentDescription = stringResource(R.string.game_menu_edge_handle_open),
                onInteraction = { lastOverlayTouchNanos.longValue = System.nanoTime() },
                onPositionCommit = { fraction -> controlPreferences.setGameMenuHandlePosition(fraction) },
                onOpen = { handleOpen(gameMenuHandlePullTarget(handleSettings.gestures)) },
                onTap = { handleOpen(gameMenuHandleTapTarget(handleSettings.gestures)) },
                dockVisible = quickDockOpen,
                tapGuard = quickDockTapGuard,
                dock = {
                    GameQuickDock(
                        actions = quickDockActions,
                        onInteraction = {
                            quickDockTouchNanos = System.nanoTime()
                            lastOverlayTouchNanos.longValue = System.nanoTime()
                        }
                    )
                }
            )
        }

        // The menu window stays up until the close animation has played.
        val menuVisibleState = remember { MutableTransitionState(false) }
        menuVisibleState.targetState = menuOpen
        if (menuOpen || menuVisibleState.currentState || !menuVisibleState.isIdle) {
            EmulationMenuWindow(hidden = saveStateBusySaving || autoSaving, registerKeyDispatcher = { toMenu ->
                activity.setOverlayMenuKeyHandler(toMenu?.let { send ->
                    { event: android.view.KeyEvent ->
                        ShoulderButtons.handle(event) || dispatchMenuKey(event, send) { activity.dispatchOverlayBack() }
                    }
                })
            }) {
                Box(Modifier.fillMaxSize()) {
                    // Retain the selected menu tab and pause state while exposing only the game frame during Save.
                    Box(
                        modifier = Modifier
                            .fillMaxSize()
                            .focusProperties { canFocus = false } // only for a finger: the D-pad stays in the menu
                            .clickable(interactionSource = remember { MutableInteractionSource() }, indication = null) {
                                menuOpen = false
                            }
                    )

                    Box(
                        modifier = Modifier
                            .align(if (useSidePanel) Alignment.CenterEnd else Alignment.BottomCenter)
                            // Tablets get a wider top and bottom margin so the panel never looks like it
                            // runs into the screen edge (or lines up with the game's letterbox bars).
                            .padding(
                                start = if (useSidePanel) 0.dp else 16.dp,
                                top = if (LocalConfiguration.current.screenHeightDp >= 600) 28.dp else 16.dp,
                                end = 16.dp,
                                bottom = if (LocalConfiguration.current.screenHeightDp >= 600) 28.dp else 16.dp
                            )
                    ) {
                        AnimatedVisibility(
                            visibleState = menuVisibleState,
                            enter = gameMenuMotion.enterTransition(gameMenuSideIsRight()),
                            exit = gameMenuMotion.exitTransition(gameMenuSideIsRight())
                        ) {
                            CompositionLocalProvider(LocalSecondaryDisplaySession provides secondDisplaySession) {
                                EmulationGameMenu(
                                    gameTitle = gameTitle,
                                    gameId = gameId,
                                    gameIconPath = gameIconPath,
                                    config = config,
                                    cheats = cheatSnapshot,
                                    cheatsAvailable = CHEATS_ENABLED,
                                    saveStates = SaveStateMenuState(
                                        slots = saveStateSlots,
                                        selectedSlot = selectedSaveStateSlot,
                                        busy = saveStateBusy,
                                        busySaving = saveStateBusySaving || autoSaving,
                                        busyLoading = saveStateBusyLoading,
                                        canInteract = !activity.exitInProgress
                                    ),
                                    paused = effectivePaused,
                                    sessionElapsedMs = sessionElapsedMs,
                                    expandHorizontally = useSidePanel,
                                    layoutStyle = customization.gameMenuLayoutStyle,
                                    physicalGamepadConnected = hasPhysicalGamepad,
                                    controlsVisible = controlsVisible,
                                    callbacks = menuCallbacks
                                )
                            }
                        }
                    }
                    if (menuOpen) ConfirmDialogs()
                }
            }
        }

        NativeImeOverlay(activity)

        if (!menuOpen) ConfirmDialogs()

        if (showGamepadMapping && menuOpen) {
            GamepadMappingDialog(
                config = config,
                globalBindings = initialProfile.globalGamepadBindings,
                onChange = { bindings -> persistConfig { it.copy(gamepadBindings = bindings) } },
                inGame = true,
                onDismiss = { showGamepadMapping = false }
            )
        }

        GameGuideHost(guide, gameId, gameTitle)

        if (showKeyboardMouseSettings) {
            KeyboardMouseSettingsDialog(
                settings = keyboardMouseOverride ?: globalKeyboardMouseSettings,
                onSettingsChange = { updated ->
                    keyboardMouseOverride = updated
                    KeyboardMouseManager.setPerGameOverride(updated)
                    if (gameId.isNotBlank()) {
                        keyboardMouseWriter.launch { repository.updateKeyboardMouse(gameId, updated) }
                    }
                },
                onUseGlobal = if (keyboardMouseOverride != null) {
                    {
                        keyboardMouseOverride = null
                        KeyboardMouseManager.setPerGameOverride(null)
                        if (gameId.isNotBlank()) {
                            keyboardMouseWriter.launch { repository.updateKeyboardMouse(gameId, null) }
                        }
                    }
                } else {
                    null
                },
                onDismiss = { showKeyboardMouseSettings = false }
            )
        }

        LaunchStateLoadingOverlay(
            state = if (saveStateBusyLoading || saveStateBusySaving || autoSaving) {
                com.sbro.emucorev.core.vita.LaunchStateLoadingState(active = true)
            } else if (waitingForStateFrame) {
                // the one launch bar goes on through the warm-up of the first frames (no second animation)
                launchStateLoading.copy(active = true)
            } else {
                launchStateLoading
            },
            showProgress = showRoutineStateFeedback,
            indeterminate = saveStateBusyLoading || saveStateBusySaving || autoSaving || (waitingForStateFrame && !launchStateLoading.requested),
            scrimAlpha = if (saveStateBusySaving || autoSaving) 0.35f else 1f,
            vitaAssets = vitaDialogAssets,
            vitaPending = !vitaDialogResolved,
            messageRes = if (saveStateBusySaving || autoSaving) R.string.emulation_savestate_saving
                else R.string.emulation_savestate_startup_loading
        )
    }

    LaunchedEffect(hasPhysicalGamepad) {
        if (!hasPhysicalGamepad) {
            // Reconnects fall back to the persisted preference instead of the override.
            showControlsWithGamepad = false
        }
        if (hasPhysicalGamepad && touchMode != 0) {
            touchMode = 0
            overlayBridge.sendTouchState(0)
        }
    }
}

@SuppressLint("ConfigurationScreenWidthHeight")
@Composable
internal fun OnScreenControls(
    overlayScale: Float,
    overlayOpacity: Int,
    showTouchSwitch: Boolean,
    touchMode: Int,
    visualStyle: TouchControlVisualStyle,
    pressEffect: TouchControlPressEffect,
    touchHaptics: Boolean,
    touchHapticsPreset: Int,
    touchHapticsStrength: Int,
    editMode: Boolean,
    savedLayout: List<TouchControlElement>?,
    onLayoutChange: (List<TouchControlElement>) -> Unit,
    onEditDone: () -> Unit,
    onEditReset: () -> Unit,
    onBackTouchToggle: () -> Unit,
    onButtonChange: (Int, Boolean) -> Unit,
    onAxisChange: (Int, Short) -> Unit,
    modifier: Modifier = Modifier,
    editorProfileRevision: Int = 0,
    titleId: String? = null,
    appName: String? = null,
    /** Which profile the editor changes (all games, one game), shown under its title like in EmuCoreX. */
    editorSubtitle: String? = null
) {
    val context = LocalContext.current
    val hapticView = LocalView.current
    val configuration = LocalConfiguration.current
    val isLandscape = configuration.screenWidthDp > configuration.screenHeightDp
    val cutoutInsets = WindowInsets.displayCutout.asPaddingValues()
    val navInsets = steadyBarsPadding(WindowInsets.navigationBars)
    val topInset = maxOf(
        cutoutInsets.calculateTopPadding(),
        WindowInsets.statusBarsIgnoringVisibility.asPaddingValues().calculateTopPadding(),
    )
    val bottomInset = navInsets.calculateBottomPadding()
    val alpha = overlayOpacity / 100f

    // Positions and touches follow the physical screen whatever the app's language; the editor's tools keep its direction.
    val editorLayoutDirection = LocalLayoutDirection.current
    // Their layout has its own scale and must not move when the interface gets larger or smaller.
    val interfaceDensity = LocalDensity.current
    CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr, LocalDensity provides ownSizeDensity()) {
    BoxWithConstraints(modifier = modifier.fillMaxSize()) {
        if (editMode) {
            Box(Modifier.fillMaxSize().background(Color.Black.copy(alpha = 0.34f)))
        }
        val density = LocalDensity.current
        val canvasWidth = with(density) { maxWidth.toPx() }.coerceAtLeast(1f)
        val canvasHeight = with(density) { maxHeight.toPx() }.coerceAtLeast(1f)
        val safeAreaPadding = with(density) {
            touchLayoutSafeAreaPadding(
                isLandscape = isLandscape,
                density = density.density,
                leftInsetPx = cutoutInsets.calculateLeftPadding(androidx.compose.ui.unit.LayoutDirection.Ltr).inOwnSize().toPx(),
                rightInsetPx = cutoutInsets.calculateRightPadding(androidx.compose.ui.unit.LayoutDirection.Ltr).inOwnSize().toPx(),
                topInsetPx = topInset.inOwnSize().toPx(),
                bottomInsetPx = bottomInset.inOwnSize().toPx()
            )
        }
        val defaultLayout = remember(
            canvasWidth,
            canvasHeight,
            isLandscape,
            overlayScale,
            safeAreaPadding
        ) {
            buildDefaultTouchLayout(
                canvasWidth = canvasWidth,
                canvasHeight = canvasHeight,
                isLandscape = isLandscape,
                overlayScale = overlayScale,
                density = density.density,
                sidePaddingPx = safeAreaPadding.sidePx,
                bottomPaddingPx = safeAreaPadding.bottomPx,
                shoulderTopPaddingPx = safeAreaPadding.shoulderTopPx
            )
        }
        val mergedLayout = remember(defaultLayout, savedLayout, titleId, appName) {
            filterTouchLayoutForTitle(mergeTouchLayout(defaultLayout, savedLayout), titleId, appName)
        }
        var controls by remember(defaultLayout, editorProfileRevision) { mutableStateOf(mergedLayout) }
        var selectedId by remember(editMode, editorProfileRevision) { mutableStateOf<String?>(null) }
        var selectedGroupIds by remember(editMode, editorProfileRevision) { mutableStateOf<Set<String>?>(null) }
        var groupScalePercent by remember(editMode, editorProfileRevision) { mutableIntStateOf(100) }
        var pressedGroupControlIds by remember { mutableStateOf(emptySet<Int>()) }
        var hapticPressedControlIds by remember { mutableStateOf(emptySet<Int>()) }
        LaunchedEffect(mergedLayout, editorProfileRevision) {
            controls = mergedLayout
        }
        val selected = controls.firstOrNull { it.id == selectedId } ?: controls.firstOrNull()
        var showGrid by rememberSaveable(editMode, editorProfileRevision) { mutableStateOf(false) }
        var snapToGrid by rememberSaveable(editMode, editorProfileRevision) { mutableStateOf(false) }
        var comboEditorOpen by remember(editMode, editorProfileRevision) { mutableStateOf(false) }
        var createCombo by remember(editMode, editorProfileRevision) { mutableStateOf(false) }
        val dragResiduals = remember(editorProfileRevision) { mutableMapOf<String, Pair<Float, Float>>() }
        val gridStep = with(density) { 24.dp.toPx() }
        val selectedDescriptor = selected?.actionId?.let(::touchControlDescriptor)
        val defaultSelected = selected?.let { element -> defaultLayout.firstOrNull { it.id == element.actionId } }
        val selectedIsAnalog = selectedDescriptor?.type == TouchControlType.Analog
        val selectedAnalogMode = selected?.analogMode ?: TouchAnalogMode.Stick
        val selectedScalePercent = if (selected != null && defaultSelected != null) {
            val currentSize = maxOf(selected.width * canvasWidth, selected.height * canvasHeight)
            val defaultSize = maxOf(defaultSelected.width * canvasWidth, defaultSelected.height * canvasHeight).coerceAtLeast(1f)
            ((currentSize / defaultSize) * 100f).roundToInt().coerceIn(25, 300)
        } else {
            100
        }
        val selectedWidthPercent = if (selected != null && defaultSelected != null) {
            ((selected.width / defaultSelected.width.coerceAtLeast(0.001f)) * 100f).roundToInt().coerceIn(25, 300)
        } else {
            100
        }
        val selectedHeightPercent = if (selected != null && defaultSelected != null) {
            ((selected.height / defaultSelected.height.coerceAtLeast(0.001f)) * 100f).roundToInt().coerceIn(25, 300)
        } else {
            100
        }

        // Undo / redo of editor changes (a whole drag is one step); see TouchLayoutHistory.
        val layoutHistory = remember(editMode, editorProfileRevision) { TouchLayoutHistory<List<TouchControlElement>>() }
        var historyVersion by remember(editMode, editorProfileRevision) { mutableIntStateOf(0) }

        fun commitLayoutChange(transform: (List<TouchControlElement>) -> List<TouchControlElement>) {
            val before = controls
            val updated = transform(before).map { it.coerceToCanvas() }
            if (updated != before) {
                layoutHistory.record(before)
                historyVersion++
            }
            controls = updated
            onLayoutChange(updated)
        }

        fun applyHistoryState(target: List<TouchControlElement>?) {
            target ?: return
            controls = target
            onLayoutChange(target)
            selectedGroupIds = null
            if (target.none { it.id == selectedId }) selectedId = null
            historyVersion++
        }

        // "My layouts": saved named layouts, applied as one undoable change.
        val savedLayoutRepository = remember(context) { TouchControlLayoutRepository(context) { null } }
        var deleteCustomPending by remember(editMode) { mutableStateOf(false) }
        var savedLayouts by remember(editMode) { mutableStateOf(if (editMode) savedLayoutRepository.savedLayouts() else emptyList()) }

        fun snapDrag(id: String, x: Float, y: Float, delta: Offset): Offset {
            val snapped = snapTouchDrag(dragResiduals, id, x * canvasWidth, y * canvasHeight,
                delta.x to delta.y, gridStep, snapToGrid)
            return Offset(snapped.first, snapped.second)
        }

        fun duplicateSelected() {
            val source = selected ?: return
            if (selectedDescriptor?.type != TouchControlType.Button || controls.count { it.id.startsWith("custom_") } >= 32) return
            val copy = source.copy(id = "custom_" + java.util.UUID.randomUUID(),
                x = source.x + 0.04f, y = source.y + 0.04f).coerceToCanvas()
            commitLayoutChange { it + copy }
            selectedId = copy.id
        }

        fun resizeAroundCenter(element: TouchControlElement, nextWidth: Float, nextHeight: Float): TouchControlElement {
            val centerX = element.x + element.width / 2f
            val centerY = element.y + element.height / 2f
            val safeWidth = nextWidth.coerceIn(0.015f, 0.5f)
            val safeHeight = nextHeight.coerceIn(0.015f, 0.5f)
            return element.copy(
                width = safeWidth,
                height = safeHeight,
                x = (centerX - safeWidth / 2f).coerceIn(0f, 1f - safeWidth),
                y = (centerY - safeHeight / 2f).coerceIn(0f, 1f - safeHeight)
            )
        }

        fun updateSelectedSize(percentDelta: Int) {
            val selectedElement = selected ?: return
            val target = controls.firstOrNull { it.id == selectedElement.id } ?: selectedElement
            val baseline = defaultLayout.firstOrNull { it.id == target.actionId } ?: target
            val currentSize = maxOf(target.width * canvasWidth, target.height * canvasHeight)
            val defaultSize = maxOf(baseline.width * canvasWidth, baseline.height * canvasHeight).coerceAtLeast(1f)
            val currentPercent = ((currentSize / defaultSize) * 100f).roundToInt().coerceIn(25, 300)
            val nextPercent = (currentPercent + percentDelta).coerceIn(35, 250) / 100f
            val nextWidth = (baseline.width * nextPercent).coerceIn(0.015f, 0.5f)
            val nextHeight = (baseline.height * nextPercent).coerceIn(0.015f, 0.5f)
            commitLayoutChange { currentControls ->
                currentControls.replaceElement(resizeAroundCenter(target, nextWidth, nextHeight))
            }
        }

        fun updateSelectedWidth(percentDelta: Int) {
            val selectedElement = selected ?: return
            val target = controls.firstOrNull { it.id == selectedElement.id } ?: selectedElement
            val baseline = defaultLayout.firstOrNull { it.id == target.actionId } ?: target
            val currentPercent = ((target.width / baseline.width.coerceAtLeast(0.001f)) * 100f).roundToInt().coerceIn(25, 300)
            val nextPercent = (currentPercent + percentDelta).coerceIn(50, 300) / 100f
            commitLayoutChange { currentControls ->
                currentControls.replaceElement(resizeAroundCenter(target, baseline.width * nextPercent, target.height))
            }
        }

        fun updateSelectedHeight(percentDelta: Int) {
            val selectedElement = selected ?: return
            val target = controls.firstOrNull { it.id == selectedElement.id } ?: selectedElement
            val baseline = defaultLayout.firstOrNull { it.id == target.actionId } ?: target
            val currentPercent = ((target.height / baseline.height.coerceAtLeast(0.001f)) * 100f).roundToInt().coerceIn(25, 300)
            val nextPercent = (currentPercent + percentDelta).coerceIn(50, 300) / 100f
            commitLayoutChange { currentControls ->
                currentControls.replaceElement(resizeAroundCenter(target, target.width, baseline.height * nextPercent))
            }
        }

        fun updateSelectedOpacity(percentDelta: Int) {
            val selectedElement = selected ?: return
            val target = controls.firstOrNull { it.id == selectedElement.id } ?: selectedElement
            val nextOpacity = (target.opacity + percentDelta)
                .coerceIn(CONTROL_OPACITY_MIN, CONTROL_OPACITY_MAX)
            if (nextOpacity == target.opacity) return
            commitLayoutChange { currentControls ->
                currentControls.replaceElement(target.copy(opacity = nextOpacity))
            }
        }

        fun selectElementControl(id: String) {
            selectedId = id
            selectedGroupIds = null
            groupScalePercent = 100
            dragResiduals.clear()
        }

        fun selectControlGroup(ids: Set<String>) {
            if (selectedGroupIds != ids) {
                groupScalePercent = 100
            }
            selectedId = null
            selectedGroupIds = ids
            dragResiduals.clear()
        }

        fun updateGroupScale(percentDelta: Int) {
            val groupIds = selectedGroupIds ?: return
            val nextPercent = (groupScalePercent + percentDelta)
                .coerceIn(GROUP_SCALE_MIN_PERCENT, GROUP_SCALE_MAX_PERCENT)
            if (nextPercent == groupScalePercent) return
            val members = controls.filter { it.id in groupIds }
            if (members.size != groupIds.size) return
            val factor = nextPercent.toFloat() / groupScalePercent.toFloat()
            commitLayoutChange { currentControls ->
                currentControls.replaceElements(members.scaleGroupAroundCenter(factor))
            }
            groupScalePercent = nextPercent
        }

        fun resetSelectedElementOrGroup() {
            val groupIds = selectedGroupIds
            if (groupIds != null) {
                val defaults = defaultLayout.filter { it.id in groupIds }
                if (defaults.size == groupIds.size) {
                    commitLayoutChange { currentControls -> currentControls.replaceElements(defaults) }
                }
                groupScalePercent = 100
                return
            }
            val currentSelected = selected ?: return
            defaultSelected?.let { baseline ->
                val reset = if (currentSelected.id.startsWith("custom_")) {
                    baseline.copy(id = currentSelected.id, x = 0.45f, y = 0.45f,
                        actionId = currentSelected.actionId, secondaryActionId = currentSelected.secondaryActionId,
                        visible = currentSelected.visible)
                } else baseline
                commitLayoutChange { it.replaceElement(reset) }
            }
        }

        fun toggleSelectedAnalogMode() {
            val selectedElement = selected ?: return
            val target = controls.firstOrNull { it.id == selectedElement.id } ?: selectedElement
            val baseline = defaultLayout.firstOrNull { it.id == target.actionId } ?: target
            val nextMode = if (target.analogMode == TouchAnalogMode.TouchArea) {
                TouchAnalogMode.Stick
            } else {
                TouchAnalogMode.TouchArea
            }
            val resized = if (nextMode == TouchAnalogMode.TouchArea) {
                resizeAroundCenter(
                    element = target,
                    nextWidth = maxOf(target.width, baseline.width * 1.8f),
                    nextHeight = maxOf(target.height, baseline.height * 1.1f)
                )
            } else {
                resizeAroundCenter(target, baseline.width, baseline.height)
            }
            commitLayoutChange { currentControls ->
                currentControls.replaceElement(resized.copy(analogMode = nextMode))
            }
        }

        if (editMode && showGrid) {
            androidx.compose.foundation.Canvas(Modifier.fillMaxSize()) {
                var x = 0f
                while (x <= size.width) {
                    drawLine(Color.White.copy(alpha = 0.16f), Offset(x, 0f), Offset(x, size.height))
                    x += gridStep
                }
                var y = 0f
                while (y <= size.height) {
                    drawLine(Color.White.copy(alpha = 0.16f), Offset(0f, y), Offset(size.width, y))
                    y += gridStep
                }
            }
        }

        if (editMode) {
            touchControlGroups.forEach { group ->
                val groupElements = controls.filter { it.id in group.ids }
                if (groupElements.size == group.ids.size) {
                    TouchControlGroupFrame(
                        group = group,
                        elements = groupElements,
                        canvasWidth = canvasWidth,
                        canvasHeight = canvasHeight,
                        selected = selectedGroupIds == group.ids,
                        onSelected = { selectControlGroup(group.ids) },
                        onDragStart = { selectControlGroup(group.ids) },
                        snapDrag = ::snapDrag,
                        onGroupChange = { updatedElements ->
                            commitLayoutChange { currentControls ->
                                currentControls.replaceElements(updatedElements)
                            }
                        }
                    )
                }
            }
        }

        val activeInputGroups = touchControlGroups.filter { group ->
            group.ids.all { id -> controls.any { it.id == id && it.visible } }
        }
        val groupHandledControlIds = activeInputGroups.flatMap { it.ids }.toSet()
        fun performTouchHaptic(phase: ButtonPhase) {
            if (touchHaptics) {
                AndroidTouchHaptics.playButton(
                    context = context,
                    view = hapticView,
                    strengthPercent = touchHapticsStrength,
                    preset = touchHapticsPreset,
                    phase = phase
                )
            }
        }

        fun dispatchButtonChange(controlId: Int, pressed: Boolean) {
            // Send the press to the core first. Haptics and Compose state are
            // presentation concerns; doing them before this adds their cost
            // straight onto input latency.
            onButtonChange(controlId, pressed)

            val wasPressed = controlId in hapticPressedControlIds
            if (pressed != wasPressed) {
                hapticPressedControlIds = if (pressed) {
                    hapticPressedControlIds + controlId
                } else {
                    hapticPressedControlIds - controlId
                }
                performTouchHaptic(if (pressed) ButtonPhase.PRESS else ButtonPhase.RELEASE)
            }
        }

        val currentDispatch by rememberUpdatedState<(Int, Boolean) -> Unit>(::dispatchButtonChange)
        val actionTracker = remember { TouchActionTracker { action, pressed -> currentDispatch(action, pressed) } }
        DisposableEffect(actionTracker, editMode) {
            onDispose { actionTracker.cancel() }
        }
        fun dispatchControlChange(id: String, pressed: Boolean) {
            if (!pressed) {
                actionTracker.release(id)
                return
            }
            val element = controls.firstOrNull { it.id == id } ?: return
            val actions = listOfNotNull(element.actionId, element.secondaryActionId)
                .mapNotNull { touchControlDescriptor(it)?.controlId }.toSet()
            actionTracker.press(id, actions)
        }

        fun handleGroupButtonChange(id: String, pressed: Boolean) {
            dispatchControlChange(id, pressed)
            val controlId = controls.firstOrNull { it.id == id }?.actionId?.let(::touchControlDescriptor)?.controlId ?: return
            pressedGroupControlIds = if (pressed) {
                pressedGroupControlIds + controlId
            } else {
                pressedGroupControlIds - controlId
            }
        }

        if (!editMode) {
            activeInputGroups.forEach { group ->
                val groupElements = controls.filter { it.id in group.ids && it.visible }
                if (groupElements.size == group.ids.size) {
                    TouchControlGroupInputCapture(
                        groupElements = groupElements,
                        canvasWidth = canvasWidth,
                        canvasHeight = canvasHeight,
                        onButtonChange = ::handleGroupButtonChange
                    )
                }
            }
        }

        controls.forEach { element ->
            val descriptor = touchControlDescriptor(element.actionId) ?: return@forEach
            if (!editMode && (!element.visible || (element.id == TouchControlIds.TOUCH && !showTouchSwitch))) {
                return@forEach
            }
            key(element.id) {
              TouchControlCanvasItem(
                element = element,
                descriptor = descriptor,
                canvasWidth = canvasWidth,
                canvasHeight = canvasHeight,
                alpha = if (editMode && !element.visible) 0.28f else alpha * (element.opacity / 100f),
                selected = editMode && selectedGroupIds == null && selected?.id == element.id,
                editMode = editMode,
                inputHandledByGroup = !editMode && element.id in groupHandledControlIds,
                externallyPressed = descriptor.controlId?.let { it in pressedGroupControlIds } == true,
                touchMode = touchMode,
                visualStyle = visualStyle,
                pressEffect = pressEffect,
                onSelected = { selectElementControl(element.id) },
                snapDrag = ::snapDrag,
                onElementChange = { updated -> commitLayoutChange { currentControls -> currentControls.replaceElement(updated) } },
                onBackTouchToggle = onBackTouchToggle,
                onButtonChange = { _, pressed -> dispatchControlChange(element.id, pressed) },
                onAxisChange = onAxisChange
              )
            }
        }

        CompositionLocalProvider(LocalDensity provides interfaceDensity, LocalLayoutDirection provides editorLayoutDirection) {
        if (editMode && selected != null && selectedDescriptor != null) {
            val groupActive = selectedGroupIds != null
            key(editorProfileRevision) {
                TouchControlEditorChrome(
                subtitle = editorSubtitle,
                selectedLabel = if (groupActive) {
                    if (TouchControlIds.DPAD_UP in selectedGroupIds.orEmpty()) {
                        stringResource(R.string.controls_editor_group_dpad)
                    } else {
                        stringResource(R.string.controls_editor_group_buttons)
                    }
                } else {
                    listOfNotNull(
                        stringResource(selectedDescriptor.labelRes),
                        selected.secondaryActionId?.let(::touchControlDescriptor)?.let { stringResource(it.labelRes) }
                    ).joinToString(" + ")
                },
                selectedVisible = selected.visible,
                selectedScalePercent = selectedScalePercent,
                onReset = onEditReset,
                onVisibilityToggle = {
                    val currentSelected = controls.firstOrNull { it.id == selected.id } ?: selected
                    commitLayoutChange { currentControls ->
                        currentControls.replaceElement(currentSelected.copy(visible = !currentSelected.visible))
                    }
                },
                onSizeDecrease = { updateSelectedSize(-10) },
                onSizeIncrease = { updateSelectedSize(10) },
                selectedOpacityPercent = selected.opacity,
                onOpacityDecrease = { updateSelectedOpacity(-CONTROL_OPACITY_STEP) },
                onOpacityIncrease = { updateSelectedOpacity(CONTROL_OPACITY_STEP) },
                analogMode = if (!groupActive && selectedIsAnalog) selectedAnalogMode else null,
                touchAreaWidthPercent = selectedWidthPercent,
                touchAreaHeightPercent = selectedHeightPercent,
                onAnalogModeToggle = ::toggleSelectedAnalogMode,
                onTouchAreaWidthDecrease = { updateSelectedWidth(-10) },
                onTouchAreaWidthIncrease = { updateSelectedWidth(10) },
                onTouchAreaHeightDecrease = { updateSelectedHeight(-10) },
                onTouchAreaHeightIncrease = { updateSelectedHeight(10) },
                onDone = onEditDone,
                canUndo = historyVersion >= 0 && layoutHistory.canUndo,
                canRedo = historyVersion >= 0 && layoutHistory.canRedo,
                onUndo = { applyHistoryState(layoutHistory.undo(controls)) },
                onRedo = { applyHistoryState(layoutHistory.redo(controls)) },
                savedLayouts = savedLayouts,
                onSaveLayout = { requested ->
                    val name = requested.ifBlank { context.getString(R.string.controls_editor_layout_default_name, savedLayouts.size + 1) }
                    val saved = savedLayoutRepository.saveNamedLayout(name, controls)
                    savedLayouts = savedLayoutRepository.savedLayouts()
                    android.widget.Toast.makeText(
                        context,
                        if (saved) context.getString(R.string.controls_editor_layout_saved)
                        else context.getString(R.string.controls_editor_layouts_full, MAX_SAVED_LAYOUTS),
                        android.widget.Toast.LENGTH_SHORT
                    ).show()
                },
                onApplyLayout = { layout ->
                    commitLayoutChange { filterTouchLayoutForTitle(mergeTouchLayout(defaultLayout, layout.elements), titleId, appName) }
                    selectedId = null
                    selectedGroupIds = null
                    android.widget.Toast.makeText(context, R.string.controls_editor_layout_applied, android.widget.Toast.LENGTH_SHORT).show()
                },
                onDeleteLayout = { layout ->
                    savedLayoutRepository.deleteNamedLayout(layout.id)
                    savedLayouts = savedLayoutRepository.savedLayouts()
                },
                onImportLayout = { layout ->
                    commitLayoutChange { filterTouchLayoutForTitle(mergeTouchLayout(defaultLayout, layout.elements), titleId, appName) }
                    selectedId = null
                    selectedGroupIds = null
                    // Keep the imported layout as a slot too, while there is room for it (like EmuCoreX).
                    if (savedLayouts.size < MAX_SAVED_LAYOUTS) {
                        val importedName = layout.name.ifBlank { context.getString(R.string.controls_editor_layout_default_name, savedLayouts.size + 1) }
                        savedLayoutRepository.saveNamedLayout(importedName, layout.elements)
                        savedLayouts = savedLayoutRepository.savedLayouts()
                    }
                    android.widget.Toast.makeText(context, R.string.controls_editor_layout_applied, android.widget.Toast.LENGTH_SHORT).show()
                },
                exportLayoutDocument = { name -> savedLayoutRepository.encodeLayoutDocument(name, controls) },
                parseLayoutDocument = savedLayoutRepository::decodeLayoutDocument,
                onDeleteRequest = { deleteCustomPending = true },
                showDimensions = !groupActive && (!selectedIsAnalog || selectedAnalogMode == TouchAnalogMode.TouchArea),
                canDuplicate = !groupActive && selectedDescriptor.type == TouchControlType.Button && controls.count { it.id.startsWith("custom_") } < 32,
                canDelete = !groupActive && selected.id.startsWith("custom_"),
                canCombo = !groupActive && selectedDescriptor.type == TouchControlType.Button,
                canCreate = controls.count { it.id.startsWith("custom_") } < 32,
                showGrid = showGrid,
                snapToGrid = snapToGrid,
                onDuplicate = ::duplicateSelected,
                onDelete = {
                    commitLayoutChange { it.filterNot { element -> element.id == selected.id } }
                    selectedId = null
                    selectedGroupIds = null
                },
                onCombo = { createCombo = false; comboEditorOpen = true },
                onCreate = { createCombo = true; comboEditorOpen = true },
                onResetSelected = { resetSelectedElementOrGroup() },
                onGridToggle = { showGrid = !showGrid },
                onSnapToggle = { snapToGrid = !snapToGrid; dragResiduals.clear() },
                groupSelected = groupActive,
                groupScalePercent = groupScalePercent,
                onGroupScaleDecrease = { updateGroupScale(-GROUP_SCALE_STEP_PERCENT) },
                onGroupScaleIncrease = { updateGroupScale(GROUP_SCALE_STEP_PERCENT) },
                modifier = Modifier
                    .align(Alignment.TopCenter)
                    .heightIn(max = maxHeight / InterfaceScale.current * 0.86f)
                )
            }
        }

        if (editMode && deleteCustomPending) {
            val pendingId = selected?.id
            OverlayConfirmDialog(
                title = stringResource(R.string.controls_editor_delete),
                body = selected?.actionId?.let(::touchControlDescriptor)?.let { stringResource(it.labelRes) }.orEmpty(),
                confirmText = stringResource(R.string.controls_editor_delete),
                dismissText = stringResource(android.R.string.cancel),
                onConfirm = {
                    deleteCustomPending = false
                    if (pendingId != null && pendingId.startsWith("custom_")) {
                        commitLayoutChange { it.filterNot { element -> element.id == pendingId } }
                        selectedId = null
                        selectedGroupIds = null
                    }
                },
                onDismiss = { deleteCustomPending = false },
                icon = Icons.Rounded.Delete,
                destructive = true,
                confirmTestTag = "controls_editor_confirm_delete_custom"
            )
        }

        if (editMode && comboEditorOpen) {
            TouchComboEditorDialog(
                actions = listOf(TouchControlIds.DPAD_UP, TouchControlIds.DPAD_DOWN, TouchControlIds.DPAD_LEFT,
                    TouchControlIds.DPAD_RIGHT, TouchControlIds.TRIANGLE, TouchControlIds.CROSS, TouchControlIds.SQUARE,
                    TouchControlIds.CIRCLE, TouchControlIds.L1, TouchControlIds.R1, TouchControlIds.L2, TouchControlIds.R2,
                    TouchControlIds.SELECT, TouchControlIds.START).mapNotNull { id -> touchControlDescriptor(id)?.let { id to stringResource(it.labelRes) } },
                primary = if (createCombo) TouchControlIds.CROSS else selected?.actionId ?: TouchControlIds.CROSS,
                secondary = if (createCombo) TouchControlIds.L1 else selected?.secondaryActionId,
                primaryEditable = createCombo || selected?.id?.startsWith("custom_") == true,
                onDismiss = { comboEditorOpen = false },
                onConfirm = { primary, secondary ->
                    if (createCombo) {
                        val baseline = defaultLayout.first { it.id == primary }
                        val created = baseline.copy(id = "custom_" + java.util.UUID.randomUUID(),
                            x = 0.45f, y = 0.45f, visible = true, secondaryActionId = secondary)
                        commitLayoutChange { it + created }
                        selectedId = created.id
                    } else if (selected != null) {
                        commitLayoutChange { it.replaceElement(selected.copy(actionId = primary, secondaryActionId = secondary)) }
                    }
                    comboEditorOpen = false
                }
            )
        }
        }
    }
    }
}

private enum class TouchControlType {
    Button,
    Analog,
    TouchSwitch
}

private data class TouchControlDescriptor(
    val id: String,
    val labelRes: Int,
    val drawableRes: Int,
    val shape: Shape,
    val type: TouchControlType,
    val controlId: Int? = null,
    val axisX: Int? = null,
    val axisY: Int? = null
)

private data class TouchControlGroup(
    val ids: Set<String>
)

private data class TouchControlGroupBounds(
    val x: Float,
    val y: Float,
    val width: Float,
    val height: Float
)

private val TouchGroupDragCapturePadding = 28.dp

private val touchControlGroups = listOf(
    TouchControlGroup(
        setOf(
            TouchControlIds.DPAD_UP,
            TouchControlIds.DPAD_DOWN,
            TouchControlIds.DPAD_LEFT,
            TouchControlIds.DPAD_RIGHT
        )
    ),
    TouchControlGroup(
        setOf(
            TouchControlIds.TRIANGLE,
            TouchControlIds.CROSS,
            TouchControlIds.SQUARE,
            TouchControlIds.CIRCLE
        )
    )
)

private fun touchControlDescriptor(id: String): TouchControlDescriptor? = when (id) {
    TouchControlIds.L2 -> TouchControlDescriptor(id, R.string.controls_button_l2, R.drawable.ic_controller_l2_button, RoundedCornerShape(10.dp), TouchControlType.Button, InputOverlay.ControlId.l2)
    TouchControlIds.L1 -> TouchControlDescriptor(id, R.string.controls_button_l1, R.drawable.ic_controller_l1_button, RoundedCornerShape(10.dp), TouchControlType.Button, InputOverlay.ControlId.l1)
    TouchControlIds.R2 -> TouchControlDescriptor(id, R.string.controls_button_r2, R.drawable.ic_controller_r2_button, RoundedCornerShape(10.dp), TouchControlType.Button, InputOverlay.ControlId.r2)
    TouchControlIds.R1 -> TouchControlDescriptor(id, R.string.controls_button_r1, R.drawable.ic_controller_r1_button, RoundedCornerShape(10.dp), TouchControlType.Button, InputOverlay.ControlId.r1)
    TouchControlIds.DPAD_UP -> TouchControlDescriptor(id, R.string.controls_button_up, R.drawable.ic_controller_up_button, RoundedCornerShape(8.dp), TouchControlType.Button, InputOverlay.ControlId.dup)
    TouchControlIds.DPAD_DOWN -> TouchControlDescriptor(id, R.string.controls_button_down, R.drawable.ic_controller_down_button, RoundedCornerShape(8.dp), TouchControlType.Button, InputOverlay.ControlId.ddown)
    TouchControlIds.DPAD_LEFT -> TouchControlDescriptor(id, R.string.controls_button_left, R.drawable.ic_controller_left_button, RoundedCornerShape(8.dp), TouchControlType.Button, InputOverlay.ControlId.dleft)
    TouchControlIds.DPAD_RIGHT -> TouchControlDescriptor(id, R.string.controls_button_right, R.drawable.ic_controller_right_button, RoundedCornerShape(8.dp), TouchControlType.Button, InputOverlay.ControlId.dright)
    TouchControlIds.LEFT_STICK -> TouchControlDescriptor(id, R.string.controls_button_left_stick, R.drawable.ic_controller_analog_base, CircleShape, TouchControlType.Analog, axisX = InputOverlay.ControlId.axis_left_x, axisY = InputOverlay.ControlId.axis_left_y)
    TouchControlIds.RIGHT_STICK -> TouchControlDescriptor(id, R.string.controls_button_right_stick, R.drawable.ic_controller_analog_base, CircleShape, TouchControlType.Analog, axisX = InputOverlay.ControlId.axis_right_x, axisY = InputOverlay.ControlId.axis_right_y)
    TouchControlIds.TRIANGLE -> TouchControlDescriptor(id, R.string.controls_button_triangle, R.drawable.ic_controller_triangle_button, CircleShape, TouchControlType.Button, InputOverlay.ControlId.y)
    TouchControlIds.CROSS -> TouchControlDescriptor(id, R.string.controls_button_cross, R.drawable.ic_controller_cross_button, CircleShape, TouchControlType.Button, InputOverlay.ControlId.a)
    TouchControlIds.SQUARE -> TouchControlDescriptor(id, R.string.controls_button_square, R.drawable.ic_controller_square_button, CircleShape, TouchControlType.Button, InputOverlay.ControlId.x)
    TouchControlIds.CIRCLE -> TouchControlDescriptor(id, R.string.controls_button_circle, R.drawable.ic_controller_circle_button, CircleShape, TouchControlType.Button, InputOverlay.ControlId.b)
    TouchControlIds.SELECT -> TouchControlDescriptor(id, R.string.controls_button_select, R.drawable.ic_controller_select_button, RoundedCornerShape(8.dp), TouchControlType.Button, InputOverlay.ControlId.select)
    TouchControlIds.START -> TouchControlDescriptor(id, R.string.controls_button_start, R.drawable.ic_controller_start_button, RoundedCornerShape(8.dp), TouchControlType.Button, InputOverlay.ControlId.start)
    TouchControlIds.TOUCH -> TouchControlDescriptor(id, R.string.controls_button_touch, R.drawable.button_touch_f, RoundedCornerShape(8.dp), TouchControlType.TouchSwitch)
    else -> null
}

@Composable
private fun TouchControlGroupFrame(
    group: TouchControlGroup,
    elements: List<TouchControlElement>,
    canvasWidth: Float,
    canvasHeight: Float,
    selected: Boolean,
    onSelected: () -> Unit,
    onDragStart: () -> Unit,
    snapDrag: (String, Float, Float, Offset) -> Offset,
    onGroupChange: (List<TouchControlElement>) -> Unit
) {
    val density = LocalDensity.current
    val latestElements by rememberUpdatedState(elements)
    val bounds = elements.groupBounds()
    val paddingPx = with(density) { 14.dp.toPx() }
    val paddedX = (bounds.x * canvasWidth - paddingPx).coerceAtLeast(0f)
    val paddedY = (bounds.y * canvasHeight - paddingPx).coerceAtLeast(0f)
    val paddedRight = ((bounds.x + bounds.width) * canvasWidth + paddingPx).coerceAtMost(canvasWidth)
    val paddedBottom = ((bounds.y + bounds.height) * canvasHeight + paddingPx).coerceAtMost(canvasHeight)
    val widthPx = (paddedRight - paddedX).coerceAtLeast(1f)
    val heightPx = (paddedBottom - paddedY).coerceAtLeast(1f)

    Box(
        modifier = Modifier
            .offset { IntOffset(paddedX.roundToInt(), paddedY.roundToInt()) }
            .size(
                width = with(density) { widthPx.toDp() },
                height = with(density) { heightPx.toDp() }
            )
            .clip(RoundedCornerShape(18.dp))
            .background(MaterialTheme.colorScheme.primary.copy(alpha = if (selected) 0.16f else 0.08f))
            .border(
                width = if (selected) 2.dp else 1.dp,
                color = MaterialTheme.colorScheme.primary.copy(alpha = if (selected) 0.75f else 0.42f),
                shape = RoundedCornerShape(18.dp)
            )
            .pointerInput(group.ids, selected) {
                detectTapGestures { onSelected() }
            }
            .pointerInput(group.ids, canvasWidth, canvasHeight) {
                var draggedElements = latestElements
                detectDragGestures(
                    onDragStart = {
                        draggedElements = latestElements
                        onDragStart()
                    }
                ) { change, dragAmount ->
                    change.consume()
                    val bounds = draggedElements.groupBounds()
                    val delta = snapDrag("group:" + group.ids.joinToString(), bounds.x, bounds.y, dragAmount)
                    draggedElements = draggedElements.moveGroupBy(
                        dx = delta.x / canvasWidth,
                        dy = delta.y / canvasHeight
                    )
                    onGroupChange(draggedElements)
                }
            }
    )
}

/** No device of Android: its fingers are never mixed up with those of the screen itself. */
private const val TOUCH_THROUGH_DEVICE = -1000L

@Composable
private fun TouchControlGroupInputCapture(
    groupElements: List<TouchControlElement>,
    canvasWidth: Float,
    canvasHeight: Float,
    onButtonChange: (String, Boolean) -> Unit
) {
    val density = LocalDensity.current
    val currentOnButtonChange by rememberUpdatedState(onButtonChange)
    val buttonTracker = remember(groupElements, canvasWidth, canvasHeight) { TouchButtonTracker() }
    val touchThrough by rememberUpdatedState(LocalTouchThrough.current)
    val bounds = groupElements.groupBounds()
    val paddingPx = with(density) { TouchGroupDragCapturePadding.toPx() }
    val paddedX = (bounds.x * canvasWidth - paddingPx).coerceAtLeast(0f)
    val paddedY = (bounds.y * canvasHeight - paddingPx).coerceAtLeast(0f)
    val paddedRight = ((bounds.x + bounds.width) * canvasWidth + paddingPx).coerceAtMost(canvasWidth)
    val paddedBottom = ((bounds.y + bounds.height) * canvasHeight + paddingPx).coerceAtMost(canvasHeight)
    val widthPx = (paddedRight - paddedX).coerceAtLeast(1f)
    val heightPx = (paddedBottom - paddedY).coerceAtLeast(1f)

    fun releasePointer(pointerId: Int) {
        buttonTracker.release(pointerId) { index, pressed -> currentOnButtonChange(groupElements[index].id, pressed) }
    }

    fun releaseAll() {
        buttonTracker.cancel { index, pressed -> currentOnButtonChange(groupElements[index].id, pressed) }
    }

    fun controlAt(localX: Float, localY: Float): Int? {
        val absoluteX = paddedX + localX
        val absoluteY = paddedY + localY
        return groupElements.indices.firstOrNull { index ->
            val element = groupElements[index]
            val left = element.x * canvasWidth
            val top = element.y * canvasHeight
            val right = left + element.width * canvasWidth
            val bottom = top + element.height * canvasHeight
            absoluteX in left..right && absoluteY in top..bottom
        }
    }

    fun updatePointer(event: MotionEvent, pointerIndex: Int) {
        val pointerId = event.getPointerId(pointerIndex)
        val nextControl = controlAt(event.getX(pointerIndex), event.getY(pointerIndex))
        buttonTracker.update(pointerId, nextControl) { index, pressed -> currentOnButtonChange(groupElements[index].id, pressed) }
    }

    DisposableEffect(buttonTracker) {
        onDispose { releaseAll() }
    }

    Box(
        modifier = Modifier
            .offset { IntOffset(paddedX.roundToInt(), paddedY.roundToInt()) }
            .size(
                width = with(density) { widthPx.toDp() },
                height = with(density) { heightPx.toDp() }
            )
            .pointerInteropFilter { event ->
                touchThrough?.onEvent(event, paddedX, paddedY, canvasWidth, canvasHeight, widthPx, heightPx)
                when (event.actionMasked) {
                    MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                        updatePointer(event, event.actionIndex)
                        true
                    }

                    MotionEvent.ACTION_MOVE -> {
                        for (index in 0 until event.pointerCount) {
                            updatePointer(event, index)
                        }
                        true
                    }

                    MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                        releasePointer(event.getPointerId(event.actionIndex))
                        true
                    }

                    MotionEvent.ACTION_CANCEL -> {
                        releaseAll()
                        true
                    }

                    else -> true
                }
            }
    )
}

@Composable
private fun TouchControlCanvasItem(
    element: TouchControlElement,
    descriptor: TouchControlDescriptor,
    canvasWidth: Float,
    canvasHeight: Float,
    alpha: Float,
    selected: Boolean,
    editMode: Boolean,
    inputHandledByGroup: Boolean,
    externallyPressed: Boolean,
    touchMode: Int,
    visualStyle: TouchControlVisualStyle,
    pressEffect: TouchControlPressEffect,
    onSelected: () -> Unit,
    snapDrag: (String, Float, Float, Offset) -> Offset,
    onElementChange: (TouchControlElement) -> Unit,
    onBackTouchToggle: () -> Unit,
    onButtonChange: (Int, Boolean) -> Unit,
    onAxisChange: (Int, Short) -> Unit
) {
    val density = LocalDensity.current
    val latestElement by rememberUpdatedState(element)
    val currentOnButtonChange by rememberUpdatedState(onButtonChange)
    val xPx = element.x * canvasWidth
    val yPx = element.y * canvasHeight
    val widthPx = element.width * canvasWidth
    val heightPx = element.height * canvasHeight
    var pressed by remember(element.id, editMode) { mutableStateOf(false) }
    val pointerOwner = remember(element.id, editMode) { TouchPointerOwner() }
    val touchThrough by rememberUpdatedState(LocalTouchThrough.current)
    val itemShape = if (descriptor.type == TouchControlType.Analog && element.analogMode == TouchAnalogMode.TouchArea) {
        RoundedCornerShape(18.dp)
    } else {
        descriptor.shape
    }
    val sizeModifier = Modifier
        .offset { IntOffset(xPx.roundToInt(), yPx.roundToInt()) }
        .size(width = with(density) { widthPx.toDp() }, height = with(density) { heightPx.toDp() })

    DisposableEffect(element.id, editMode, inputHandledByGroup, descriptor.type, descriptor.controlId) {
        onDispose {
            if (pointerOwner.cancel() && descriptor.type == TouchControlType.Button) {
                descriptor.controlId?.let { currentOnButtonChange(it, false) }
            }
        }
    }

    val inputModifier = if (editMode) {
        Modifier
            .clickable(
                interactionSource = remember { MutableInteractionSource() },
                indication = null,
                onClick = onSelected
            )
            .pointerInput(element.id, canvasWidth, canvasHeight) {
                var draggedElement = latestElement
                detectDragGestures(
                    onDragStart = {
                        draggedElement = latestElement
                        onSelected()
                    }
                ) { change, dragAmount ->
                    change.consume()
                    val delta = snapDrag(element.id, draggedElement.x, draggedElement.y, dragAmount)
                    draggedElement = draggedElement.copy(
                        x = (draggedElement.x + delta.x / canvasWidth).coerceIn(0f, 1f - draggedElement.width),
                        y = (draggedElement.y + delta.y / canvasHeight).coerceIn(0f, 1f - draggedElement.height)
                    )
                    onElementChange(draggedElement)
                }
            }
            .border(
                width = if (selected) 2.dp else 1.dp,
                color = if (selected) MaterialTheme.colorScheme.primary else Color.White.copy(alpha = 0.34f),
                shape = itemShape
            )
    } else if (inputHandledByGroup) {
        Modifier
    } else {
        when (descriptor.type) {
            TouchControlType.Button -> Modifier.pointerInteropFilter { event ->
                val controlId = descriptor.controlId ?: return@pointerInteropFilter false
                touchThrough?.onEvent(event, xPx, yPx, canvasWidth, canvasHeight, widthPx, heightPx)
                when (event.actionMasked) {
                    MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                        val pointerId = event.getPointerId(event.actionIndex)
                        if (pointerOwner.acquire(pointerId) && !pressed) {
                            pressed = true
                            currentOnButtonChange(controlId, true)
                        }
                        true
                    }

                    MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                        val pointerId = event.getPointerId(event.actionIndex)
                        if (pointerOwner.release(pointerId) && pressed) {
                            pressed = false
                            currentOnButtonChange(controlId, false)
                        }
                        true
                    }

                    MotionEvent.ACTION_CANCEL -> {
                        if (pointerOwner.cancel() && pressed) {
                            pressed = false
                            currentOnButtonChange(controlId, false)
                        }
                        true
                    }

                    else -> true
                }
            }

            TouchControlType.TouchSwitch -> Modifier.pointerInteropFilter { event ->
                when (event.actionMasked) {
                    MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                        val pointerId = event.getPointerId(event.actionIndex)
                        if (pointerOwner.acquire(pointerId)) {
                            pressed = true
                        }
                        true
                    }

                    MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                        val pointerId = event.getPointerId(event.actionIndex)
                        if (pointerOwner.release(pointerId)) {
                            pressed = false
                            onBackTouchToggle()
                        }
                        true
                    }

                    MotionEvent.ACTION_CANCEL -> {
                        if (pointerOwner.cancel()) {
                            pressed = false
                        }
                        true
                    }

                    else -> true
                }
            }

            TouchControlType.Analog -> Modifier
        }
    }

    Box(modifier = sizeModifier.testTag("touch_control_${element.id}").then(inputModifier), contentAlignment = Alignment.Center) {
        when (descriptor.type) {
            TouchControlType.Analog -> {
                if (editMode) {
                    if (element.analogMode == TouchAnalogMode.TouchArea) {
                        StaticAnalogTouchArea(alpha = alpha, visualStyle = visualStyle)
                    } else {
                        StaticAnalogStick(alpha = alpha, visualStyle = visualStyle)
                    }
                } else if (element.analogMode == TouchAnalogMode.TouchArea) {
                    AnalogTouchArea(
                        alpha = alpha,
                        visualStyle = visualStyle,
                        pressEffect = pressEffect,
                        onAxisChange = { x, y ->
                            descriptor.axisX?.let { onAxisChange(it, x) }
                            descriptor.axisY?.let { onAxisChange(it, y) }
                        }
                    )
                } else {
                    val stickFeel = LocalTouchStickFeel.current
                    AnalogStick(
                        analogSize = with(density) { minOf(widthPx, heightPx).toDp() },
                        feel = stickFeel,
                        floating = if (descriptor.axisX == InputOverlay.ControlId.axis_right_x) {
                            stickFeel.floatingRight
                        } else {
                            stickFeel.floatingLeft
                        },
                        alpha = alpha,
                        visualStyle = visualStyle,
                        pressEffect = pressEffect,
                        onAxisChange = { x, y ->
                            descriptor.axisX?.let { onAxisChange(it, x) }
                            descriptor.axisY?.let { onAxisChange(it, y) }
                        }
                    )
                }
            }

            TouchControlType.Button,
            TouchControlType.TouchSwitch -> {
                AssetButton(
                    drawableRes = if (descriptor.type == TouchControlType.TouchSwitch && touchMode == 1) {
                        R.drawable.button_touch_b
                    } else {
                        descriptor.drawableRes
                    },
                    width = with(density) { widthPx.toDp() },
                    height = with(density) { heightPx.toDp() },
                    alpha = alpha,
                    shape = descriptor.shape,
                    pressed = !editMode && (pressed || externallyPressed),
                    visualStyle = visualStyle,
                    pressEffect = pressEffect
                )
                element.secondaryActionId?.let(::touchControlDescriptor)?.let { secondary ->
                    Text(
                        text = "+ " + stringResource(secondary.labelRes),
                        color = Color.White,
                        style = MaterialTheme.typography.labelSmall,
                        modifier = Modifier.align(Alignment.BottomCenter)
                            .background(Color.Black.copy(alpha = 0.72f), RoundedCornerShape(4.dp))
                            .padding(horizontal = 3.dp)
                    )
                }
                if (descriptor.type == TouchControlType.TouchSwitch && touchMode == 2) {
                    Text(
                        text = "F+B",
                        color = Color.White.copy(alpha = alpha),
                        style = MaterialTheme.typography.labelSmall,
                        modifier = Modifier
                            .align(Alignment.BottomCenter)
                            .background(Color.Black.copy(alpha = 0.75f), RoundedCornerShape(4.dp))
                            .padding(horizontal = 3.dp)
                    )
                }
            }
        }
    }
}

@Composable
private fun StaticAnalogTouchArea(alpha: Float, visualStyle: TouchControlVisualStyle) {
    val palette = touchVisualPalette(visualStyle)
    Box(
        modifier = Modifier
            .fillMaxSize()
            .graphicsLayer(alpha = alpha)
            .background(palette.fill, RoundedCornerShape(18.dp))
            .border(palette.borderWidth, palette.accent.copy(alpha = 0.70f), RoundedCornerShape(18.dp)),
        contentAlignment = Alignment.Center
    ) {
        Text(
            text = stringResource(R.string.emulation_controls_editor_touch_area_mode),
            style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.Bold),
            color = palette.accent
        )
    }
}

@Composable
private fun StaticAnalogStick(alpha: Float, visualStyle: TouchControlVisualStyle) {
    // The same drawing as in the game, the applied Hub skin included.
    BoxWithConstraints(modifier = Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
        VectorAnalogStick(analogSize = minOf(maxWidth, maxHeight), alpha = alpha, interactive = false, visualStyle = visualStyle)
    }
}

internal fun mergeTouchLayout(
    defaults: List<TouchControlElement>,
    saved: List<TouchControlElement>?
): List<TouchControlElement> {
    val savedById = saved.orEmpty().associateBy { it.id }
    val standard = defaults.map { default ->
        val element = savedById[default.id]
        val descriptor = element?.actionId?.let(::touchControlDescriptor)
        if (element != null && descriptor?.type == touchControlDescriptor(default.id)?.type)
            element.coerceToCanvas()
        else default
    }
    val custom = saved.orEmpty().filter {
        it.id.startsWith("custom_") && touchControlDescriptor(it.actionId)?.type == TouchControlType.Button
    }.distinctBy { it.id }.take(32).map { it.coerceToCanvas() }
    return standard + custom
}

private fun List<TouchControlElement>.replaceElement(updated: TouchControlElement): List<TouchControlElement> {
    return map { element -> if (element.id == updated.id) updated.coerceToCanvas() else element }
}

private fun List<TouchControlElement>.replaceElements(updated: List<TouchControlElement>): List<TouchControlElement> {
    val updatedById = updated.associateBy { it.id }
    return map { element -> updatedById[element.id]?.coerceToCanvas() ?: element }
}

private fun List<TouchControlElement>.groupBounds(): TouchControlGroupBounds {
    val left = minOf { it.x }
    val top = minOf { it.y }
    val right = maxOf { it.x + it.width }
    val bottom = maxOf { it.y + it.height }
    return TouchControlGroupBounds(
        x = left,
        y = top,
        width = right - left,
        height = bottom - top
    )
}

private fun List<TouchControlElement>.moveGroupBy(dx: Float, dy: Float): List<TouchControlElement> {
    if (isEmpty()) return this
    val bounds = groupBounds()
    val clampedDx = dx.coerceIn(-bounds.x, 1f - (bounds.x + bounds.width))
    val clampedDy = dy.coerceIn(-bounds.y, 1f - (bounds.y + bounds.height))
    if (clampedDx == 0f && clampedDy == 0f) return this
    return map { element ->
        element.copy(
            x = element.x + clampedDx,
            y = element.y + clampedDy
        ).coerceToCanvas()
    }
}

private fun TouchControlElement.coerceToCanvas(): TouchControlElement {
    return normalized()
}

@Composable
private fun AssetButton(
    drawableRes: Int,
    width: Dp,
    height: Dp,
    alpha: Float,
    shape: Shape,
    pressed: Boolean,
    visualStyle: TouchControlVisualStyle,
    pressEffect: TouchControlPressEffect,
    modifier: Modifier = Modifier,
    rotation: Float = 0f
) {
    val effectiveVisualStyle = if (
        drawableRes == R.drawable.button_touch_f ||
        drawableRes == R.drawable.button_touch_b
    ) {
        TouchControlVisualStyle.CLASSIC
    } else {
        visualStyle
    }
    VectorOverlayButton(
        drawableRes = drawableRes,
        width = width,
        height = height,
        modifier = modifier.graphicsLayer(rotationZ = rotation),
        shape = shape,
        alpha = alpha,
        pressed = pressed,
        interactive = false,
        visualStyle = effectiveVisualStyle,
        pressEffect = pressEffect
    )
}

@Composable
private fun AnalogTouchArea(
    alpha: Float,
    visualStyle: TouchControlVisualStyle,
    pressEffect: TouchControlPressEffect,
    onAxisChange: (Short, Short) -> Unit,
    modifier: Modifier = Modifier
) {
    val currentOnAxisChange by rememberUpdatedState(onAxisChange)
    var sizePx by remember { mutableStateOf(androidx.compose.ui.geometry.Size.Zero) }
    var startOffset by remember { mutableStateOf(Offset.Zero) }
    var pressed by remember { mutableStateOf(false) }
    var lastX by remember { mutableIntStateOf(0) }
    var lastY by remember { mutableIntStateOf(0) }
    var activePointerId by remember { mutableIntStateOf(MotionEvent.INVALID_POINTER_ID) }

    fun sendAxis(x: Float, y: Float) {
        val quantizedX = (x * Short.MAX_VALUE).roundToInt().coerceIn(Short.MIN_VALUE.toInt(), Short.MAX_VALUE.toInt())
        val quantizedY = (y * Short.MAX_VALUE).roundToInt().coerceIn(Short.MIN_VALUE.toInt(), Short.MAX_VALUE.toInt())
        if (quantizedX == lastX && quantizedY == lastY) return
        lastX = quantizedX
        lastY = quantizedY
        currentOnAxisChange(quantizedX.toShort(), quantizedY.toShort())
    }

    fun resetArea() {
        pressed = false
        activePointerId = MotionEvent.INVALID_POINTER_ID
        sendAxis(0f, 0f)
    }

    fun updateArea(position: Offset) {
        if (sizePx.width == 0f || sizePx.height == 0f) return
        val maxDistance = (minOf(sizePx.width, sizePx.height) * 0.38f).coerceAtLeast(1f)
        val raw = position - startOffset
        val distance = raw.getDistance()
        val clamped = if (distance > maxDistance && distance > 0f) raw * (maxDistance / distance) else raw
        val nx = (clamped.x / maxDistance).coerceIn(-1f, 1f).let { if (abs(it) < 0.08f) 0f else it }
        val ny = (clamped.y / maxDistance).coerceIn(-1f, 1f).let { if (abs(it) < 0.08f) 0f else it }
        sendAxis(nx, ny)
    }

    DisposableEffect(Unit) {
        onDispose {
            if (lastX != 0 || lastY != 0) {
                currentOnAxisChange(0.toShort(), 0.toShort())
            }
        }
    }

    Box(
        modifier = modifier
            .fillMaxSize()
            .onSizeChanged { sizePx = androidx.compose.ui.geometry.Size(it.width.toFloat(), it.height.toFloat()) }
            .pointerInteropFilter { event ->
                when (event.actionMasked) {
                    MotionEvent.ACTION_DOWN,
                    MotionEvent.ACTION_POINTER_DOWN -> {
                        if (activePointerId == MotionEvent.INVALID_POINTER_ID) {
                            val index = event.actionIndex
                            activePointerId = event.getPointerId(index)
                            pressed = true
                            startOffset = Offset(event.getX(index), event.getY(index))
                            sendAxis(0f, 0f)
                        }
                        true
                    }
                    MotionEvent.ACTION_MOVE -> {
                        val index = event.findPointerIndex(activePointerId)
                        if (index >= 0) {
                            updateArea(Offset(event.getX(index), event.getY(index)))
                        }
                        true
                    }
                    MotionEvent.ACTION_UP,
                    MotionEvent.ACTION_POINTER_UP -> {
                        if (event.getPointerId(event.actionIndex) == activePointerId) resetArea()
                        true
                    }
                    MotionEvent.ACTION_CANCEL -> {
                        resetArea()
                        true
                    }
                    else -> true
                }
            }
    ) {
        TouchControlVisualLayer(
            alpha = alpha,
            pressed = pressed,
            visualStyle = visualStyle,
            pressEffect = pressEffect,
            shape = RoundedCornerShape(18.dp),
            modifier = Modifier.fillMaxSize()
        )
    }
}

@Composable
private fun AnalogStick(
    analogSize: Dp,
    feel: TouchStickFeel,
    floating: Boolean,
    alpha: Float,
    visualStyle: TouchControlVisualStyle,
    pressEffect: TouchControlPressEffect,
    onAxisChange: (Short, Short) -> Unit,
    modifier: Modifier = Modifier
) {
    val currentOnAxisChange by rememberUpdatedState(onAxisChange)
    var sizePx by remember { mutableStateOf(androidx.compose.ui.geometry.Size.Zero) }
    var thumbOffset by remember { mutableStateOf(Offset.Zero) }
    var pressed by remember { mutableStateOf(false) }
    var lastX by remember { mutableIntStateOf(0) }
    var lastY by remember { mutableIntStateOf(0) }
    var activePointerId by remember { mutableIntStateOf(MotionEvent.INVALID_POINTER_ID) }
    // Floating stick: the base centres where the finger lands (Settings → Controls → stick feel).
    var floatingCenter by remember { mutableStateOf<Offset?>(null) }
    val currentFeel by rememberUpdatedState(feel)
    val currentFloating by rememberUpdatedState(floating)

    fun sendAxis(x: Float, y: Float) {
        val quantizedX = (x * Short.MAX_VALUE).roundToInt().coerceIn(Short.MIN_VALUE.toInt(), Short.MAX_VALUE.toInt())
        val quantizedY = (y * Short.MAX_VALUE).roundToInt().coerceIn(Short.MIN_VALUE.toInt(), Short.MAX_VALUE.toInt())
        if (quantizedX == lastX && quantizedY == lastY) return
        lastX = quantizedX
        lastY = quantizedY
        currentOnAxisChange(quantizedX.toShort(), quantizedY.toShort())
    }

    fun resetStick() {
        pressed = false
        activePointerId = MotionEvent.INVALID_POINTER_ID
        thumbOffset = Offset.Zero
        floatingCenter = null
        sendAxis(0f, 0f)
    }

    fun updateStick(position: Offset) {
        if (sizePx.width == 0f || sizePx.height == 0f) return
        val center = floatingCenter ?: Offset(sizePx.width / 2f, sizePx.height / 2f)
        val maxDistance = minOf(sizePx.width, sizePx.height) * 0.48f
        val raw = position - center
        val distance = raw.getDistance()
        val clamped = if (distance > maxDistance && distance > 0f) raw * (maxDistance / distance) else raw
        thumbOffset = clamped
        val stickFeel = currentFeel
        val deadZone = stickFeel.deadzone
        val nx = (clamped.x / maxDistance).coerceIn(-1f, 1f).let { if (abs(it) < deadZone) 0f else it }
        val ny = (clamped.y / maxDistance).coerceIn(-1f, 1f).let { if (abs(it) < deadZone) 0f else it }
        if (stickFeel.isIdentity) {
            sendAxis(nx, ny)
        } else {
            val (sx, sy) = stickFeel.shape(nx, ny)
            sendAxis(sx, sy)
        }
    }

    DisposableEffect(Unit) {
        onDispose {
            if (lastX != 0 || lastY != 0) {
                currentOnAxisChange(0.toShort(), 0.toShort())
            }
        }
    }

    Box(
        modifier = modifier
            .size(analogSize)
            .onSizeChanged { sizePx = androidx.compose.ui.geometry.Size(it.width.toFloat(), it.height.toFloat()) }
            .pointerInteropFilter { event ->
                when (event.actionMasked) {
                    MotionEvent.ACTION_DOWN,
                    MotionEvent.ACTION_POINTER_DOWN -> {
                        if (activePointerId == MotionEvent.INVALID_POINTER_ID) {
                            val index = event.actionIndex
                            activePointerId = event.getPointerId(index)
                            pressed = true
                            val down = Offset(event.getX(index), event.getY(index))
                            if (currentFloating) floatingCenter = down
                            updateStick(down)
                        }
                        true
                    }
                    MotionEvent.ACTION_MOVE -> {
                        val index = event.findPointerIndex(activePointerId)
                        if (index >= 0) {
                            updateStick(Offset(event.getX(index), event.getY(index)))
                        }
                        true
                    }
                    MotionEvent.ACTION_UP,
                    MotionEvent.ACTION_POINTER_UP -> {
                        if (event.getPointerId(event.actionIndex) == activePointerId) resetStick()
                        true
                    }
                    MotionEvent.ACTION_CANCEL -> {
                        resetStick()
                        true
                    }
                    else -> true
                }
            },
        contentAlignment = Alignment.Center
    ) {
        val maxDistance = minOf(sizePx.width, sizePx.height) * 0.48f
        // The layer moves only the drawing to the floating centre, never the touch coordinates.
        Box(
            modifier = Modifier.graphicsLayer {
                val origin = floatingCenter
                translationX = if (origin != null) origin.x - sizePx.width / 2f else 0f
                translationY = if (origin != null) origin.y - sizePx.height / 2f else 0f
            },
            contentAlignment = Alignment.Center
        ) {
        VectorAnalogStick(
            analogSize = analogSize,
            analogWidth = analogSize,
            analogHeight = analogSize,
            alpha = alpha,
            visualThumb = {
                if (maxDistance > 0f) {
                    Offset(
                        (thumbOffset.x / maxDistance).coerceIn(-1f, 1f),
                        (thumbOffset.y / maxDistance).coerceIn(-1f, 1f)
                    )
                } else {
                    Offset.Zero
                }
            },
            interactive = false,
            visualStyle = visualStyle,
            pressEffect = pressEffect,
            pressed = pressed
        )
        }
    }
}

private data class TouchVisualPalette(
    val accent: Color,
    val fill: Color,
    val borderWidth: Dp,
    val colorFilter: ColorFilter?
)

@Composable
private fun touchVisualPalette(style: TouchControlVisualStyle): TouchVisualPalette = when (style) {
    TouchControlVisualStyle.CLASSIC -> TouchVisualPalette(
        accent = Color.White,
        fill = Color.Transparent,
        borderWidth = 0.dp,
        colorFilter = null
    )
    TouchControlVisualStyle.LEGACY -> TouchVisualPalette(
        accent = Color.White,
        fill = Color.White.copy(alpha = 0.09f),
        borderWidth = 1.dp,
        colorFilter = ColorFilter.tint(Color.White.copy(alpha = 0.94f))
    )
    TouchControlVisualStyle.MODERN -> TouchVisualPalette(
        accent = MaterialTheme.colorScheme.primary,
        fill = MaterialTheme.colorScheme.primary.copy(alpha = 0.16f),
        borderWidth = 2.dp,
        colorFilter = ColorFilter.tint(MaterialTheme.colorScheme.primary)
    )
    TouchControlVisualStyle.ARCADE -> TouchVisualPalette(
        accent = Color(0xFFFFD166),
        fill = Color(0xFF24466A).copy(alpha = 0.72f),
        borderWidth = 2.dp,
        colorFilter = ColorFilter.tint(Color(0xFFFFD166))
    )
    TouchControlVisualStyle.MINIMAL -> TouchVisualPalette(
        accent = Color.White.copy(alpha = 0.74f),
        fill = Color.Transparent,
        borderWidth = 1.dp,
        colorFilter = ColorFilter.tint(Color.White.copy(alpha = 0.74f))
    )
}

@Composable
private fun TouchControlVisualLayer(
    alpha: Float,
    pressed: Boolean,
    visualStyle: TouchControlVisualStyle,
    pressEffect: TouchControlPressEffect,
    shape: Shape,
    modifier: Modifier = Modifier
) {
    val palette = touchVisualPalette(visualStyle)
    Box(
        modifier = modifier
            .graphicsLayer(alpha = alpha)
            .background(
                if (pressed && pressEffect == TouchControlPressEffect.GLOW) {
                    palette.accent.copy(alpha = 0.30f)
                } else {
                    palette.fill
                },
                shape
            )
            .border(
                if (pressed && pressEffect == TouchControlPressEffect.GLOW) 3.dp else palette.borderWidth,
                palette.accent.copy(
                    alpha = if (pressed && pressEffect == TouchControlPressEffect.GLOW) 0.95f else 0.66f
                ),
                shape
            )
    )
}

/** The quick-actions dock closes this long after its last touch while the game runs. */
private const val QUICK_DOCK_AUTO_CLOSE_MILLIS = 5_000L
