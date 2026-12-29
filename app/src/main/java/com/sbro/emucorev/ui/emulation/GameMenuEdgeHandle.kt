// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import com.sbro.emucorev.core.runDecorationClock
import com.sbro.emucorev.core.motionSpring
import com.sbro.emucorev.core.MotionKind
import com.sbro.emucorev.core.AppMotion
import androidx.compose.ui.layout.positionInWindow
import androidx.compose.ui.layout.boundsInWindow
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.input.pointer.changedToDownIgnoreConsumed
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.geometry.Rect
import androidx.compose.runtime.Stable
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.Spring
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.scaleOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.systemGestureExclusion
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.AbsoluteAlignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.graphics.TransformOrigin
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.layout.layout
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.data.ControlPreferences
import kotlin.math.abs
import kotlin.math.roundToInt

/** How the game-menu edge handle looks; see the GAME_MENU_HANDLE_* constants in [ControlPreferences]. */
internal data class GameMenuHandleLook(
    val style: Int = ControlPreferences.GAME_MENU_HANDLE_STYLE_PILL,
    val sizePercent: Int = ControlPreferences.DEFAULT_GAME_MENU_HANDLE_SIZE,
    val opacityPercent: Int = ControlPreferences.DEFAULT_GAME_MENU_HANDLE_OPACITY,
    val left: Boolean = false,
    /** A Store skin drawn instead of [style]; null = the built-in style. */
    val skin: GameMenuHandleSkin? = null
) {
    val scale: Float get() = sizePercent / 100f
    val opacity: Float get() = opacityPercent / 100f
}

/** Distance the handle has to be pulled inwards before releasing opens the game menu. */
internal val GameMenuHandleOpenDistance = 36.dp

/** True when a pull of [pulledPx] (inwards, in pixels) should open the menu on release. */
internal fun gameMenuHandleShouldOpen(pulledPx: Float, openDistancePx: Float): Boolean =
    openDistancePx > 0f && pulledPx >= openDistancePx

/**
 * Converts the handle's centre after a vertical drag into a 0..1 screen fraction, keeping the whole
 * touch area on screen.
 */
internal fun gameMenuHandlePositionAfterDrag(
    startFraction: Float,
    dragPx: Float,
    containerPx: Float,
    handlePx: Float
): Float {
    if (containerPx <= handlePx) return 0.5f
    val half = handlePx / 2f
    val centre = (startFraction.coerceIn(0f, 1f) * containerPx + dragPx).coerceIn(half, containerPx - half)
    return centre / containerPx
}

/**
 * Places the edge handle on its side of the screen at the saved height. Fills the screen but has no
 * pointer input of its own, so touches outside the handle reach the game and the controls below.
 */
@Composable
internal fun GameMenuEdgeHandleHost(
    look: GameMenuHandleLook,
    position: Float,
    dimFactor: Float,
    contentDescription: String,
    onInteraction: () -> Unit,
    onPositionCommit: (Float) -> Unit,
    onOpen: () -> Unit,
    onTap: () -> Unit = onOpen,
    dockVisible: Boolean = false,
    tapGuard: QuickDockTapGuard? = null,
    dock: @Composable () -> Unit = {}
) {
    BoxWithConstraints(Modifier.fillMaxSize()) {
        val density = LocalDensity.current
        val containerPx = with(density) { maxHeight.toPx() }
        val touchHeight = handleTouchHeight(look)
        val touchHeightPx = with(density) { touchHeight.toPx() }
        var dragged by remember { mutableStateOf<Float?>(null) }
        val fraction = dragged ?: position
        val topPx = (fraction.coerceIn(0f, 1f) * containerPx - touchHeightPx / 2f)
            .coerceIn(0f, (containerPx - touchHeightPx).coerceAtLeast(0f))
        GameMenuEdgeHandle(
            look = look,
            dimFactor = dimFactor,
            contentDescription = contentDescription,
            onInteraction = onInteraction,
            onOpen = onOpen,
            onTap = onTap,
            onMove = { dy ->
                dragged = gameMenuHandlePositionAfterDrag(fraction, dy, containerPx, touchHeightPx)
            },
            onMoveEnd = {
                dragged?.let(onPositionCommit)
                dragged = null
            },
            modifier = Modifier
                .align(if (look.left) AbsoluteAlignment.TopLeft else AbsoluteAlignment.TopRight)
                .offset { IntOffset(0, topPx.roundToInt()) }
                .onGloballyPositioned { tapGuard?.handleBounds = it.boundsInWindow() }
        )
        val handleCentrePx = topPx + touchHeightPx / 2f
        val gapPx = with(density) { (HandleTouchWidth + 4.dp).roundToPx() }
        AnimatedVisibility(
            visible = dockVisible,
            enter = fadeIn(tween(menuMillis(160))) + scaleIn(tween(menuMillis(200)), initialScale = 0.85f, transformOrigin = dockOrigin(look.left)) +
                slideInHorizontally(tween(menuMillis(220))) { if (look.left) -it / 3 else it / 3 },
            exit = fadeOut(tween(menuMillis(120))) + scaleOut(tween(menuMillis(140)), targetScale = 0.9f, transformOrigin = dockOrigin(look.left)),
            modifier = Modifier
                .align(if (look.left) AbsoluteAlignment.TopLeft else AbsoluteAlignment.TopRight)
                .layout { measurable, constraints ->
                    // Centre the dock on the handle, kept inside the screen, just inside the handle.
                    val placeable = measurable.measure(constraints.copy(minWidth = 0, minHeight = 0))
                    val margin = QuickDockScreenMargin.toPx()
                    val y = (handleCentrePx - placeable.height / 2f)
                        .coerceIn(margin, (containerPx - placeable.height - margin).coerceAtLeast(margin))
                    layout(placeable.width, placeable.height) {
                        placeable.place(if (look.left) gapPx else -gapPx, y.roundToInt())
                    }
                }
                .onGloballyPositioned { tapGuard?.dockBounds = it.boundsInWindow() }
        ) {
            dock()
        }
    }
}

