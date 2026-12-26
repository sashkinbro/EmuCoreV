// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import android.hardware.input.InputManager
import android.content.Context
import android.os.Handler
import android.os.Looper
import com.sbro.emucorev.core.input.InputDeviceClassifier
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.border
import androidx.compose.foundation.focusable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsFocusedAsState
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.composed
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawWithCache
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.graphics.asAndroidPath
import androidx.compose.ui.graphics.drawscope.clipPath
import androidx.compose.ui.graphics.addOutline
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ClipOp
import androidx.compose.ui.draw.drawWithCache
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.drawOutline
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.InputMode
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalInputModeManager
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.tv.TvPageStart
import com.sbro.emucorev.ui.theme.neon.neonShape

/** Observe hotplug as well as cold-start handheld controllers without changing input routing. */
@Composable
internal fun rememberControllerConnected(): Boolean {
    if (LocalTvUiEnvironment.current.enabled) return true
    val context = LocalContext.current
    val manager = remember(context) { context.getSystemService(Context.INPUT_SERVICE) as InputManager }
    fun hasController() = manager.inputDeviceIds.any(InputDeviceClassifier::isPhysicalGameController)
    var connected by remember(manager) { mutableStateOf(hasController()) }
    DisposableEffect(manager) {
        val listener = object : InputManager.InputDeviceListener {
            private fun update(deviceId: Int) {
                InputDeviceClassifier.invalidateDevice(deviceId)
                connected = hasController()
            }
            override fun onInputDeviceAdded(deviceId: Int) { update(deviceId) }
            override fun onInputDeviceRemoved(deviceId: Int) { update(deviceId) }
            override fun onInputDeviceChanged(deviceId: Int) { update(deviceId) }
        }
        manager.registerInputDeviceListener(listener, Handler(Looper.getMainLooper()))
        connected = hasController()
        onDispose { manager.unregisterInputDeviceListener(listener) }
    }
    return connected
}

/** X focus scale, shadow and border; touch has no idle focus decoration. */
fun Modifier.gamepadFocusableCard(
    enabled: Boolean = true,
    shape: Shape? = null,
    interactionSource: MutableInteractionSource? = null,
    addFocusTarget: Boolean = true,
    showIdleBorder: Boolean = true,
    focusBorderVerticalInsetFraction: Float = 0f,
    expandOnFocus: Boolean = true
): Modifier = composed {
    val effectiveShape = shape ?: neonShape(18.dp)
    val source = interactionSource ?: remember { MutableInteractionSource() }
    val isFocused by source.collectIsFocusedAsState()
    val inputMode = LocalInputModeManager.current.inputMode
    val shouldHighlight = isFocused && enabled && inputMode == InputMode.Keyboard
    val border = when {
        shouldHighlight -> BorderStroke(2.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.95f))
        showIdleBorder -> BorderStroke(1.dp, MaterialTheme.colorScheme.onSurface.copy(alpha = 0.05f))
        else -> null
    }
    var result = this
    if (expandOnFocus && !LocalTvUiEnvironment.current.enabled) {
        val scale by animateFloatAsState(if (shouldHighlight) 1.02f else 1f, label = "gamepadFocusScale")
        result = result.graphicsLayer { scaleX = scale; scaleY = scale }
            .then(if (shouldHighlight) Modifier.outsideShadow(effectiveShape, 14.dp) else Modifier)
    }
    result = result.clip(effectiveShape)
    if (border != null) {
        val inset = if (shouldHighlight) focusBorderVerticalInsetFraction.coerceIn(0f, 0.45f) else 0f
        result = if (inset == 0f) result.border(border, effectiveShape) else result.drawWithCache {
            // Inset decoration only: layout, artwork, focus and pointer bounds stay unchanged.
            val strokeWidth = border.width.toPx()
            val outline = effectiveShape.createOutline(
                Size((size.width - strokeWidth).coerceAtLeast(0f),
                    (size.height * (1f - 2f * inset) - strokeWidth).coerceAtLeast(0f)),
                layoutDirection, this
            )
            onDrawWithContent {
                drawContent()
                translate(left = strokeWidth / 2f, top = size.height * inset + strokeWidth / 2f) {
                    drawOutline(outline, brush = border.brush, style = Stroke(strokeWidth))
                }
            }
        }
    }
    if (addFocusTarget) result.focusable(enabled, source) else result
}

@Composable
fun RequestFocusOnResume(focusRequester: FocusRequester, enabled: Boolean = true) {
    if (LocalTvUiEnvironment.current.enabled) {
        // The frame around the page keeps the focus where the user left it.
        if (enabled) TvPageStart { focusRequester.requestFocus() }
        return
    }
    val lifecycleOwner = LocalLifecycleOwner.current
    DisposableEffect(lifecycleOwner, focusRequester, enabled) {
        val observer = LifecycleEventObserver { _, event ->
            if (enabled && event == Lifecycle.Event.ON_RESUME) {
                val _ = runCatching { focusRequester.requestFocus() }
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose { lifecycleOwner.lifecycle.removeObserver(observer) }
    }
}

/**
 * X focus treatment for clickable Material surfaces that own their internal interaction source. On a TV the
 * frame of an [outlined] control, one with an accent border of its own, is not of the accent color.
 */
fun Modifier.controllerFocus(shape: Shape, enabled: Boolean = true, outlined: Boolean = false): Modifier = composed {
    var isFocused by remember { mutableStateOf(false) }
    val highlight = enabled && isFocused && LocalInputModeManager.current.inputMode == InputMode.Keyboard
    val grows = highlight && !LocalTvUiEnvironment.current.enabled
    val scale by animateFloatAsState(if (grows) 1.02f else 1f, label = "controllerFocusScale")
    var result = this.onFocusChanged { isFocused = it.isFocused }
        .graphicsLayer { scaleX = scale; scaleY = scale }
        .then(if (grows) Modifier.outsideShadow(shape, 14.dp) else Modifier)
    if (highlight) {
        val color = if (outlined && !grows) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.primary.copy(alpha = 0.95f)
        result = result.border(2.dp, color, shape)
    }
    result
}

/**
 * A soft shadow drawn only outside [shape], about as deep as an [elevation] shadow. An elevation shadow is
 * drawn under the whole panel, so on a translucent panel (light, glass and OSD styles) it showed through
 * as a grey fill with a pale band across the middle. This one never reaches inside the shape.
 */
internal fun Modifier.outsideShadow(shape: Shape, elevation: androidx.compose.ui.unit.Dp = 14.dp): Modifier = drawWithCache {
    val outline = shape.createOutline(size, layoutDirection, this)
    val path = Path().apply { addOutline(outline) }
    val depth = elevation.toPx()
    val paint = android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG).apply {
        // Opaque, so the shadow keeps its own alpha; the fill is inside the shape and clipped away.
        color = android.graphics.Color.BLACK
        setShadowLayer(depth * 0.85f, 0f, depth * 0.22f, Color.Black.copy(alpha = 0.22f).toArgb())
    }
    onDrawBehind {
        clipPath(path, clipOp = ClipOp.Difference) {
            drawIntoCanvas { it.nativeCanvas.drawPath(path.asAndroidPath(), paint) }
        }
    }
}
