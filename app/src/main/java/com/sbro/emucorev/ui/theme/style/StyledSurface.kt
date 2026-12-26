// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.theme.style

import com.sbro.emucorev.ui.common.rememberControlFocus
import com.sbro.emucorev.ui.common.outsideShadow
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.contentColorFor
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.NonRestartableComposable
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.addOutline
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.clipPath
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogWindowProvider
import com.sbro.emucorev.data.theme.BackgroundPattern
import com.sbro.emucorev.data.theme.UiStyle
import com.sbro.emucorev.ui.theme.LocalThemeExtras
import androidx.compose.material3.Surface as M3Surface

/*
 * Drop-in replacements for material3.Surface. Screens import these instead of the Material ones,
 * so the active theme's UI style (bevels, gloss, glass, pixel frames, ...) applies to every panel
 * without touching each call site. With UiStyle.STANDARD / NEON they forward unchanged.
 */

internal fun UiStyle.decorates() = this != UiStyle.STANDARD && this != UiStyle.NEON

/** How a styled panel should be drawn for a given base color. */
internal class PanelLook(
    val modifier: Modifier,
    val color: Color,
    val border: BorderStroke?,
    val shadowElevation: Dp,
    val tonalElevation: Dp
)

@Composable
internal fun panelLook(
    shape: Shape,
    color: Color,
    border: BorderStroke?,
    tonalElevation: Dp,
    shadowElevation: Dp,
    pressed: Boolean = false
): PanelLook {
    val base = stylePanelLook(shape, color, border, tonalElevation, shadowElevation, pressed)
    // Full-bleed rectangular containers stay undecorated by the structural variants too.
    val look = if (shape == androidx.compose.ui.graphics.RectangleShape && LocalThemeExtras.current.uiStyle != UiStyle.CLASSIC) {
        base
    } else {
        structuredPanelLook(base, shape, color, border, shadowElevation)
    }
    return look.backedInDialog(shape, color).withOutsideShadowIfTranslucent(shape)
}

/**
 * An elevation shadow under a translucent panel shows through it (a grey fill with a pale band across the
 * middle), so such a panel gets the same depth as a shadow drawn only outside its shape.
 */
private fun PanelLook.withOutsideShadowIfTranslucent(shape: Shape): PanelLook {
    if (shadowElevation <= 0.dp || color.alpha > 0.99f) return this
    return PanelLook(
        modifier = Modifier.outsideShadow(shape, shadowElevation).then(modifier),
        color = color,
        border = border,
        shadowElevation = 0.dp,
        tonalElevation = tonalElevation
    )
}

/**
 * Glass-like styles thin an opaque panel so the page shows through. A dialog has no page behind it,
 * only the dimmed app, so there such a panel gets a solid page-coloured backing and stays readable.
 */
@Composable
private fun PanelLook.backedInDialog(shape: Shape, requested: Color): PanelLook {
    if (requested.alpha <= 0.98f || color.alpha > 0.98f) return this
    // The dialog's window provider is the parent of the view its content is composed in.
    val view = androidx.compose.ui.platform.LocalView.current
    if (view !is DialogWindowProvider && view.parent !is DialogWindowProvider) return this
    val page = MaterialTheme.colorScheme.background.copy(alpha = 1f)
    return PanelLook(
        modifier = Modifier.background(page, shape).then(modifier),
        color = color,
        border = border,
        shadowElevation = shadowElevation,
        tonalElevation = tonalElevation
    )
}

