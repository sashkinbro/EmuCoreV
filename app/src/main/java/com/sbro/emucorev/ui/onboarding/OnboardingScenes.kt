// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.onboarding

import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RadialGradient
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.SweepGradient
import android.graphics.Typeface
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas as ComposeCanvas
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import com.sbro.emucorev.ui.theme.neon.neonShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/** The animated picture at the top of an onboarding page. */
internal enum class OnboardingScene { Vita, Games, Catalog, Pro }

/**
 * How wide an onboarding page's content may grow: a phone column on phones, most of the screen on tablets, so
 * the picture and texts scale with the screen instead of staying phone-sized in the middle of a tablet.
 */
@Composable
internal fun onboardingContentMaxWidth(): Dp {
    val width = LocalConfiguration.current.screenWidthDp
    return if (width >= 600) min(width * 0.8f, 720f).dp else 480.dp
}

/**
 * A small looping animation that shows what an onboarding page is about, drawn in code like the setting
 * help previews. [compact] is for pages that have cards under the picture, so it takes less height there
 * (portrait only: in landscape every page shows the same size).
 */
@Composable
internal fun OnboardingSceneCard(
    scene: OnboardingScene,
    modifier: Modifier = Modifier,
    compact: Boolean = false,
    /** Fixes the picture's width (the caller measured the space it has); the usual caps do not apply then. */
    exactWidth: Dp? = null
) {
    var time by remember { mutableFloatStateOf(0f) }
    LaunchedEffect(scene) {
        val start = withFrameNanos { it }
        while (true) {
            withFrameNanos { now -> time = (now - start) / 1_000_000_000f }
        }
    }
    val primary = MaterialTheme.colorScheme.primary.toArgb()
    val tertiary = MaterialTheme.colorScheme.tertiary.toArgb()
    val renderer = remember(scene) { OnboardingSceneRenderer(scene) }
    val configuration = LocalConfiguration.current
    val landscape = configuration.screenWidthDp > configuration.screenHeightDp
    val aspect = if (compact && !landscape) 2f else 16f / 10f
    // Keep the picture inside a share of the screen height, so a short window never loses the title.
    val share = if (compact) 0.2f else 0.3f
    // No fixed size: the picture follows the screen, so a tablet gets a big picture, not a phone-sized one.
    val maxWidth: Dp = min(configuration.screenWidthDp - 48f, configuration.screenHeightDp * share * aspect).dp
    // In landscape these one-column pages show the picture at one size on every animated page: the height left
    // above the buttons once the title and text under it are counted (a fixed reserve, so it never varies by page).
    val landscapeWidth: Dp = (((configuration.screenHeightDp - LandscapeButtonsReserveDp - LandscapeTextReserveDp)
        .coerceIn(110, 300)) * aspect).dp
    val shape = neonShape(24.dp)
    // Light themes get a light stage (backdrops, routes, sparkles); devices and screens stay dark, like real ones.
    val light = MaterialTheme.colorScheme.background.luminance() > 0.5f
    Surface(
        // The cap goes first: a fillMaxWidth from the caller would otherwise pin the width and the cap would do nothing.
        modifier = (
            if (exactWidth != null) Modifier.width(exactWidth)
            else if (landscape) Modifier.width(landscapeWidth)
            else Modifier.widthIn(max = maxWidth)
        ).then(modifier),
        shape = shape,
        color = if (light) MaterialTheme.colorScheme.surface else Color.Black,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = if (light) 0.25f else 0.35f))
    ) {
        ComposeCanvas(
            Modifier
                .fillMaxWidth()
                .aspectRatio(aspect)
                .clip(shape)
        ) {
            val t = time
            drawIntoCanvas { canvas ->
                renderer.draw(canvas.nativeCanvas, size.width, size.height, t, density, primary, tertiary, light)
            }
        }
    }
}

/** Height of the page indicator and the Back/Next buttons under the pages, and of the title and text under a picture. */
private const val LandscapeButtonsReserveDp = 150 + 32
private const val LandscapeTextReserveDp = 132