private fun dockOrigin(left: Boolean) = TransformOrigin(if (left) 0f else 1f, 0.5f)

/** Width of the handle's touch area along the screen edge. */
internal val HandleTouchWidth = 32.dp

private fun handleTouchHeight(look: GameMenuHandleLook) = (112f * look.scale).coerceAtLeast(88f).dp

/**
 * A slim tab on the screen edge that opens the game menu when pulled inwards (a tap runs [onTap],
 * the quick-actions dock or the menu), like the game-assistant handles of phone vendors. Dragging it up or down moves it. Its touch area is excluded
 * from the system back gesture, so a pull on it reaches the app instead of being taken as "back".
 */
@Composable
internal fun GameMenuEdgeHandle(
    look: GameMenuHandleLook,
    dimFactor: Float,
    contentDescription: String,
    onInteraction: () -> Unit,
    onOpen: () -> Unit,
    onTap: () -> Unit,
    onMove: (Float) -> Unit,
    onMoveEnd: () -> Unit,
    modifier: Modifier = Modifier
) {
    val currentOnOpen by rememberUpdatedState(onOpen)
    val currentOnTap by rememberUpdatedState(onTap)
    val currentOnMove by rememberUpdatedState(onMove)
    val currentOnMoveEnd by rememberUpdatedState(onMoveEnd)
    val currentOnInteraction by rememberUpdatedState(onInteraction)
    val haptics = LocalHapticFeedback.current
    val openDistancePx = with(LocalDensity.current) { GameMenuHandleOpenDistance.toPx() }
    var pulled by remember { mutableFloatStateOf(0f) }
    // Held = a finger is down on the handle; Store skins play their press effect from it.
    var held by remember { mutableStateOf(false) }
    val shown by animateFloatAsState(
        targetValue = pulled,
        animationSpec = motionSpring(MotionKind.GAME_MENU, Spring.DampingRatioMediumBouncy, Spring.StiffnessMedium),
        label = "gameMenuHandlePull"
    )
    val progress = (shown / openDistancePx).coerceIn(0f, 1f)
    val inwardSign = if (look.left) 1f else -1f

    Box(
        modifier = modifier
            .systemGestureExclusion()
            .size(width = HandleTouchWidth, height = handleTouchHeight(look))
            .pointerInput(Unit) {
                detectTapGestures(
                    onPress = {
                        currentOnInteraction()
                        held = true
                        try {
                            tryAwaitRelease()
                        } finally {
                            held = false
                        }
                    },
                    onTap = { currentOnTap() }
                )
            }
            .pointerInput(look.left, openDistancePx) {
                // 0 = undecided, 1 = pulling towards the menu, 2 = moving the handle up or down.
                var mode = 0
                detectDragGestures(
                    onDragStart = {
                        mode = 0
                        held = true
                        currentOnInteraction()
                    },
                    onDragEnd = {
                        held = false
                        if (mode == 1 && gameMenuHandleShouldOpen(pulled, openDistancePx)) currentOnOpen()
                        if (mode == 2) currentOnMoveEnd()
                        pulled = 0f
                        mode = 0
                    },
                    onDragCancel = {
                        held = false
                        if (mode == 2) currentOnMoveEnd()
                        pulled = 0f
                        mode = 0
                    }
                ) { change, drag ->
                    change.consume()
                    if (mode == 0) mode = if (abs(drag.y) > abs(drag.x)) 2 else 1
                    if (mode == 1) {
                        val before = pulled
                        pulled = (pulled + drag.x * inwardSign).coerceIn(0f, openDistancePx * 1.6f)
                        if (before < openDistancePx && pulled >= openDistancePx) {
                            haptics.performHapticFeedback(HapticFeedbackType.GestureThresholdActivate)
                        }
                    } else {
                        currentOnMove(drag.y)
                    }
                }
            }
            .semantics {
                role = Role.Button
                this.contentDescription = contentDescription
                onClick { currentOnTap(); true }
            },
        contentAlignment = if (look.left) AbsoluteAlignment.CenterLeft else AbsoluteAlignment.CenterRight
    ) {
        GameMenuHandleGlyph(
            look = look,
            progress = progress,
            pressed = held,
            modifier = Modifier.graphicsLayer {
                translationX = shown * inwardSign
                alpha = (dimFactor + (1f - dimFactor) * progress).coerceIn(0f, 1f)
            }
        )
    }
}