@Composable
private fun stylePanelLook(
    shape: Shape,
    color: Color,
    border: BorderStroke?,
    tonalElevation: Dp,
    shadowElevation: Dp,
    pressed: Boolean
): PanelLook {
    val extras = LocalThemeExtras.current
    val scheme = MaterialTheme.colorScheme
    val visible = color.alpha > 0.04f
    val opaque = color.alpha > 0.98f
    // Full-bleed rectangular containers (tab strips, page backdrops) are backgrounds, not panels:
    // decorating them puts frames with sharp corners behind the rounded controls they hold.
    if (shape == androidx.compose.ui.graphics.RectangleShape && extras.uiStyle != UiStyle.CLASSIC) {
        return PanelLook(Modifier, color, border, shadowElevation, tonalElevation)
    }
    return when (extras.uiStyle) {
        UiStyle.STANDARD, UiStyle.NEON -> PanelLook(Modifier, color, border, shadowElevation, tonalElevation)
        UiStyle.CLASSIC -> PanelLook(
            modifier = if (visible) Modifier.overlayInShape(shape) {
                drawBevel(light = Color.White.copy(alpha = 0.95f), dark = Color(0xFF404040), shade = Color(0xFF808080), sunken = pressed)
            } else Modifier,
            color = color, border = null, shadowElevation = 0.dp, tonalElevation = 0.dp
        )
        UiStyle.LUNA -> PanelLook(
            modifier = if (visible) Modifier.background(
                Brush.verticalGradient(listOf(lerp(color, Color.White, 0.14f), color)), shape
            ) else Modifier,
            color = if (visible) Color.Transparent else color,
            border = border ?: if (visible) BorderStroke(1.dp, lerp(scheme.outline, scheme.primary, 0.35f).copy(alpha = 0.8f)) else null,
            shadowElevation = 0.dp, tonalElevation = 0.dp
        )
        UiStyle.S60 -> PanelLook(
            modifier = if (visible) Modifier.background(
                Brush.verticalGradient(listOf(lerp(color, Color.White, 0.16f), color)), shape
            ) else Modifier,
            color = if (visible) Color.Transparent else color,
            border = border ?: if (visible) BorderStroke(1.dp, scheme.outlineVariant) else null,
            shadowElevation = 0.dp, tonalElevation = 0.dp
        )
        UiStyle.AERO -> PanelLook(
            modifier = if (visible) Modifier.overlayInShape(shape) {
                drawRect(Brush.verticalGradient(0f to Color.White.copy(alpha = 0.20f), 0.45f to Color.Transparent))
            } else Modifier,
            color = color.copy(alpha = color.alpha * 0.62f),
            border = if (visible) BorderStroke(1.dp, Color.White.copy(alpha = 0.30f)) else border,
            shadowElevation = 0.dp, tonalElevation = 0.dp
        )
        UiStyle.METRO -> PanelLook(Modifier, color, null, 0.dp, 0.dp)
        UiStyle.OSD -> PanelLook(
            modifier = Modifier,
            color = color.copy(alpha = color.alpha * 0.66f),
            border = if (visible) BorderStroke(1.dp, scheme.primary.copy(alpha = 0.45f)) else border,
            shadowElevation = 0.dp, tonalElevation = 0.dp
        )
        UiStyle.PIXEL -> PanelLook(
            modifier = if (visible) Modifier.overlayInShape(shape) {
                drawPixelFrame(if (pressed) scheme.primary else scheme.outline)
            } else Modifier,
            color = color, border = null, shadowElevation = 0.dp, tonalElevation = 0.dp
        )
        UiStyle.TERMINAL -> PanelLook(
            modifier = if (visible) Modifier.overlayInShape(shape) {
                drawRect(
                    color = scheme.primary.copy(alpha = 0.7f),
                    style = Stroke(width = 2.dp.toPx(), pathEffect = PathEffect.dashPathEffect(floatArrayOf(8f, 6f)))
                )
            } else Modifier,
            color = color, border = null, shadowElevation = 0.dp, tonalElevation = 0.dp
        )
        UiStyle.PAPER -> PanelLook(Modifier, color, border, if (opaque) maxOf(shadowElevation, 2.dp) else 0.dp, 0.dp)
        UiStyle.BUBBLE -> PanelLook(
            modifier = if (visible) Modifier.background(
                Brush.verticalGradient(listOf(lerp(color, Color.White, 0.55f), color)), shape
            ) else Modifier,
            color = if (visible) Color.Transparent else color,
            border = if (visible) BorderStroke(2.dp, scheme.primary.copy(alpha = 0.45f)) else border,
            shadowElevation = 0.dp, tonalElevation = 0.dp
        )
    }
}

/** Draws [overlay] above the content, clipped to [shape] so rounded elements never get square corners. */
internal fun Modifier.overlayInShape(shape: Shape, overlay: DrawScope.() -> Unit): Modifier = drawWithContent {
    drawContent()
    val path = androidx.compose.ui.graphics.Path().apply {
        addOutline(shape.createOutline(size, layoutDirection, this@drawWithContent))
    }
    clipPath(path) { overlay() }
}

/** Win9x 3D frame: light top/left, dark bottom/right (swapped when sunken/pressed). */
internal fun DrawScope.drawBevel(light: Color, dark: Color, shade: Color, sunken: Boolean) {
    val w = size.width
    val h = size.height
    val s = 1.5.dp.toPx()
    val topLeft = if (sunken) dark else light
    val bottomRight = if (sunken) light else dark
    drawLine(topLeft, Offset(0f, s / 2), Offset(w, s / 2), s)
    drawLine(topLeft, Offset(s / 2, 0f), Offset(s / 2, h), s)
    drawLine(bottomRight, Offset(0f, h - s / 2), Offset(w, h - s / 2), s)
    drawLine(bottomRight, Offset(w - s / 2, 0f), Offset(w - s / 2, h), s)
    val inner = if (sunken) light else shade
    drawLine(inner, Offset(s, h - s * 1.5f), Offset(w - s, h - s * 1.5f), s)
    drawLine(inner, Offset(w - s * 1.5f, s), Offset(w - s * 1.5f, h - s), s)
}

/** Stepped 8-bit frame: straight edges with notched corners. */
internal fun DrawScope.drawPixelFrame(color: Color) {
    val p = 3.dp.toPx()
    val w = size.width
    val h = size.height
    drawRect(color, topLeft = Offset(p, 0f), size = androidx.compose.ui.geometry.Size(w - 2 * p, p))
    drawRect(color, topLeft = Offset(p, h - p), size = androidx.compose.ui.geometry.Size(w - 2 * p, p))
    drawRect(color, topLeft = Offset(0f, p), size = androidx.compose.ui.geometry.Size(p, h - 2 * p))
    drawRect(color, topLeft = Offset(w - p, p), size = androidx.compose.ui.geometry.Size(p, h - 2 * p))
    for ((x, y) in listOf(p to p, w - 2 * p to p, p to h - 2 * p, w - 2 * p to h - 2 * p)) {
        drawRect(color, topLeft = Offset(x, y), size = androidx.compose.ui.geometry.Size(p, p))
    }
}