private class OnboardingSceneRenderer(private val scene: OnboardingScene) {
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeCap = Paint.Cap.ROUND; strokeJoin = Paint.Join.ROUND }
    private val text = Paint(Paint.ANTI_ALIAS_FLAG).apply { typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD); textAlign = Paint.Align.CENTER }
    private val path = Path()
    private val path2 = Path()
    private val rect = RectF()
    private var d = 1f
    private var light = false

    fun draw(c: Canvas, w: Float, h: Float, t: Float, density: Float, primary: Int, tertiary: Int, light: Boolean = false) {
        d = density
        this.light = light
        when (scene) {
            OnboardingScene.Vita -> vita(c, w, h, t, primary, tertiary)
            OnboardingScene.Games -> games(c, w, h, t, primary, tertiary)
            OnboardingScene.Catalog -> catalog(c, w, h, t, primary)
            OnboardingScene.Pro -> pro(c, w, h, t, primary)
        }
    }

    // ---- shared bits ----

    /** Marks drawn straight on the stage: white on the dark stage, deep slate on the light one. */
    private fun ink(alpha: Float): Int = withAlpha(if (light) 0xFF334155.toInt() else 0xFFFFFFFF.toInt(), alpha)

    private fun backdrop(c: Canvas, w: Float, h: Float, accent: Int) {
        fill.color = 0xFF000000.toInt()
        fill.shader = if (light) {
            LinearGradient(0f, 0f, 0f, h, mix(0xFFF8FAFD.toInt(), accent, 0.10f), 0xFFE6ECF4.toInt(), Shader.TileMode.CLAMP)
        } else {
            LinearGradient(0f, 0f, 0f, h, mix(0xFF0B0E16.toInt(), accent, 0.22f), 0xFF06070B.toInt(), Shader.TileMode.CLAMP)
        }
        c.drawRect(0f, 0f, w, h, fill)
        fill.color = 0xFF000000.toInt()
        fill.shader = RadialGradient(w * 0.5f, h * 0.35f, max(w, h) * 0.6f, withAlpha(accent, if (light) 0.16f else 0.28f), 0, Shader.TileMode.CLAMP)
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = null
    }

    private fun star(p: Path, cx: Float, cy: Float, outer: Float, inner: Float, points: Int, rot: Float) {
        p.reset()
        for (i in 0 until points * 2) {
            val r = if (i % 2 == 0) outer else inner
            val a = rot - PI.toFloat() / 2 + i * PI.toFloat() / points
            val x = cx + cos(a) * r
            val y = cy + sin(a) * r
            if (i == 0) p.moveTo(x, y) else p.lineTo(x, y)
        }
        p.close()
    }

    private fun sparkle(c: Canvas, cx: Float, cy: Float, r: Float, color: Int) {
        star(path2, cx, cy, r, r * 0.28f, 4, 0f)
        // A white sparkle would vanish on the light stage; it becomes a slate one with the same alpha.
        fill.color = if (light && (color and 0xFFFFFF) == 0xFFFFFF) ink(((color ushr 24) and 0xFF) / 255f) else color
        c.drawPath(path2, fill)
    }

    private fun lerp(a: Float, b: Float, f: Float) = a + (b - a) * f

    private fun glow(c: Canvas, x: Float, y: Float, r: Float, color: Int, alpha: Float) {
        fill.color = 0xFF000000.toInt()
        fill.shader = RadialGradient(x, y, r, withAlpha(color, alpha), 0, Shader.TileMode.CLAMP)
        c.drawCircle(x, y, r, fill)
        fill.shader = null
    }

    /** A glossy round icon bubble. */
    private fun orb(c: Canvas, x: Float, y: Float, r: Float, color: Int) {
        fill.color = 0xFF000000.toInt()
        fill.shader = RadialGradient(
            x - r * 0.35f, y - r * 0.4f, r * 1.5f,
            intArrayOf(mix(color, 0xFFFFFFFF.toInt(), 0.55f), color, mix(color, 0xFF000000.toInt(), 0.5f)),
            floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP
        )
        c.drawCircle(x, y, r, fill)
        fill.shader = null
        stroke.color = withAlpha(0xFFFFFFFF.toInt(), 0.35f)
        stroke.strokeWidth = 1f * d
        c.drawCircle(x, y, r - 0.5f * d, stroke)
    }

    // ---- Vita: an oval handheld whose screen floats round app bubbles, touches ripple, the rear pad flashes ----

    private fun vita(c: Canvas, w: Float, h: Float, t: Float, accent: Int, second: Int) {
        backdrop(c, w, h, accent)
        val period = 6f
        val p = (t % period) / period
        val out = 1f - ease(((p - 0.92f) / 0.08f).coerceIn(0f, 1f))
        val glide = ease((p / 0.18f).coerceIn(0f, 1f)) * out
        val power = ((p - 0.16f) / 0.12f).coerceIn(0f, 1f) * out
        val cx = w / 2
        val cy = h * 0.5f
        val bw = w * 0.78f
        val bh = bw * 0.4f
        // Floor glow.
        glow(c, cx, cy + bh * 0.62f, bw * 0.55f, accent, 0.12f + 0.2f * power)
        // Rear touch pad, peeking out behind the body and flashing once.
        val flash = max(0f, sin(((p - 0.58f) / 0.2f).coerceIn(0f, 1f) * PI.toFloat()))
        if (glide > 0f) {
            rect.set(cx - bw * 0.2f, cy - bh * 0.5f - h * 0.07f, cx + bw * 0.42f, cy + bh * 0.25f)
            fill.color = withAlpha(accent, (0.05f + 0.3f * flash) * glide)
            c.drawRoundRect(rect, 12 * d, 12 * d, fill)
            stroke.color = withAlpha(accent, (0.2f + 0.7f * flash) * glide)
            stroke.strokeWidth = 1.4f * d
            c.drawRoundRect(rect, 12 * d, 12 * d, stroke)
            fill.color = ink((0.1f + 0.5f * flash) * glide)
            for (gx in 1..9) for (gy in 0..2) {
                c.drawCircle(rect.left + rect.width() * gx / 10f, rect.top + rect.height() * (0.18f + gy * 0.14f), 1.1f * d, fill)
            }
        }
        // The handheld.
        c.saveLayerAlpha(0f, 0f, w, h, (glide * 255).toInt())
        c.translate(cx, cy + (1f - glide) * h * 0.1f)
        val sc = 0.9f + 0.1f * glide
        c.scale(sc, sc)
        rect.set(-bw / 2, -bh / 2, bw / 2, bh / 2)
        path.reset()
        path.addRoundRect(rect, bh * 0.42f, bh * 0.42f, Path.Direction.CW)
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(0f, -bh / 2, 0f, bh / 2, 0xFF2B3040.toInt(), 0xFF141821.toInt(), Shader.TileMode.CLAMP)
        c.drawPath(path, fill)
        fill.shader = null
        stroke.color = withAlpha(accent, 0.35f + 0.5f * power)
        stroke.strokeWidth = 1.6f * d
        c.drawPath(path, stroke)
        // Screen.
        val sl = -bw * 0.29f
        val sr = bw * 0.29f
        val st = -bh * 0.4f
        val sb = bh * 0.4f
        val sw = sr - sl
        val sh = sb - st
        rect.set(sl - 2 * d, st - 2 * d, sr + 2 * d, sb + 2 * d)
        fill.color = 0xFF05070B.toInt()
        c.drawRoundRect(rect, 8 * d, 8 * d, fill)
        rect.set(sl, st, sr, sb)
        c.save()
        path2.reset()
        path2.addRoundRect(rect, 6 * d, 6 * d, Path.Direction.CW)
        c.clipPath(path2)
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(0f, st, 0f, sb, mix(0xFF0A1A2A.toInt(), accent, 0.5f), 0xFF06101A.toInt(), Shader.TileMode.CLAMP)
        c.drawRect(rect, fill)
        fill.shader = null
        glow(c, 0f, sh * 0.1f, sw * 0.45f, accent, 0.3f)
        // Two soft wallpaper ribbons.
        for (k in 0..1) {
            path.reset()
            for (i in 0..24) {
                val x = sl + sw * i / 24f
                val y = st + sh * (0.35f + 0.3f * k) + sin(i * 0.5f + t * (0.8f + 0.3f * k) + k * 2f) * sh * 0.07f
                if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
            }
            stroke.color = withAlpha(if (k == 0) accent else second, 0.22f)
            stroke.strokeWidth = 3f * d
            c.drawPath(path, stroke)
        }
        // Floating bubbles; one is tapped at a time.
        val tapRate = 1.1f
        val tapIndex = floor(t * tapRate).toInt()
        val u = t * tapRate - floor(t * tapRate)
        val target = (tapIndex * 4 + 1) % 9
        var tx = 0f
        var ty = 0f
        var tr = 0f
        for (i in 0 until 9) {
            val frac = (t * 0.06f * (0.6f + 0.4f * (i % 3) / 2f) + i * 0.113f) % 1f
            val r = sh * (0.13f + 0.04f * (i % 3))
            val x = sl + sw * (0.08f + 0.84f * ((i * 0.381f) % 1f)) + sin(t * 0.8f + i * 1.7f) * sw * 0.03f
            val y = sb + r - frac * (sh + 2 * r)
            val boost = if (i == target) 1f + 0.22f * sin(u * PI.toFloat()) else 1f
            orb(c, x, y, r * boost, coverPalettes[(i % 8) * 2])
            if (i == target) { tx = x; ty = y; tr = r }
        }
        // Touch ripple and the fingertip.
        stroke.color = withAlpha(0xFFFFFFFF.toInt(), (1f - u) * 0.9f)
        stroke.strokeWidth = 2f * d
        c.drawCircle(tx, ty, tr * (0.5f + 1.5f * u), stroke)
        fill.color = withAlpha(0xFFFFFFFF.toInt(), 0.4f * (1f - u))
        c.drawCircle(tx, ty, tr * 0.35f, fill)
        // Screen off until the boot.
        fill.color = withAlpha(0xFF000000.toInt(), 1f - power)
        c.drawRect(rect, fill)
        // Boot ring.
        val boot = ((p - 0.16f) / 0.14f).coerceIn(0f, 1f)
        if (boot in 0.01f..0.99f) {
            stroke.color = withAlpha(0xFFFFFFFF.toInt(), (1f - boot) * 0.8f)
            stroke.strokeWidth = 3f * d
            c.drawCircle(0f, 0f, sh * (0.15f + 0.9f * boot), stroke)
        }
        c.restore()
        // Glass reflection.
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(sl, st, sl + sw * 0.5f, sb, 0x1FFFFFFF, 0, Shader.TileMode.CLAMP)
        c.drawRoundRect(rect, 6 * d, 6 * d, fill)
        fill.shader = null
        // Controls: d-pad and stick on the left, face buttons and stick on the right.
        val lx = -bw * 0.405f
        val rx = bw * 0.405f
        val a = bh * 0.05f
        fill.color = 0xFF0E1118.toInt()
        rect.set(lx - a * 2.6f, -bh * 0.17f - a, lx + a * 2.6f, -bh * 0.17f + a)
        c.drawRoundRect(rect, a * 0.5f, a * 0.5f, fill)
        rect.set(lx - a, -bh * 0.17f - a * 2.6f, lx + a, -bh * 0.17f + a * 2.6f)
        c.drawRoundRect(rect, a * 0.5f, a * 0.5f, fill)
        val colors = intArrayOf(0xFF4ADE80.toInt(), 0xFFF87171.toInt(), 0xFF60A5FA.toInt(), 0xFFFACC15.toInt())
        val pos = arrayOf(floatArrayOf(0f, -1f), floatArrayOf(1f, 0f), floatArrayOf(0f, 1f), floatArrayOf(-1f, 0f))
        val beat = t * 1.8f
        val active = floor(beat).toInt() % 4
        val k = beat - floor(beat)
        for (i in 0 until 4) {
            val bx = rx + pos[i][0] * bh * 0.085f
            val by = -bh * 0.17f + pos[i][1] * bh * 0.085f
            val lit = power > 0.5f && i == active && k < 0.5f
            fill.color = if (lit) colors[i] else withAlpha(colors[i], 0.3f + 0.25f * power)
            c.drawCircle(bx, by, bh * (if (lit) 0.04f else 0.045f), fill)
        }
        for (side in 0..1) {
            val sx = if (side == 0) lx else rx
            val wob = power * bh * 0.025f
            val ox = sin(t * (if (side == 0) 2.1f else 1.6f)) * wob
            val oy = cos(t * (if (side == 0) 1.7f else 2.4f)) * wob
            fill.color = 0xFF0E1118.toInt()
            c.drawCircle(sx, bh * 0.2f, bh * 0.115f, fill)
            fill.color = 0xFF3A4152.toInt()
            c.drawCircle(sx + ox, bh * 0.2f + oy, bh * 0.08f, fill)
        }
        c.restore()
    }

    // ---- Games: package boxes leave a folder, turn into round icon bubbles and settle into a grid ----

    private fun games(c: Canvas, w: Float, h: Float, t: Float, accent: Int, second: Int) {
        backdrop(c, w, h, accent)
        val period = 7f
        val p = (t % period) / period
        val out = 1f - ease(((p - 0.93f) / 0.07f).coerceIn(0f, 1f))
        val cols = 4
        val rows = 2
        val pitch = min(w * 0.56f / cols, h * 0.66f / rows)
        val gx0 = w * 0.67f - pitch * (cols - 1) / 2f
        val gy0 = h * 0.5f - pitch * (rows - 1) / 2f
        val r = pitch * 0.37f
        // Folder on the left.
        val fx = w * 0.17f
        val fy = h * 0.58f
        val fw = w * 0.2f
        val fh = fw * 0.72f
        val lid = max(0f, sin(((p * 8f) % 1f) * PI.toFloat()))
        glow(c, fx, fy, fw * 0.9f, accent, 0.18f + 0.2f * lid)
        rect.set(fx - fw / 2, fy - fh / 2, fx + fw / 2, fy + fh / 2)
        fill.color = mix(0xFF1B2230.toInt(), accent, 0.35f)
        c.drawRoundRect(rect, 8 * d, 8 * d, fill)
        rect.set(fx - fw / 2, fy - fh / 2 - fh * 0.1f, fx - fw * 0.05f, fy - fh * 0.3f)
        c.drawRoundRect(rect, 5 * d, 5 * d, fill)
        // Boxes in flight and bubbles at rest (drawn between the folder's back and its front flap).
        val sel = 5
        for (i in 0 until cols * rows) {
            val col = i % cols
            val row = i / cols
            val ex = gx0 + col * pitch
            val ey = gy0 + row * pitch
            val start = 0.05f + i * 0.07f
            val q = ((p - start) / 0.2f).coerceIn(0f, 1f)
            if (q <= 0f) continue
            val e = ease(q)
            val sx = fx
            val sy = fy - fh * 0.1f
            val mx = (sx + ex) / 2
            val my = min(sy, ey) - h * 0.28f
            val x = bez(sx, mx, ex, e)
            val y = bez(sy, my, ey, e)
            val settle = ((p - start - 0.2f) / 0.07f).coerceIn(0f, 1f)
            var size = lerp(r * 0.55f, r, e) * (1f + 0.1f * sin(settle * PI.toFloat()))
            var glowSel = 0f
            if (i == sel && p > 0.62f && p < 0.93f) {
                glowSel = ease(((p - 0.62f) / 0.06f).coerceIn(0f, 1f))
                size *= 1f + 0.1f * glowSel + 0.04f * sin(t * 5f) * glowSel
            }
            val color = coverPalettes[(i % 8) * 2]
            c.save()
            c.translate(x, y)
            c.rotate((1f - e) * 35f)
            c.scale(out, out)
            if (glowSel > 0f) {
                glow(c, 0f, 0f, size * 2.2f, accent, 0.5f * glowSel)
                stroke.color = withAlpha(accent, glowSel)
                stroke.strokeWidth = 2.4f * d
                c.drawCircle(0f, 0f, size + 4 * d, stroke)
            }
            rect.set(-size, -size, size, size)
            val corner = lerp(size * 0.22f, size, e)
            fill.color = 0xFF000000.toInt()
            fill.shader = LinearGradient(0f, -size, 0f, size, mix(mix(0xFF9AA6B8.toInt(), color, e), 0xFFFFFFFF.toInt(), 0.35f), mix(0xFF6B7587.toInt(), color, e), Shader.TileMode.CLAMP)
            c.drawRoundRect(rect, corner, corner, fill)
            fill.shader = null
            if (e < 0.85f) {
                // Packing tape on the box.
                fill.color = withAlpha(0xFFFFFFFF.toInt(), 0.5f * (1f - e))
                c.drawRect(-size * 0.14f, -size, size * 0.14f, size, fill)
            } else {
                // A soft highlight and a play mark once it is a bubble.
                fill.color = withAlpha(0xFFFFFFFF.toInt(), 0.22f)
                rect.set(-size * 0.62f, -size * 0.86f, size * 0.1f, -size * 0.38f)
                c.drawOval(rect, fill)
                path.reset()
                path.moveTo(-size * 0.18f, -size * 0.28f)
                path.lineTo(size * 0.38f, size * 0.02f)
                path.lineTo(-size * 0.18f, size * 0.32f)
                path.close()
                fill.color = withAlpha(0xFFFFFFFF.toInt(), 0.85f)
                c.drawPath(path, fill)
            }
            stroke.color = withAlpha(0xFFFFFFFF.toInt(), 0.35f * e)
            stroke.strokeWidth = 1f * d
            c.drawRoundRect(rect.apply { set(-size, -size, size, size) }, corner, corner, stroke)
            c.restore()
        }
        // Front flap of the folder.
        rect.set(fx - fw / 2, fy - fh * 0.28f, fx + fw / 2, fy + fh / 2)
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(0f, rect.top, 0f, rect.bottom, mix(0xFF2A3446.toInt(), accent, 0.5f), mix(0xFF1B2230.toInt(), accent, 0.25f), Shader.TileMode.CLAMP)
        c.drawRoundRect(rect, 8 * d, 8 * d, fill)
        fill.shader = null
        stroke.color = withAlpha(0xFFFFFFFF.toInt(), 0.25f)
        stroke.strokeWidth = 1f * d
        c.drawRoundRect(rect, 8 * d, 8 * d, stroke)
        // Sparkle on the picked bubble.
        if (p > 0.66f && p < 0.92f) {
            val ex = gx0 + (sel % cols) * pitch
            val ey = gy0 + (sel / cols) * pitch
            for (k in 0 until 3) {
                val ang = t * 1.4f + k * 2.1f
                sparkle(c, ex + cos(ang) * r * 1.5f, ey + sin(ang) * r * 1.5f, (2.5f + 2f * abs(sin(t * 3f + k))) * d, withAlpha(0xFFFFFFFF.toInt(), 0.9f))
            }
        }
    }

    // ---- Catalog: a detail card with a cover and a playing trailer, a screenshot strip scrolling under it ----

    /** A small landscape picture that scrolls: hills, a skyline or waves, picked by [seed]. */
    private fun shot(c: Canvas, x: Float, y: Float, sw: Float, sh: Float, seed: Int, t: Float, accent: Int) {
        val i = ((seed % 8) + 8) % 8
        val light = coverPalettes[i * 2]
        val dark = coverPalettes[i * 2 + 1]
        c.save()
        rect.set(x, y, x + sw, y + sh)
        path.reset()
        path.addRoundRect(rect, 5 * d, 5 * d, Path.Direction.CW)
        c.clipPath(path)
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(x, y, x, y + sh, mix(dark, light, 0.5f), dark, Shader.TileMode.CLAMP)
        c.drawRect(rect, fill)
        fill.shader = null
        fill.color = withAlpha(0xFFFFFFFF.toInt(), 0.85f)
        c.drawCircle(x + sw * 0.72f, y + sh * 0.3f, sh * 0.13f, fill)
        val kind = ((seed % 3) + 3) % 3
        val off = t * sw * 0.25f
        fill.color = withAlpha(0xFF05080C.toInt(), 0.85f)
        path2.reset()
        path2.moveTo(x, y + sh)
        when (kind) {
            0 -> for (k in 0..16) {
                val px = x + sw * k / 16f
                path2.lineTo(px, y + sh * (0.68f + 0.12f * sin((px + off) / sw * 9f) + 0.06f * sin((px + off) / sw * 23f)))
            }
            1 -> {
                var px = x - (off % (sw * 0.2f))
                var n = floor(off / (sw * 0.2f)).toInt()
                while (px < x + sw + sw * 0.2f) {
                    val bh = sh * (0.18f + 0.2f * (((n * 37) % 5) / 4f))
                    path2.lineTo(px, y + sh - bh)
                    path2.lineTo(px + sw * 0.2f, y + sh - bh)
                    px += sw * 0.2f
                    n++
                }
            }
            else -> for (k in 0..16) {
                val px = x + sw * k / 16f
                path2.lineTo(px, y + sh * (0.74f + 0.05f * sin((px + off * 2f) / sw * 14f)))
            }
        }
        path2.lineTo(x + sw, y + sh)
        path2.close()
        c.drawPath(path2, fill)
        c.restore()
    }

    private fun catalog(c: Canvas, w: Float, h: Float, t: Float, accent: Int) {
        backdrop(c, w, h, accent)
        val period = 6f
        val p = (t % period) / period
        // Detail card.
        val cl = w * 0.06f
        val cr = w * 0.94f
        val ct = h * 0.08f
        val cb = h * 0.6f
        rect.set(cl, ct, cr, cb)
        fill.color = 0xE61A1E29.toInt()
        c.drawRoundRect(rect, 12 * d, 12 * d, fill)
        stroke.color = withAlpha(0xFFFFFFFF.toInt(), 0.18f)
        stroke.strokeWidth = 1f * d
        c.drawRoundRect(rect, 12 * d, 12 * d, stroke)
        // Cover, floating a little.
        val pad = (cb - ct) * 0.09f
        val coverH = (cb - ct) - pad * 2
        val coverW = coverH * 0.72f
        val bob = sin(t * 1.6f) * 1.5f * d
        coverArt(c, cl + pad, ct + pad + bob, coverW, coverH, 3, t)
        // Title, rating, chips.
        val tx = cl + pad * 2 + coverW
        val textW = (cr - tx - pad) * 0.38f
        fill.color = 0xD9FFFFFF.toInt()
        rect.set(tx, ct + pad, tx + textW * 0.85f, ct + pad + coverH * 0.11f)
        c.drawRoundRect(rect, 3 * d, 3 * d, fill)
        fill.color = 0x59FFFFFF
        rect.set(tx, ct + pad + coverH * 0.2f, tx + textW * 0.55f, ct + pad + coverH * 0.27f)
        c.drawRoundRect(rect, 3 * d, 3 * d, fill)
        for (k in 0 until 5) {
            val lit = ((p * 7f) - k).coerceIn(0f, 1f)
            star(path2, tx + coverH * 0.07f + k * coverH * 0.15f, ct + pad + coverH * 0.43f, coverH * 0.065f, coverH * 0.03f, 5, 0f)
            fill.color = mix(0xFF3A4152.toInt(), 0xFFFFC94A.toInt(), min(1f, lit))
            c.drawPath(path2, fill)
        }
        for (k in 0 until 3) {
            rect.set(tx + k * textW * 0.36f, ct + pad + coverH * 0.62f, tx + k * textW * 0.36f + textW * 0.3f, ct + pad + coverH * 0.77f)
            fill.color = withAlpha(accent, 0.28f)
            c.drawRoundRect(rect, 4 * d, 4 * d, fill)
        }
        fill.color = 0x40FFFFFF
        rect.set(tx, ct + pad + coverH * 0.86f, tx + textW * 1.0f, ct + pad + coverH * 0.92f)
        c.drawRoundRect(rect, 2 * d, 2 * d, fill)
        // Trailer thumbnail with a moving scene, a progress bar and a play icon.
        val vl = tx + textW + pad
        val vr = cr - pad
        val vt = ct + pad
        val vb = cb - pad
        shot(c, vl, vt, vr - vl, vb - vt, 1, t * 1.6f, accent)
        val bw = vr - vl
        rect.set(vl + bw * 0.06f, vb - (vb - vt) * 0.14f, vr - bw * 0.06f, vb - (vb - vt) * 0.1f)
        fill.color = 0x66FFFFFF
        c.drawRoundRect(rect, 2 * d, 2 * d, fill)
        rect.right = rect.left + (vr - vl - bw * 0.12f) * p
        fill.color = accent
        c.drawRoundRect(rect, 2 * d, 2 * d, fill)
        c.drawCircle(rect.right, (rect.top + rect.bottom) / 2, 3.2f * d, fill)
        val vcx = (vl + vr) / 2
        val vcy = vt + (vb - vt) * 0.42f
        val big = 1f - ease(((p - 0.12f) / 0.1f).coerceIn(0f, 1f))
        val pr = (vb - vt) * (0.13f + 0.1f * big)
        fill.color = withAlpha(0xFF000000.toInt(), 0.45f)
        c.drawCircle(vcx, vcy, pr * 1.3f, fill)
        path.reset()
        path.moveTo(vcx - pr * 0.4f, vcy - pr * 0.6f)
        path.lineTo(vcx + pr * 0.7f, vcy)
        path.lineTo(vcx - pr * 0.4f, vcy + pr * 0.6f)
        path.close()
        fill.color = withAlpha(0xFFFFFFFF.toInt(), 0.45f + 0.5f * big)
        c.drawPath(path, fill)
        // Screenshot strip, scrolling.
        val shotW = w * 0.28f
        val shotH = h * 0.27f
        val gap = w * 0.03f
        val pitch = shotW + gap
        val travel = t * shotW * 0.45f
        val first = floor(travel / pitch).toInt()
        val shift = travel - first * pitch
        for (k in 0..4) {
            val idx = first + k
            val x = w * 0.06f + k * pitch - shift
            val y = h * 0.69f
            shot(c, x, y, shotW, shotH, idx * 5 + 2, t + idx, accent)
            stroke.color = ink(0.25f)
            stroke.strokeWidth = 1f * d
            rect.set(x, y, x + shotW, y + shotH)
            c.drawRoundRect(rect, 5 * d, 5 * d, stroke)
        }
    }

    private fun bez(a: Float, b: Float, c: Float, q: Float) = (1 - q) * (1 - q) * a + 2 * (1 - q) * q * b + q * q * c

    // ---- Cover art shared by the scenes ----

    private val coverPalettes = intArrayOf(
        0xFFF97316.toInt(), 0xFF7C2D12.toInt(),
        0xFF22D3EE.toInt(), 0xFF0E3A5B.toInt(),
        0xFFA3E635.toInt(), 0xFF1A3B1F.toInt(),
        0xFFF43F5E.toInt(), 0xFF3B0A1A.toInt(),
        0xFFFACC15.toInt(), 0xFF3D2A05.toInt(),
        0xFF38BDF8.toInt(), 0xFF101C3A.toInt(),
        0xFF86EFAC.toInt(), 0xFF123524.toInt(),
        0xFF2DD4BF.toInt(), 0xFF0B2E2B.toInt()
    )

    private fun heart(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        path.reset()
        path.moveTo(x, y + s * 0.9f)
        path.cubicTo(x - s * 1.4f, y - s * 0.1f, x - s * 0.6f, y - s * 1.1f, x, y - s * 0.35f)
        path.cubicTo(x + s * 0.6f, y - s * 1.1f, x + s * 1.4f, y - s * 0.1f, x, y + s * 0.9f)
        path.close()
        fill.color = color
        c.drawPath(path, fill)
        stroke.color = 0xFFFFFFFF.toInt()
        stroke.strokeWidth = 1.4f * d
        c.drawPath(path, stroke)
    }

    private fun coverArt(c: Canvas, x: Float, y: Float, cw: Float, ch: Float, seed: Int, t: Float) {
        val i = ((seed % 8) + 8) % 8
        val light = coverPalettes[i * 2]
        val dark = coverPalettes[i * 2 + 1]
        c.save()
        rect.set(x, y, x + cw, y + ch)
        path.reset()
        path.addRoundRect(rect, 6 * d, 6 * d, Path.Direction.CW)
        c.clipPath(path)
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(x, y, x, y + ch, dark, mix(dark, light, 0.55f), Shader.TileMode.CLAMP)
        c.drawRect(rect, fill)
        fill.shader = null
        val cx = x + cw / 2
        when (((seed * 5 / 3) % 3 + 3) % 3) {
            0 -> { // sun over hills
                fill.color = light
                c.drawCircle(cx, y + ch * 0.42f, cw * 0.24f, fill)
                fill.color = withAlpha(dark, 0.95f)
                path2.reset()
                path2.moveTo(x, y + ch * 0.72f)
                path2.lineTo(x + cw * 0.35f, y + ch * 0.5f)
                path2.lineTo(x + cw * 0.6f, y + ch * 0.66f)
                path2.lineTo(x + cw * 0.85f, y + ch * 0.52f)
                path2.lineTo(x + cw, y + ch * 0.62f)
                path2.lineTo(x + cw, y + ch)
                path2.lineTo(x, y + ch)
                path2.close()
                c.drawPath(path2, fill)
            }
            1 -> { // speed stripes
                stroke.color = withAlpha(light, 0.9f)
                stroke.strokeWidth = ch * 0.035f
                for (k in 0 until 4) {
                    val yy = y + ch * (0.35f + k * 0.09f)
                    c.drawLine(x - cw * 0.1f + k * cw * 0.08f, yy + cw * 0.2f, x + cw * 1.1f, yy - cw * 0.25f, stroke)
                }
            }
            else -> { // emblem
                fill.color = light
                star(path2, cx, y + ch * 0.5f, cw * 0.28f, cw * 0.12f, 6, t * 0.4f)
                c.drawPath(path2, fill)
                stroke.color = withAlpha(light, 0.5f)
                stroke.strokeWidth = 1.2f * d
                c.drawCircle(cx, y + ch * 0.5f, cw * 0.36f, stroke)
            }
        }
        // Header band and a title strip, like a boxed game.
        fill.color = 0xE6101114.toInt()
        c.drawRect(x, y, x + cw, y + ch * 0.1f, fill)
        fill.color = 0x40FFFFFF
        c.drawRect(x + cw * 0.08f, y + ch * 0.035f, x + cw * 0.36f, y + ch * 0.065f, fill)
        fill.color = 0xD9FFFFFF.toInt()
        rect.set(x + cw * 0.12f, y + ch * 0.8f, x + cw * 0.88f, y + ch * 0.86f)
        c.drawRoundRect(rect, 2 * d, 2 * d, fill)
        fill.color = 0x80FFFFFF.toInt()
        rect.set(x + cw * 0.25f, y + ch * 0.89f, x + cw * 0.75f, y + ch * 0.92f)
        c.drawRoundRect(rect, 2 * d, 2 * d, fill)
        c.restore()
    }

    // ---- Pro: a golden star with turning rays, a shine sweeping over it and sparkles in orbit ----

    private fun pro(c: Canvas, w: Float, h: Float, t: Float, accent: Int) {
        backdrop(c, w, h, accent)
        val cx = w / 2
        val cy = h / 2
        val gold = 0xFFFFC94A.toInt()
        // Rays.
        c.save()
        c.rotate(t * 12f, cx, cy)
        fill.color = if (light) withAlpha(0xFFF59E0B.toInt(), 0.14f) else withAlpha(gold, 0.08f)
        val rayLen = max(w, h)
        for (k in 0 until 12) {
            val a = k * (PI.toFloat() / 6)
            path.reset()
            path.moveTo(cx, cy)
            path.lineTo(cx + cos(a - 0.11f) * rayLen, cy + sin(a - 0.11f) * rayLen)
            path.lineTo(cx + cos(a + 0.11f) * rayLen, cy + sin(a + 0.11f) * rayLen)
            path.close()
            c.drawPath(path, fill)
        }
        c.restore()
        fill.color = 0xFF000000.toInt()
        fill.shader = RadialGradient(cx, cy, h * 0.5f, withAlpha(gold, 0.35f), 0, Shader.TileMode.CLAMP)
        c.drawCircle(cx, cy, h * 0.5f, fill)
        fill.shader = null
        // Star.
        val pulse = 1f + 0.04f * sin(t * 2.4f)
        val r = h * 0.3f * pulse
        star(path, cx, cy, r, r * 0.46f, 5, 0f)
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(cx, cy - r, cx, cy + r, 0xFFFFE08A.toInt(), 0xFFF59E0B.toInt(), Shader.TileMode.CLAMP)
        c.drawPath(path, fill)
        fill.shader = null
        // The pale rim would melt into the light stage; there it is a deeper amber.
        stroke.color = if (light) 0xFFD97706.toInt() else 0xFFFFF3C4.toInt()
        stroke.strokeWidth = 2f * d
        c.drawPath(path, stroke)
        // Shine.
        c.save()
        c.clipPath(path)
        val sweep = ((t * 0.45f) % 1.6f) - 0.3f
        val bx = cx - r * 1.4f + sweep * r * 2.8f
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(bx - r * 0.3f, 0f, bx + r * 0.3f, 0f, intArrayOf(0, 0xB3FFFFFF.toInt(), 0), null, Shader.TileMode.CLAMP)
        c.save()
        c.skew(-0.35f, 0f)
        c.drawRect(bx - r * 0.3f + cy * 0.35f, cy - r, bx + r * 0.3f + cy * 0.35f, cy + r, fill)
        c.restore()
        fill.shader = null
        c.restore()
        // Orbiting sparkles.
        for (k in 0 until 7) {
            val a = t * 0.7f + k * (2 * PI.toFloat() / 7)
            val ox = cx + cos(a) * w * 0.36f
            val oy = cy + sin(a) * h * 0.36f
            val tw = 0.5f + 0.5f * sin(t * 3f + k * 1.3f)
            sparkle(c, ox, oy, (2.5f + 3.5f * tw) * d, withAlpha(if (k % 2 == 0) (if (light) 0xFFF59E0B.toInt() else gold) else 0xFFFFFFFF.toInt(), 0.5f + 0.5f * tw))
        }
    }

    private fun ease(x: Float) = x * x * (3f - 2f * x)

    private fun withAlpha(color: Int, alpha: Float): Int =
        (((color ushr 24) * alpha.coerceIn(0f, 1f)).toInt() shl 24) or (color and 0xFFFFFF)

    private fun mix(a: Int, b: Int, f: Float): Int {
        fun ch(s: Int) = (((a shr s) and 0xFF) * (1f - f) + ((b shr s) and 0xFF) * f).toInt() shl s
        return (0xFF shl 24) or ch(16) or ch(8) or ch(0)
    }
}