/**
 * Draws the handle in [look]'s style hugging its screen edge; [progress] (0..1) is how far it is pulled.
 * Shared by the game screen and the settings preview.
 */
@Composable
internal fun GameMenuHandleGlyph(
    look: GameMenuHandleLook,
    progress: Float,
    modifier: Modifier = Modifier,
    pressed: Boolean = false
) {
    val accent = MaterialTheme.colorScheme.primary
    val scale = look.scale
    val skin = look.skin
    // Store skins react to a press as well as a pull, each with its own effect.
    val pressEnergy by animateFloatAsState(
        targetValue = if (pressed && skin != null) 1f else 0f,
        animationSpec = tween(durationMillis = if (pressed) 120 else 380),
        label = "gameMenuHandlePress"
    )
    val energy = maxOf(progress, pressEnergy)
    val animating = skin != null && skin.effect != HandleEffect.NONE && energy > 0.001f
    val clock = remember { mutableFloatStateOf(0f) }
    LaunchedEffect(animating) {
        if (!animating) {
            clock.floatValue = 0f
            return@LaunchedEffect
        }
        runDecorationClock { _, seconds -> clock.floatValue = seconds }
    }
    Canvas(modifier.size(width = (22f * scale).dp, height = (70f * scale).dp)) {
        if (skin != null) {
            val alpha = (look.opacity + (1f - look.opacity) * energy * 0.8f).coerceIn(0f, 1f)
            drawHandleSkin(skin, look.left, alpha, energy, accent, scale, clock.floatValue)
        } else {
            val alpha = (look.opacity + (1f - look.opacity) * progress * 0.8f).coerceIn(0f, 1f)
            drawHandle(look.style, look.left, alpha, progress, accent, scale)
        }
    }
}

