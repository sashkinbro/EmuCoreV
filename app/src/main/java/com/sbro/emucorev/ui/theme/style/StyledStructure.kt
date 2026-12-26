// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.theme.style

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.CutCornerShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.draw.drawWithCache
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Canvas
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.ImageShader
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.ShaderBrush
import androidx.compose.ui.graphics.TileMode
import androidx.compose.ui.graphics.drawscope.CanvasDrawScope
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawOutline
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.graphics.compositeOver
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.data.theme.AccentEdge
import com.sbro.emucorev.data.theme.BackgroundPattern
import com.sbro.emucorev.data.theme.CardVariant
import com.sbro.emucorev.data.theme.IconContainer
import com.sbro.emucorev.ui.theme.LocalThemeExtras
import kotlin.math.PI
import kotlin.math.sin
import kotlin.math.sqrt

/*
 * Structural theme dimensions (card / border / accent edge / pattern / icon container). They are
 * orthogonal to UiStyle: every field defaults to "keep the style's own look".
 */

/** Overlays are only drawn on real cards, not on small icon boxes or chips. */
private fun DrawScope.cardSized(): Boolean = size.height >= 40.dp.toPx() && size.width >= 96.dp.toPx()

@Composable
internal fun structuredPanelLook(
    base: PanelLook,
    shape: Shape,
    color: Color,
    border: BorderStroke?,
    shadowElevation: androidx.compose.ui.unit.Dp
): PanelLook {
    val extras = LocalThemeExtras.current
    if (extras.card == CardVariant.DEFAULT && extras.borderWidthDp == null && extras.accentEdge == AccentEdge.NONE) return base
    if (color.alpha <= 0.04f) return base
    val scheme = MaterialTheme.colorScheme
    val widthDp = extras.borderWidthDp
    fun stroke(c: Color, defaultDp: Float): BorderStroke? {
        val w = widthDp ?: defaultDp
        return if (w <= 0f) null else BorderStroke(w.dp, c)
    }
    fun rewidth(b: BorderStroke?): BorderStroke? = when {
        b == null || widthDp == null -> b
        widthDp <= 0f -> null
        else -> BorderStroke(widthDp.dp, b.brush)
    }
    val opaque = color.alpha > 0.98f
    val overlays = ArrayList<DrawScope.() -> Unit>(3)
    var look = base
    val outline = scheme.outline
    when (extras.card) {
        CardVariant.DEFAULT -> {
            if (widthDp != null) {
                look = PanelLook(base.modifier, base.color, rewidth(base.border), base.shadowElevation, base.tonalElevation)
            }
        }
        CardVariant.ELEVATED -> look = PanelLook(Modifier, color, rewidth(border),
            if (opaque) 6.dp else 0.dp, 0.dp)
        CardVariant.OUTLINED -> look = PanelLook(Modifier, color.copy(alpha = color.alpha * 0.35f), stroke(outline, 1.5f), 0.dp, 0.dp)
        CardVariant.FLAT -> look = PanelLook(Modifier, color, null, 0.dp, 0.dp)
        CardVariant.GLASS -> {
            look = PanelLook(Modifier, color.copy(alpha = color.alpha * 0.5f),
                stroke(lerp(outline, Color.White, 0.55f).copy(alpha = 0.5f), 1f), 0.dp, 0.dp)
            overlays += { drawRect(Brush.verticalGradient(0f to Color.White.copy(alpha = 0.16f), 0.5f to Color.Transparent)) }
        }
        CardVariant.INSET -> {
            look = PanelLook(Modifier, lerp(color, Color.Black, 0.14f).copy(alpha = color.alpha), stroke(outline.copy(alpha = 0.5f), 1f), 0.dp, 0.dp)
            overlays += {
                drawRect(Brush.verticalGradient(0f to Color.Black.copy(alpha = 0.22f), 0.14f to Color.Transparent))
                drawRect(Brush.horizontalGradient(0f to Color.Black.copy(alpha = 0.12f), 0.05f to Color.Transparent))
            }
        }
        CardVariant.NOTCHED -> {
            look = PanelLook(Modifier, color, stroke(outline.copy(alpha = 0.7f), 1f), 0.dp, 0.dp)
            val accent = extras.accent1
            overlays += {
                if (cardSized()) {
                    val s = 16.dp.toPx()
                    val tri = Path().apply {
                        moveTo(size.width - s, 0f); lineTo(size.width, 0f); lineTo(size.width, s); close()
                    }
                    drawPath(tri, accent)
                }
            }
        }
        CardVariant.BRUTAL -> {
            // Solid slab with a thick ink outline and a hard, unblurred shadow block offset down-right.
            val ink = scheme.onSurface
            val shadow = extras.accent1
            val solidBody = color.compositeOver(scheme.background)
            val w = (widthDp ?: 2f).coerceAtLeast(1.5f)
            look = PanelLook(
                Modifier.drawBehind {
                    val off = (if (cardSized()) 5 else 2).dp.toPx()
                    val o = shape.createOutline(size, layoutDirection, this)
                    translate(off, off) { drawOutline(o, shadow) }
                    drawOutline(o, solidBody)
                },
                Color.Transparent, BorderStroke(w.dp, ink), 0.dp, 0.dp
            )
        }
        CardVariant.HOLO -> {
            // Iridescent rim that runs through all three accents, with a faint diagonal sheen.
            val rim = Brush.sweepGradient(listOf(extras.accent1, extras.accent2, extras.accent3, extras.accent1))
            look = PanelLook(Modifier, color, BorderStroke((widthDp ?: 1.5f).coerceAtLeast(1f).dp, rim), 0.dp, 0.dp)
            val a2 = extras.accent2
            val a3 = extras.accent3
            overlays += {
                drawRect(
                    Brush.linearGradient(
                        0f to Color.Transparent, 0.42f to a2.copy(alpha = 0.07f), 0.5f to a3.copy(alpha = 0.10f), 0.58f to Color.Transparent,
                        start = Offset.Zero, end = Offset(size.width, size.height)
                    )
                )
            }
        }
        CardVariant.TICKET -> {
            // Ticket stub: half-circle punches on both sides and a dashed inner rule.
            look = PanelLook(Modifier, color, null, 0.dp, 0.dp)
            val page = scheme.background
            val rule = outline.copy(alpha = 0.55f)
            overlays += {
                if (cardSized()) {
                    val r = 9.dp.toPx()
                    drawCircle(page, r, Offset(0f, size.height / 2f))
                    drawCircle(page, r, Offset(size.width, size.height / 2f))
                    val inset = 5.dp.toPx()
                    drawRoundRect(
                        rule, Offset(inset, inset), Size(size.width - 2 * inset, size.height - 2 * inset),
                        androidx.compose.ui.geometry.CornerRadius(6.dp.toPx()),
                        style = Stroke(1.dp.toPx(), pathEffect = androidx.compose.ui.graphics.PathEffect.dashPathEffect(floatArrayOf(6.dp.toPx(), 4.dp.toPx())))
                    )
                }
            }
        }
        CardVariant.BLUEPRINT -> {
            // Technical drawing: see-through body, dashed outline and corner registration ticks.
            look = PanelLook(Modifier, color.copy(alpha = color.alpha * 0.45f), null, 0.dp, 0.dp)
            val ink = extras.accent1
            val w = (widthDp ?: 1.2f).coerceAtLeast(1f)
            overlays += {
                val px = w.dp.toPx()
                val o = shape.createOutline(size, layoutDirection, this)
                drawOutline(o, ink.copy(alpha = 0.75f), style = Stroke(px, pathEffect = androidx.compose.ui.graphics.PathEffect.dashPathEffect(floatArrayOf(5.dp.toPx(), 3.dp.toPx()))))
                if (cardSized()) {
                    val t = 10.dp.toPx()
                    val m = 3.dp.toPx()
                    val sw = px * 1.6f
                    fun tick(x: Float, y: Float, dx: Float, dy: Float) {
                        drawLine(ink, Offset(x, y), Offset(x + dx * t, y), sw)
                        drawLine(ink, Offset(x, y), Offset(x, y + dy * t), sw)
                    }
                    tick(m, m, 1f, 1f); tick(size.width - m, m, -1f, 1f)
                    tick(m, size.height - m, 1f, -1f); tick(size.width - m, size.height - m, -1f, -1f)
                }
            }
        }
        CardVariant.NEUMORPH -> {
            // Soft extruded panel in the page colour: a light rim up-left, a dark rim down-right.
            val page = scheme.background
            val lightPage = page.luminanceOf() > 0.5f
            val light = lerp(page, Color.White, if (lightPage) 0.9f else 0.16f)
            val dark = lerp(page, Color.Black, if (lightPage) 0.18f else 0.7f)
            val body = color.compositeOver(page)
            look = PanelLook(
                Modifier.drawBehind {
                    val o = shape.createOutline(size, layoutDirection, this)
                    val step = 1.5.dp.toPx()
                    for (i in 4 downTo 1) {
                        val a = 0.10f + 0.06f * (4 - i)
                        translate(-step * i, -step * i) { drawOutline(o, light.copy(alpha = a)) }
                        translate(step * i, step * i) { drawOutline(o, dark.copy(alpha = a)) }
                    }
                    drawOutline(o, body)
                },
                Color.Transparent, null, 0.dp, 0.dp
            )
        }
        CardVariant.GRADIENT -> {
            // Surface washed with a diagonal accent gradient, drawn under the content.
            // Only real cards get the wash: nested cards and chips would stack it into a solid accent block.
            val a1 = extras.accent1
            val a2 = extras.accent2
            look = PanelLook(Modifier, color, rewidth(border), 0.dp, 0.dp)
            overlays += {
                if (cardSized()) {
                    drawRect(Brush.linearGradient(listOf(a1.copy(alpha = 0.13f), Color.Transparent, a2.copy(alpha = 0.09f)), start = Offset.Zero, end = Offset(size.width, size.height)))
                }
            }
        }
        CardVariant.DOUBLE -> {
            look = PanelLook(Modifier, color, stroke(outline, 1.5f), 0.dp, 0.dp)
            val inner = outline.copy(alpha = 0.6f)
            val w = (widthDp ?: 1.5f).coerceAtLeast(1f)
            overlays += {
                if (cardSized()) {
                    val gap = 4.dp.toPx()
                    val innerSize = Size(size.width - 2 * gap, size.height - 2 * gap)
                    val o = shape.createOutline(innerSize, LayoutDirection.Ltr, this)
                    translate(gap, gap) { drawOutline(o, inner, style = Stroke(w.dp.toPx())) }
                }
            }
        }
    }
    val edge = extras.accentEdge
    if (edge != AccentEdge.NONE) {
        val accent = extras.accent1
        overlays += {
            if (cardSized()) {
                val t = 3.dp.toPx()
                when (edge) {
                    AccentEdge.LEFT -> drawRect(accent, Offset.Zero, Size(t, size.height))
                    AccentEdge.TOP -> drawRect(accent, Offset.Zero, Size(size.width, t))
                    AccentEdge.BOTTOM -> drawRect(accent, Offset(0f, size.height - t), Size(size.width, t))
                    AccentEdge.NONE -> Unit
                }
            }
        }
    }
    if (overlays.isEmpty()) return look
    val list = overlays.toList()
    return PanelLook(
        modifier = look.modifier.then(Modifier.overlayInShape(shape) { list.forEach { it() } }),
        color = look.color, border = look.border, shadowElevation = look.shadowElevation, tonalElevation = look.tonalElevation
    )
}

