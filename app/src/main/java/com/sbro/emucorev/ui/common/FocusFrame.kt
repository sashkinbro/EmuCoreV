// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import androidx.compose.foundation.BorderStroke
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.focus.FocusEventModifierNode
import androidx.compose.ui.focus.FocusState
import androidx.compose.ui.focus.onFocusEvent
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.geometry.toRect
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.ColorMatrix
import androidx.compose.ui.graphics.Paint
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.addOutline
import androidx.compose.ui.graphics.compositeOver
import androidx.compose.ui.graphics.drawscope.ContentDrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipPath
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.graphics.isSpecified
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.withSaveLayer
import androidx.compose.ui.node.DrawModifierNode
import androidx.compose.ui.node.ModifierNodeElement
import androidx.compose.ui.node.invalidateDraw
import androidx.compose.ui.platform.InspectorInfo
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.DpSize
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.core.LocalTvUiEnvironment
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

/*
 * How the focus looks in the TV interface; elsewhere [controllerFocus] and [gamepadFocusableCard] show it: the control's own frame lights up, on the
 * control's own shape. The shared controls (ui/theme/style) do it through [ControlFocus], which
 * swaps the border the control draws anyway; anything else takes [focusFrame].
 */

/** Whether a control has the focus; shown in the TV interface. Costs nothing until the focus comes. */
@Stable
internal class ControlFocus {
    private var focused by mutableStateOf(false)

    /** Goes on the control, outside whatever takes the focus. */
    val watch: Modifier = Modifier.onFocusEvent { focused = it.isFocused }

    /**
     * The border to give the control: [own], or the focus frame. [container] and [content] are the
     * control's colors; [covered] is how much of the border the theme's style paints over.
     */
    @Composable
    fun border(own: BorderStroke?, container: Color, content: Color, covered: Dp = 0.dp): BorderStroke? {
        if (!focused || !LocalTvUiEnvironment.current.enabled) return own
        return BorderStroke(FrameWidth + covered, focusFrameColor(container, content, own))
    }
}

@Composable
internal fun rememberControlFocus(): ControlFocus = remember { ControlFocus() }

private val FrameWidth = 3.dp

/**
 * The accent color, or the control's text color on a control that is itself accent-colored. A
 * selected card already has an accent outline, so there the frame takes the page's text color.
 */
@Composable
private fun focusFrameColor(container: Color, content: Color, own: BorderStroke?): Color {
    val scheme = MaterialTheme.colorScheme
    if (own.isAccent(scheme.primary)) return scheme.onSurface
    if (!container.isSpecified || !content.isSpecified) return scheme.primary
    val behind = container.compositeOver(scheme.surface)
    return if (contrastRatio(scheme.primary, behind) >= MIN_FRAME_CONTRAST) scheme.primary else content
}

private fun BorderStroke?.isAccent(accent: Color): Boolean {
    val color = (this?.brush as? SolidColor)?.value ?: return false
    return color.alpha >= STRONG_OUTLINE && color.copy(alpha = 1f) == accent.copy(alpha = 1f)
}

private const val STRONG_OUTLINE = 0.6f
private const val MIN_FRAME_CONTRAST = 1.8f

internal fun contrastRatio(a: Color, b: Color): Float {
    val la = a.copy(alpha = 1f).luminance()
    val lb = b.copy(alpha = 1f).luminance()
    return (maxOf(la, lb) + 0.05f) / (minOf(la, lb) + 0.05f)
}

/**
 * The focus frame for a control that has no border of its own to light up. [shape] is the
 * control's shape; [visibleSize] is its size where that is less than its touch area. [outlined] is
 * for a control that has the accent color already, as the outline of a selected card or as its fill.
 */
@Composable
fun Modifier.focusFrame(shape: Shape, visibleSize: DpSize = DpSize.Unspecified, outlined: Boolean = false): Modifier =
    if (!LocalTvUiEnvironment.current.enabled) this else then(
        FocusFrameElement(
            shape = shape,
            visibleSize = visibleSize,
            color = if (outlined) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.primary,
            width = FrameWidth
        )
    )

/**
 * The focus frame of a picture with a transparent background, along its own edge. The case of a cover is blue, so on
 * a blue theme the frame takes the page's text color.
 */