/**
 * Draws [panel] with the theme's pattern when it is the outermost panel of a dialog or menu window. See
 * [LocalPatternView]; see-through containers pass the job on to the panels they hold.
 */
@Composable
private fun WindowPattern(shape: Shape, color: Color, modifier: Modifier, panel: @Composable (Modifier) -> Unit) {
    val covered = LocalPatternView.current
    if (covered == null || color.alpha < 0.5f || LocalThemeExtras.current.pattern == BackgroundPattern.NONE) {
        panel(modifier)
        return
    }
    val view = androidx.compose.ui.platform.LocalView.current
    if (view === covered) {
        panel(modifier)
    } else {
        CompositionLocalProvider(LocalPatternView provides view) { panel(modifier.themePattern(shape)) }
    }
}

/** How much of a control's border the frame of the theme's style paints over. */
@Composable
internal fun styleFrameWidth(): Dp = when (LocalThemeExtras.current.uiStyle) {
    UiStyle.CLASSIC -> 1.5.dp
    UiStyle.PIXEL -> 3.dp
    UiStyle.TERMINAL -> 1.dp
    else -> 0.dp
}

@Composable
@NonRestartableComposable
fun Surface(
    modifier: Modifier = Modifier,
    shape: Shape = androidx.compose.ui.graphics.RectangleShape,
    color: Color = MaterialTheme.colorScheme.surface,
    contentColor: Color = contentColorFor(color),
    tonalElevation: Dp = 0.dp,
    shadowElevation: Dp = 0.dp,
    border: BorderStroke? = null,
    content: @Composable () -> Unit
) {
    val look = panelLook(shape, color, border, tonalElevation, shadowElevation)
    WindowPattern(shape, color, modifier) { panelModifier ->
        M3Surface(
            modifier = panelModifier.then(look.modifier),
            shape = shape,
            color = look.color,
            contentColor = contentColor,
            tonalElevation = look.tonalElevation,
            shadowElevation = look.shadowElevation,
            border = look.border,
            content = content
        )
    }
}

@Composable
@NonRestartableComposable
fun Surface(
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    shape: Shape = androidx.compose.ui.graphics.RectangleShape,
    color: Color = MaterialTheme.colorScheme.surface,
    contentColor: Color = contentColorFor(color),
    tonalElevation: Dp = 0.dp,
    shadowElevation: Dp = 0.dp,
    border: BorderStroke? = null,
    interactionSource: MutableInteractionSource? = null,
    content: @Composable () -> Unit
) {
    val look = panelLook(shape, color, border, tonalElevation, shadowElevation)
    val focus = rememberControlFocus()
    StyledTouchTarget(LocalThemeExtras.current.uiStyle.decorates()) { M3Surface(
        onClick = onClick,
        modifier = modifier.then(focus.watch).then(look.modifier),
        enabled = enabled,
        shape = shape,
        color = look.color,
        contentColor = contentColor,
        tonalElevation = look.tonalElevation,
        shadowElevation = look.shadowElevation,
        border = focus.border(look.border, color, contentColor, styleFrameWidth()),
        interactionSource = interactionSource,
        content = content
    ) }
}

@Composable
@NonRestartableComposable
fun Surface(
    selected: Boolean,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    shape: Shape = androidx.compose.ui.graphics.RectangleShape,
    color: Color = MaterialTheme.colorScheme.surface,
    contentColor: Color = contentColorFor(color),
    tonalElevation: Dp = 0.dp,
    shadowElevation: Dp = 0.dp,
    border: BorderStroke? = null,
    interactionSource: MutableInteractionSource? = null,
    content: @Composable () -> Unit
) {
    val look = panelLook(shape, color, border, tonalElevation, shadowElevation, pressed = selected)
    StyledTouchTarget(LocalThemeExtras.current.uiStyle.decorates()) { M3Surface(
        selected = selected,
        onClick = onClick,
        modifier = modifier.then(look.modifier),
        enabled = enabled,
        shape = shape,
        color = look.color,
        contentColor = contentColor,
        tonalElevation = look.tonalElevation,
        shadowElevation = look.shadowElevation,
        border = look.border,
        interactionSource = interactionSource,
        content = content
    ) }
}

/** Shared painters for headers/other files (DrawScope extension helpers are internal). */
fun drawBevelPublic(scope: DrawScope, sunken: Boolean) =
    scope.drawBevel(Color.White.copy(alpha = 0.95f), Color(0xFF404040), Color(0xFF808080), sunken)

fun drawPixelFramePublic(scope: DrawScope, color: Color) = scope.drawPixelFrame(color)