/** Shape of the tinted tile behind a leading icon, or null when the theme asks for no tile. */
@Composable
fun themedIconContainerShape(default: Shape): Shape? = when (LocalThemeExtras.current.iconContainer) {
    IconContainer.DEFAULT -> default
    IconContainer.NONE -> null
    IconContainer.CIRCLE -> CircleShape
    IconContainer.SQUIRCLE -> RoundedCornerShape(35)
    IconContainer.SQUARE -> RoundedCornerShape(3.dp)
}

/** Tag-with-notch chip outline: cut on the trailing corners. */
internal val TagChipShape: Shape = CutCornerShape(topStart = 0.dp, topEnd = 10.dp, bottomEnd = 10.dp, bottomStart = 0.dp)

/**
 * The view whose window already has the theme pattern, or must not get it by itself (a running game). Dialogs and
 * menus live in windows of their own, where the app-wide overlay does not reach: there the outermost panel draws
 * the pattern and puts its own view here, so the panels inside it do not draw it again. Null outside the app theme.
 */
internal val LocalPatternView = androidx.compose.runtime.staticCompositionLocalOf<android.view.View?> { null }

/** One cached pattern tile, repeated by a shader; null when the theme has no pattern. */
@Composable
private fun rememberPatternBrush(pattern: BackgroundPattern): ShaderBrush? {
    if (pattern == BackgroundPattern.NONE) return null
    val density = LocalDensity.current
    val ink = MaterialTheme.colorScheme.onBackground
    return remember(pattern, ink, density.density) {
        ShaderBrush(ImageShader(buildPatternTile(pattern, ink, density), TileMode.Repeated, TileMode.Repeated))
    }
}