@Composable
internal fun Modifier.contentEdgeFrame(width: Dp = FrameWidth): Modifier {
    val scheme = MaterialTheme.colorScheme
    val color = if (contrastRatio(scheme.primary, VitaCase) >= MIN_FRAME_CONTRAST) scheme.primary else scheme.onSurface
    val solid = remember(color) { solidEdge(color) }
    return drawWithContent {
        drawSilhouette(solid, width.toPx())
        drawContent()
    }
}

private val VitaCase = Color(0xFF1F5FAE)

/** [color] wherever the picture is; its soft shadow, half transparent at most, is left out. */
private fun solidEdge(color: Color) = ColorFilter.colorMatrix(ColorMatrix(floatArrayOf(
    0f, 0f, 0f, 0f, color.red * 255f,
    0f, 0f, 0f, 0f, color.green * 255f,
    0f, 0f, 0f, 0f, color.blue * 255f,
    0f, 0f, 0f, 4f, -2.5f * 255f
)))

private const val SILHOUETTE_STEPS = 12

/** The content through [filter], spread by [width] so that its edge shows around it. */
private fun ContentDrawScope.drawSilhouette(filter: ColorFilter, width: Float) {
    drawContext.canvas.withSaveLayer(size.toRect().inflate(width + 1f), Paint().apply { colorFilter = filter }) {
        for (step in 0 until if (width == 0f) 1 else SILHOUETTE_STEPS) {
            val angle = 2 * PI * step / SILHOUETTE_STEPS
            translate((width * cos(angle)).toFloat(), (width * sin(angle)).toFloat()) { this@drawSilhouette.drawContent() }
        }
    }
}

/** The frame in the TV interface only. */
@Composable
internal fun Modifier.tvFocusFrame(shape: Shape, visibleSize: DpSize = DpSize.Unspecified, outlined: Boolean = false): Modifier =
    if (LocalTvUiEnvironment.current.enabled) focusFrame(shape, visibleSize, outlined) else this

/** [focusText] in the TV interface only. */
@Composable
internal fun Modifier.tvFocusText(): Modifier = if (LocalTvUiEnvironment.current.enabled) focusText() else this

/** The focus on a control that is only text: a frame would be a box around nothing, so the text lights up. */
@Composable
fun Modifier.focusText(): Modifier =
    if (!LocalTvUiEnvironment.current.enabled) this else then(
        FocusFrameElement(
            shape = null,
            visibleSize = DpSize.Unspecified,
            color = MaterialTheme.colorScheme.primary,
            width = 0.dp
        )
    )

private data class FocusFrameElement(
    /** Null to follow the content's own edge. */
    val shape: Shape?,
    val visibleSize: DpSize,
    val color: Color,
    val width: Dp
) : ModifierNodeElement<FocusFrameNode>() {
    override fun create() = FocusFrameNode(this)

    override fun update(node: FocusFrameNode) = node.update(this)

    override fun InspectorInfo.inspectableProperties() {
        name = "focusFrame"
    }
}

private class FocusFrameNode(private var look: FocusFrameElement) : Modifier.Node(), FocusEventModifierNode, DrawModifierNode {
    private var focused = false

    fun update(new: FocusFrameElement) {
        look = new
        invalidateDraw()
    }

    override fun onFocusEvent(focusState: FocusState) {
        if (focusState.isFocused == focused) return
        focused = focusState.isFocused
        invalidateDraw()
    }

    override fun onDetach() {
        focused = false
    }

    override fun ContentDrawScope.draw() {
        val shape = look.shape
        if (focused && shape == null) {
            drawSilhouette(ColorFilter.tint(look.color, BlendMode.SrcIn), look.width.toPx())
            if (look.width > 0.dp) drawContent()
            return
        }
        drawContent()
        if (!focused || shape == null) return
        val area = if (look.visibleSize == DpSize.Unspecified) size else {
            Size(minOf(size.width, look.visibleSize.width.toPx()), minOf(size.height, look.visibleSize.height.toPx()))
        }
        val path = Path().apply { addOutline(shape.createOutline(area, layoutDirection, this@draw)) }
        translate((size.width - area.width) / 2, (size.height - area.height) / 2) {
            // Twice the width with the outer half cut off: the frame lies inside the shape.
            clipPath(path) {
                drawPath(path, look.color.copy(alpha = TINT))
                drawPath(path, look.color, style = Stroke(2 * look.width.toPx()))
            }
        }
    }

    private companion object {
        const val TINT = 0.08f
    }
}