private fun DrawScope.drawHandle(style: Int, left: Boolean, alpha: Float, progress: Float, accent: Color, scale: Float) {
    val dp = density
    val inset = 4f * dp * scale
    val length = (46f + 10f * progress) * dp * scale
    val top = (size.height - length) / 2f
    // x of the bar's outer (edge-side) and its width
    fun barLeft(width: Float) = if (left) inset else size.width - inset - width

    when (style) {
        ControlPreferences.GAME_MENU_HANDLE_STYLE_GLASS -> {
            val width = (8f + 2f * progress) * dp * scale
            val x = barLeft(width)
            val radius = CornerRadius(width / 2f)
            drawRoundRect(Color.White.copy(alpha = alpha * 0.28f), Offset(x, top), Size(width, length), radius)
            drawRoundRect(
                Color.White.copy(alpha = alpha * 0.85f), Offset(x, top), Size(width, length), radius,
                style = Stroke(width = 1.2f * dp)
            )
            drawRoundRect(
                Color.White.copy(alpha = alpha * 0.55f),
                Offset(x + width * 0.3f, top + length * 0.12f),
                Size(width * 0.22f, length * 0.32f),
                CornerRadius(width)
            )
        }
        ControlPreferences.GAME_MENU_HANDLE_STYLE_NEON -> {
            val width = (5f + 2f * progress) * dp * scale
            val x = barLeft(width)
            for (ring in 3 downTo 1) {
                val grow = ring * 2.2f * dp * scale
                drawRoundRect(
                    accent.copy(alpha = alpha * (0.10f + 0.06f * progress) * (4 - ring) / 2f),
                    Offset(x - grow, top - grow),
                    Size(width + grow * 2f, length + grow * 2f),
                    CornerRadius(width / 2f + grow)
                )
            }
            drawRoundRect(accent.copy(alpha = alpha), Offset(x, top), Size(width, length), CornerRadius(width / 2f))
            drawRoundRect(
                Color.White.copy(alpha = alpha * 0.7f),
                Offset(x + width * 0.35f, top + width),
                Size(width * 0.3f, length - width * 2f),
                CornerRadius(width)
            )
        }
        ControlPreferences.GAME_MENU_HANDLE_STYLE_TAB -> {
            val width = (14f + 3f * progress) * dp * scale
            val innerX = if (left) 0f else size.width - width
            // A rounded tab whose edge-side half sits off the clip, so only the inner corners stay round.
            val tabLeft = if (left) -width else innerX
            val path = Path().apply {
                addRoundRect(
                    androidx.compose.ui.geometry.RoundRect(
                        left = tabLeft, top = top, right = tabLeft + width * 2f, bottom = top + length,
                        cornerRadius = CornerRadius(width * 0.9f)
                    )
                )
            }
            clipRect {
                drawPath(path, Color.Black.copy(alpha = alpha * 0.55f))
                drawPath(path, Color.White.copy(alpha = alpha * 0.75f), style = Stroke(width = 1.2f * dp))
            }
            // Chevron pointing inwards.
            val cx = if (left) width * 0.5f else size.width - width * 0.5f
            val cy = top + length / 2f
            val chevron = 3.2f * dp * scale
            val dir = if (left) 1f else -1f
            drawLine(
                Color.White.copy(alpha = alpha), Offset(cx - dir * chevron * 0.5f, cy - chevron),
                Offset(cx + dir * chevron * 0.5f, cy), strokeWidth = 1.8f * dp, cap = StrokeCap.Round
            )
            drawLine(
                Color.White.copy(alpha = alpha), Offset(cx + dir * chevron * 0.5f, cy),
                Offset(cx - dir * chevron * 0.5f, cy + chevron), strokeWidth = 1.8f * dp, cap = StrokeCap.Round
            )
        }
        ControlPreferences.GAME_MENU_HANDLE_STYLE_DOTS -> {
            val dot = (2.6f + 0.6f * progress) * dp * scale
            val cx = if (left) inset + dot else size.width - inset - dot
            val gap = 9f * dp * scale
            for (i in -1..1) {
                drawCircle(Color.White.copy(alpha = alpha), dot, Offset(cx, size.height / 2f + i * gap))
            }
        }
        else -> {
            val width = (5f + 2f * progress) * dp * scale
            drawRoundRect(
                Color.White.copy(alpha = alpha),
                Offset(barLeft(width), top),
                Size(width, length),
                CornerRadius(width / 2f)
            )
        }
    }
}

/** What a gesture on the edge handle opens. */
internal enum class HandleTarget { MENU, DOCK }

/** The target of a tap on the handle for a GAME_MENU_HANDLE_GESTURES_* [mode]. */
internal fun gameMenuHandleTapTarget(mode: Int): HandleTarget =
    when (mode) {
        ControlPreferences.GAME_MENU_HANDLE_GESTURES_TAP_DOCK, ControlPreferences.GAME_MENU_HANDLE_GESTURES_DOCK_ONLY -> HandleTarget.DOCK
        else -> HandleTarget.MENU
    }

/** The target of an inward pull on the handle for a GAME_MENU_HANDLE_GESTURES_* [mode]. */
internal fun gameMenuHandlePullTarget(mode: Int): HandleTarget =
    when (mode) {
        ControlPreferences.GAME_MENU_HANDLE_GESTURES_PULL_DOCK, ControlPreferences.GAME_MENU_HANDLE_GESTURES_DOCK_ONLY -> HandleTarget.DOCK
        else -> HandleTarget.MENU
    }

/**
 * Lets a tap anywhere outside the open quick dock close it. Put [closeQuickDockOnOutsideTap] on the screen's root
 * and pass the same guard to [GameMenuEdgeHandleHost]: the tap is only observed, never consumed, so it still reaches
 * the game's controls underneath. Taps on the dock or on the handle (which toggles the dock itself) are left alone.
 */
@Stable
internal class QuickDockTapGuard {
    var open = false
    var onClose: () -> Unit = {}
    var dockBounds: Rect? = null
    var handleBounds: Rect? = null
    internal var rootOffset = Offset.Zero
}

internal fun Modifier.closeQuickDockOnOutsideTap(guard: QuickDockTapGuard): Modifier = this
    .onGloballyPositioned { guard.rootOffset = it.positionInWindow() }
    .pointerInput(guard) {
        awaitPointerEventScope {
            while (true) {
                val event = awaitPointerEvent(PointerEventPass.Initial)
                if (!guard.open) continue
                for (change in event.changes) {
                    if (!change.changedToDownIgnoreConsumed()) continue
                    val inWindow = change.position + guard.rootOffset
                    if (guard.dockBounds?.contains(inWindow) != true && guard.handleBounds?.contains(inWindow) != true) {
                        guard.onClose()
                        break
                    }
                }
            }
        }
    }

private fun menuMillis(usual: Int): Int = AppMotion.millis(MotionKind.GAME_MENU, usual)