/** Subtle repeating pattern drawn above the screens. */
@Composable
fun ThemePatternOverlay(pattern: BackgroundPattern) {
    val brush = rememberPatternBrush(pattern) ?: return
    Box(Modifier.fillMaxSize().drawBehind { drawRect(brush) })
}

/**
 * The theme's pattern on one panel only, inside its [shape]. For panels the app-wide overlay does not cover:
 * dialogs, menus, and the in-game menu, where the game's picture beside the panel has to stay clean.
 */
@Composable
fun Modifier.themePattern(shape: Shape): Modifier {
    val brush = rememberPatternBrush(LocalThemeExtras.current.pattern) ?: return this
    return drawWithCache {
        val outline = shape.createOutline(size, layoutDirection, this)
        onDrawWithContent {
            drawContent()
            drawOutline(outline, brush)
        }
    }
}

internal fun buildPatternTile(pattern: BackgroundPattern, ink: Color, density: Density): ImageBitmap {
    val d = density.density
    val (wDp, hDp) = when (pattern) {
        BackgroundPattern.DOTS -> 16f to 16f
        BackgroundPattern.GRID -> 24f to 24f
        BackgroundPattern.DIAGONAL -> 14f to 14f
        BackgroundPattern.WAVES -> 40f to 14f
        BackgroundPattern.NOISE -> 96f to 96f
        BackgroundPattern.CIRCUIT -> 64f to 64f
        BackgroundPattern.HEX -> 45f to (sqrt(3f) * 15f)
        BackgroundPattern.NONE -> 8f to 8f
    }
    val w = (wDp * d).toInt().coerceAtLeast(2)
    val h = (hDp * d).toInt().coerceAtLeast(2)
    val bitmap = ImageBitmap(w, h)
    val scope = CanvasDrawScope()
    scope.draw(density, LayoutDirection.Ltr, Canvas(bitmap), Size(w.toFloat(), h.toFloat())) {
        val line = 1.dp.toPx()
        val faint = ink.copy(alpha = 0.07f)
        when (pattern) {
            BackgroundPattern.DOTS -> drawCircle(ink.copy(alpha = 0.10f), radius = 1.2.dp.toPx(), center = Offset(size.width / 2, size.height / 2))
            BackgroundPattern.GRID -> {
                drawLine(faint, Offset(0f, 0f), Offset(size.width, 0f), line)
                drawLine(faint, Offset(0f, 0f), Offset(0f, size.height), line)
            }
            BackgroundPattern.DIAGONAL -> {
                drawLine(faint, Offset(0f, size.height), Offset(size.width, 0f), line)
                drawLine(faint, Offset(-size.width / 2, size.height / 2), Offset(size.width / 2, -size.height / 2), line)
                drawLine(faint, Offset(size.width / 2, size.height * 1.5f), Offset(size.width * 1.5f, size.height / 2), line)
            }
            BackgroundPattern.WAVES -> {
                val path = Path()
                val steps = 24
                for (i in 0..steps) {
                    val x = size.width * i / steps
                    val y = size.height / 2 + sin(2.0 * PI * i / steps).toFloat() * size.height * 0.28f
                    if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
                }
                drawPath(path, faint, style = Stroke(line))
            }
            BackgroundPattern.NOISE -> {
                val rnd = java.util.Random(7)
                repeat(120) {
                    drawRect(ink.copy(alpha = 0.04f + rnd.nextFloat() * 0.08f), Offset(rnd.nextInt(w).toFloat(), rnd.nextInt(h).toFloat()), Size(d, d))
                }
            }
            BackgroundPattern.CIRCUIT -> {
                val u = size.width / 4f
                val path = Path().apply {
                    moveTo(0f, u); lineTo(u * 2, u); lineTo(u * 2, u * 2); lineTo(u * 3, u * 2); lineTo(u * 3, u * 4)
                    moveTo(u * 4, u * 3); lineTo(u * 3.5f, u * 3); lineTo(u * 3.5f, u * 3.5f)
                    moveTo(u, 0f); lineTo(u, u * 0.6f)
                    moveTo(u * 0.5f, u * 4); lineTo(u * 0.5f, u * 3); lineTo(u * 1.5f, u * 3)
                }
                drawPath(path, faint, style = Stroke(line))
                val node = ink.copy(alpha = 0.12f)
                for (p in listOf(Offset(u * 2, u), Offset(u * 3, u * 2), Offset(u * 1.5f, u * 3), Offset(u, u * 0.6f))) {
                    drawCircle(node, radius = 1.8.dp.toPx(), center = p, style = Stroke(line))
                }
            }
            BackgroundPattern.HEX -> {
                val r = 15.dp.toPx()
                val hh = sqrt(3f) * r
                fun hex(cx: Float, cy: Float) {
                    val p = Path()
                    for (i in 0..5) {
                        val a = (PI / 3 * i).toFloat()
                        val x = cx + r * kotlin.math.cos(a)
                        val y = cy + r * sin(a)
                        if (i == 0) p.moveTo(x, y) else p.lineTo(x, y)
                    }
                    p.close()
                    drawPath(p, faint, style = Stroke(line))
                }
                hex(0f, 0f); hex(3 * r, 0f); hex(0f, hh); hex(3 * r, hh); hex(1.5f * r, hh / 2)
            }
            BackgroundPattern.NONE -> Unit
        }
    }
    return bitmap
}

/** Applies `typography.titleCase` to screen-header titles. */
@Composable
fun themedTitleCase(title: String): String =
    if (LocalThemeExtras.current.titleCase == com.sbro.emucorev.data.theme.TitleCase.UPPER) title.uppercase() else title

private fun Color.luminanceOf(): Float = this.luminance()
