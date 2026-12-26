// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Bitmap
import android.graphics.BitmapShader
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Shader
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.common.helppreview.EmuKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.EmuKit.BLUE
import com.sbro.emucorev.ui.common.helppreview.EmuKit.CORAL
import com.sbro.emucorev.ui.common.helppreview.EmuKit.GOLD
import com.sbro.emucorev.ui.common.helppreview.EmuKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.EmuKit.INK
import com.sbro.emucorev.ui.common.helppreview.EmuKit.MUTED
import com.sbro.emucorev.ui.common.helppreview.EmuKit.SURFACE_HI
import com.sbro.emucorev.ui.common.helppreview.EmuKit.TEAL
import com.sbro.emucorev.ui.common.helppreview.EmuKit.alpha
import com.sbro.emucorev.ui.common.helppreview.EmuKit.ease
import com.sbro.emucorev.ui.common.helppreview.EmuKit.fill
import com.sbro.emucorev.ui.common.helppreview.EmuKit.frac
import com.sbro.emucorev.ui.common.helppreview.EmuKit.hash
import com.sbro.emucorev.ui.common.helppreview.EmuKit.path
import com.sbro.emucorev.ui.common.helppreview.EmuKit.rect
import com.sbro.emucorev.ui.common.helppreview.EmuKit.sideX
import com.sbro.emucorev.ui.common.helppreview.EmuKit.stroke
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

private val PLAIN = SceneOptions()
private val CLOCK = Array(60) { "0:" + (if (it < 10) "0" else "") + it }
private val TENTHS = Array(100) { "${it / 10}.${it % 10}" }

/** Black over the picture, for fades between phases. */
private fun fade(c: Canvas, w: Float, h: Float, a: Float) {
    if (a <= 0.005f) return
    fill.style = Paint.Style.FILL
    fill.color = alpha(0xFF000000.toInt(), a)
    c.drawRect(0f, 0f, w, h, fill)
}

/**
 * EE timing hack: off, a game with a timing problem freezes for a moment and then flickers with corrupted
 * bands and blocks; on, it plays smoothly. A small strip shows EE events and DMA transfers out of step or in step.
 */
internal val eeTimingHackPreview = CustomPreview(
    drawer = { c, w, h, t, after, scene, _ ->
        val u = h / 100f
        if (after) {
            scene.draw(c, w, h, t, PLAIN)
        } else {
            val period = 2.6f
            val freezeAt = 1.5f
            val freezeLen = 0.4f
            val k = floor(t / period)
            val local = t - k * period
            val st = k * (period - freezeLen) + min(local, freezeAt) + max(0f, local - freezeAt - freezeLen)
            scene.draw(c, w, h, st, PLAIN)
            if (local in freezeAt..(freezeAt + freezeLen + 0.25f)) {
                val g = floor(t * 24f).toInt()
                // Bands of the picture slipped sideways, then blocks of garbage texture.
                for (b in 0 until 3) {
                    val y0 = h * hash(g * 3 + b)
                    val bh = h * (0.03f + 0.07f * hash(g * 5 + b))
                    c.save()
                    c.clipRect(0f, y0, w, y0 + bh)
                    c.translate((hash(g * 7 + b) - 0.5f) * w * 0.16f, 0f)
                    scene.draw(c, w, h, st - 0.4f, PLAIN)
                    c.restore()
                }
                fill.style = Paint.Style.FILL
                for (b in 0 until 6) {
                    val bx = w * hash(g * 11 + b)
                    val by = h * hash(g * 13 + b)
                    fill.color = alpha(if (b % 2 == 0) 0xFF39E07A.toInt() else 0xFFE0396B.toInt(), 0.75f)
                    c.drawRect(bx, by, bx + w * 0.08f * (0.4f + hash(b + g)), by + h * 0.05f, fill)
                }
                if (g % 4 == 0) fade(c, w, h, 0.75f)
            }
        }
        // EE events (top) and DMA transfers (bottom): out of step with coral links, or locked together in green.
        val cx = sideX(w, after)
        val cy = h * 0.31f
        val cw = w * 0.36f
        EmuKit.card(c, cx - cw / 2f, cy - u * 9f, cx + cw / 2f, cy + u * 9f, u)
        val l = cx - cw / 2f + u * 3f
        val r = cx + cw / 2f - u * 3f
        val spacing = (r - l) / 4f
        val phase = frac(t * 0.45f)
        val first = floor(t * 0.45f).toInt()
        c.save()
        c.clipRect(l - u, cy - u * 9f, r + u, cy + u * 9f)
        for (i in 0..5) {
            val x = l + (i - phase) * spacing
            val id = first + i
            val dx = if (after) 0f else spacing * (0.2f + 0.25f * (0.5f + 0.5f * sin(id * 1.7f + t * 0.8f)))
            stroke.color = alpha(if (after) GREEN else CORAL, 0.55f)
            stroke.strokeWidth = u * 0.5f
            c.drawLine(x, cy - u * 3.5f, x + dx, cy + u * 3.5f, stroke)
            EmuKit.glow(c, x, cy - u * 4.5f, u * 1.4f, TEAL)
            EmuKit.glow(c, x + dx, cy + u * 4.5f, u * 1.4f, BLUE)
        }
        c.restore()
    },
    usesScene = true
)

/** Abstract boot intro: glowing towers rising from a dark floor, in rows going into the distance. */
private fun drawIntro(c: Canvas, w: Float, h: Float, lt: Float, u: Float) {
    EmuKit.backdrop(c, w, h)
    val horizon = h * 0.42f
    fill.style = Paint.Style.FILL
    // A glow on the floor under the towers.
    fill.color = 0x103F8FFF
    rect.set(w * 0.2f, horizon + h * 0.2f, w * 0.8f, horizon + h * 0.46f)
    c.drawOval(rect, fill)
    for (row in 2 downTo 0) {
        val d = 1f + row * 0.85f
        val ground = horizon + h * 0.4f / d
        for (j in 0 until 7) {
            val x = w * 0.5f + (j - 3f) * w * 0.15f / d
            val grow = ease(lt / 1.4f - hash(j + row * 7) * 0.6f)
            val hgt = h * (0.12f + 0.26f * hash(j * 3 + row * 11)) * grow / d * (0.92f + 0.08f * sin(lt * 2f + j))
            val tw = w * 0.05f / d
            val a = 0.35f + 0.45f / d
            val top = ground - hgt
            // Soft bloom, a lit front face, a darker side face and a bright cap: little glass prisms.
            fill.color = alpha(0xFF6FA8FF.toInt(), a * 0.07f)
            c.drawRect(x - tw, top - tw * 0.5f, x + tw * 1.4f, ground, fill)
            fill.color = alpha(0xFF7FB2FF.toInt(), a * 0.7f)
            c.drawRect(x - tw / 2f, top, x + tw / 2f, ground, fill)
            fill.color = alpha(0xFF3F6FB8.toInt(), a * 0.8f)
            c.drawRect(x + tw / 2f, top + tw * 0.2f, x + tw * 0.8f, ground, fill)
            fill.color = alpha(0xFFE6F0FF.toInt(), a)
            c.drawRect(x - tw / 2f, top, x + tw / 2f, top + max(u * 0.6f, tw * 0.18f), fill)
        }
    }
    // Drifting motes.
    for (i in 0 until 14) {
        val x = w * hash(i * 3)
        val y = h * (0.9f - frac(lt * 0.12f + hash(i * 5)) * 0.7f)
        fill.color = alpha(0xFFBFD6FF.toInt(), 0.5f)
        c.drawCircle(x, y, u * 0.6f, fill)
    }
}

/** A Vita game card with a progress ring turning over it, scaling in. */
private fun drawDisc(c: Canvas, cx: Float, cy: Float, r: Float, spin: Float, u: Float) {
    if (r <= 0.5f) return
    val hw = r * 0.95f
    val hh = r * 1.2f
    val cut = r * 0.45f
    path.reset()
    path.moveTo(cx - hw, cy - hh)
    path.lineTo(cx + hw - cut, cy - hh)
    path.lineTo(cx + hw, cy - hh + cut)
    path.lineTo(cx + hw, cy + hh)
    path.lineTo(cx - hw, cy + hh)
    path.close()
    fill.color = 0xFF1C2431.toInt()
    c.drawPath(path, fill)
    stroke.color = 0x66FFFFFF
    stroke.strokeWidth = u * 0.5f
    c.drawPath(path, stroke)
    rect.set(cx - r * 0.55f, cy - r * 0.55f, cx + r * 0.55f, cy + r * 0.55f)
    stroke.strokeWidth = r * 0.2f
    stroke.color = alpha(TEAL, 0.7f)
    c.drawArc(rect, spin * 360f, 110f, false, stroke)
    stroke.color = alpha(AMBER, 0.6f)
    c.drawArc(rect, spin * 360f + 180f, 70f, false, stroke)
}

/**
 * Fast boot: off, the console intro (rising towers) and the disc logo play before the game starts; on, the
 * game is up almost at once. A stopwatch shows the time to gameplay.
 */
internal val fastBootPreview = CustomPreview(
    drawer = { c, w, h, t, after, scene, _ ->
        val u = h / 100f
        val loop = 7f
        val lt = t % loop
        val gameAt = if (after) 0.7f else 4f
        val discAt = if (after) 0f else 2.8f
        when {
            lt >= gameAt -> {
                scene.draw(c, w, h, lt - gameAt + 2f, PLAIN)
                fade(c, w, h, 1f - ease((lt - gameAt) / 0.35f))
            }
            lt >= discAt -> {
                EmuKit.backdrop(c, w, h)
                val p = (lt - discAt) / (gameAt - discAt)
                drawDisc(c, w * 0.5f, h * 0.5f, h * 0.2f * ease(p * 3f), lt * 1.5f, u)
                fade(c, w, h, max(0f, (p - 0.8f) / 0.2f))
            }
            else -> drawIntro(c, w, h, lt, u)
        }
        fade(c, w, h, max(1f - lt / 0.2f, (lt - (loop - 0.3f)) / 0.3f))
        val shown = (min(lt, gameAt) * (if (after) 4.3f else 4f)).toInt()
        val started = lt >= gameAt
        EmuKit.readout(c, sideX(w, after), h * 0.3f, CLOCK[shown.coerceIn(0, 59)], null,
            if (!started) INK else if (after) GREEN else AMBER, u, 9f)
    },
    usesScene = true
)

/**
 * Fast CDVD: off, a loading screen with the disc spinning and a progress ring that crawls; on, the same
 * load finishes in a fraction of the time and the game is back. The load time is shown in seconds.
 */
internal val fastCdvdPreview = fastCdvd(centered = false)

/** [fastCdvdPreview], or with the loading screen centred for a side-by-side layout when [centered]. */
internal fun fastCdvd(centered: Boolean) = CustomPreview(
    layout = if (centered) PreviewLayout.SideBySide else PreviewLayout.Split,
    drawer = { c, w, h, t, after, scene, d ->
        val u = h / 100f
        val loop = 6f
        val lt = t % loop
        val loadEnd = if (after) 1.1f else 3.8f
        val cx = if (centered) w / 2f else sideX(w, after)
        if (lt < loadEnd) {
            EmuKit.backdrop(c, w, h)
            val raw = lt / loadEnd
            // Strict disc timing loads in fits and starts.
            val p = if (after) raw else (raw - 0.05f * sin(raw * PI.toFloat() * 4f)).coerceIn(0f, 1f)
            val r = h * 0.14f
            val cy = h * 0.56f
            drawDisc(c, cx, cy, r, lt * (if (after) 3f else 1.2f), u)
            rect.set(cx - r * 1.4f, cy - r * 1.4f, cx + r * 1.4f, cy + r * 1.4f)
            stroke.strokeWidth = u * 1.4f
            stroke.color = 0x22FFFFFF
            c.drawArc(rect, 0f, 360f, false, stroke)
            stroke.color = if (after) TEAL else AMBER
            c.drawArc(rect, -90f, 360f * p, false, stroke)
            EmuKit.label(c, EmuKit.num((p * 100f).roundToInt()), cx + u * 1.5f, cy + r * 2.1f, u * 7f, INK, Paint.Align.RIGHT)
            EmuKit.label(c, "%", cx + u * 2.5f, cy + r * 2.1f, u * 4.5f, MUTED, Paint.Align.LEFT)
            // Data streaming off the disc.
            for (i in 0 until 6) {
                val a = frac(lt * (if (after) 2.4f else 0.9f) + i / 6f)
                val ang = i * 1.1f + lt
                fill.color = alpha(if (after) TEAL else AMBER, 1f - a)
                c.drawCircle(cx + cos(ang) * r * (0.4f + a * 1.6f), cy + sin(ang) * r * (0.4f + a * 1.6f), u * 0.9f, fill)
            }
        } else {
            scene.draw(c, w, h, lt - loadEnd + 1.5f, PLAIN)
            fade(c, w, h, 1f - ease((lt - loadEnd) / 0.3f))
        }
        fade(c, w, h, max(1f - lt / 0.15f, (lt - (loop - 0.25f)) / 0.25f))
        val secs = (min(lt, loadEnd) * 10f).toInt().coerceIn(0, 99)
        EmuKit.readout(c, cx, (GfxKit.badgeTop(d) + 6f * u), TENTHS[secs], "s",
            if (lt < loadEnd) INK else if (after) GREEN else AMBER, u, 8f)
    },
    usesScene = true
)

/**
 * NTSC / PAL frame rate: the game's base refresh rate. A lower rate runs the game slower, a higher one faster;
 * the readout shows the rate in Hz.
 */
internal fun frameRatePreview(lower: Float, higher: Float, lowerText: String, higherText: String) = CustomPreview(
    drawer = { c, w, h, t, after, scene, _ ->
        val u = h / 100f
        val rate = if (after) higher else lower
        scene.draw(c, w, h, t * rate / 60f, PLAIN)
        val cx = sideX(w, after)
        val cy = h * 0.31f
        EmuKit.readout(c, cx + u * 6f, cy, if (after) higherText else lowerText, "Hz", if (after) TEAL else AMBER, u, 9f)
        // A small display glyph whose scan line sweeps at a pace that follows the rate.
        val sx = cx - u * 30f
        rect.set(sx - u * 5f, cy - u * 3.6f, sx + u * 5f, cy + u * 3.6f)
        fill.style = Paint.Style.FILL
        fill.color = 0xD90B121B.toInt()
        c.drawRoundRect(rect, u, u, fill)
        stroke.color = 0x99FFFFFF.toInt()
        stroke.strokeWidth = u * 0.5f
        c.drawRoundRect(rect, u, u, stroke)
        val scan = cy - u * 2.8f + u * 5.6f * frac(t * rate / 40f)
        stroke.color = if (after) TEAL else AMBER
        c.drawLine(sx - u * 4f, scan, sx + u * 4f, scan, stroke)
    },
    usesScene = true,
    labels = R.string.help_preview_less to R.string.help_preview_more
)

/** Fast-forward speed: holding Start runs the game at ×2 or at ×4; the badge shows the multiplier. */
internal val fastForwardPreview = CustomPreview(
    drawer = { c, w, h, t, after, scene, _ ->
        val u = h / 100f
        val k = if (after) 4f else 2f
        scene.draw(c, w, h, t * k, PLAIN)
        val cx = sideX(w, after)
        val cy = h * 0.31f
        EmuKit.readout(c, cx + u * 5f, cy, if (after) "×4" else "×2", null, if (after) TEAL else AMBER, u, 9f)
        val pulse = 0.6f + 0.4f * (0.5f + 0.5f * sin(t * k * 3f))
        EmuKit.fastForward(c, cx - u * 10f, cy, u * 3.6f, alpha(INK, pulse))
    },
    usesScene = true,
    labels = R.string.help_preview_less to R.string.help_preview_more
)

private var scanShader: Shader? = null
private var scanThick = -1
private val scanPaint = Paint()

/** Interlaced look: dark alternate lines that swap every field, so the picture shimmers. */
private fun interlace(c: Canvas, w: Float, h: Float, t: Float) {
    val thick = max(1, (h / 110f).roundToInt())
    if (scanShader == null || scanThick != thick) {
        scanThick = thick
        val bmp = Bitmap.createBitmap(1, thick * 2, Bitmap.Config.ARGB_8888)
        for (y in 0 until thick * 2) bmp.setPixel(0, y, if (y < thick) 0x00000000 else 0x8C000000.toInt())
        scanShader = BitmapShader(bmp, Shader.TileMode.REPEAT, Shader.TileMode.REPEAT)
    }
    scanPaint.shader = scanShader
    c.save()
    c.translate(0f, if (floor(t * 30f).toInt() % 2 == 0) 0f else thick.toFloat())
    c.drawRect(0f, -thick * 2f, w, h + thick * 2f, scanPaint)
    c.restore()
}

/**
 * Auto progressive scan: on, Triangle + Cross are held for you during boot (a ring fills around them) and the
 * game comes up in clean 480p; off, nobody holds them and the game shimmers in interlaced 480i.
 */
internal val autoProgressivePreview = CustomPreview(
    drawer = { c, w, h, t, after, scene, _ ->
        val u = h / 100f
        val loop = 6.5f
        val lt = t % loop
        val bootEnd = 2.4f
        val cx = sideX(w, after)
        if (lt < bootEnd) {
            EmuKit.backdrop(c, w, h)
            val cy = h * 0.52f
            val br = h * 0.1f
            val hold = if (after) ease(lt / 1.9f) else 0f
            for (k in 0..1) {
                val bx = cx + (if (k == 0) -1f else 1f) * br * 1.5f
                val color = if (k == 0) GREEN else BLUE
                val held = after && lt > 0.2f
                if (held) EmuKit.glow(c, bx, cy, br, alpha(color, 0.35f), 1f)
                fill.style = Paint.Style.FILL
                fill.color = if (held) 0xFF24364C.toInt() else SURFACE_HI
                c.drawCircle(bx, cy + (if (held) u * 0.6f else 0f), br, fill)
                stroke.color = if (held) color else alpha(color, 0.45f)
                stroke.strokeWidth = u * 0.9f
                val s = br * 0.45f
                if (k == 0) {
                    path.reset()
                    path.moveTo(bx, cy - s)
                    path.lineTo(bx + s * 0.95f, cy + s * 0.65f)
                    path.lineTo(bx - s * 0.95f, cy + s * 0.65f)
                    path.close()
                    c.drawPath(path, stroke)
                } else {
                    c.drawLine(bx - s * 0.8f, cy - s * 0.8f, bx + s * 0.8f, cy + s * 0.8f, stroke)
                    c.drawLine(bx - s * 0.8f, cy + s * 0.8f, bx + s * 0.8f, cy - s * 0.8f, stroke)
                }
            }
            if (after) {
                // The hold timer around both buttons.
                rect.set(cx - br * 3f, cy - br * 1.6f, cx + br * 3f, cy + br * 1.6f)
                stroke.color = 0x22FFFFFF
                stroke.strokeWidth = u * 0.8f
                c.drawRoundRect(rect, br * 1.6f, br * 1.6f, stroke)
                stroke.color = TEAL
                c.drawArc(rect, -90f, 360f * hold, false, stroke)
                if (hold >= 1f) EmuKit.badge(c, cx, cy - br * 2.6f, u * 4f, ok = true, u = u)
            }
            fade(c, w, h, max(0f, (lt - (bootEnd - 0.25f)) / 0.25f))
        } else {
            scene.draw(c, w, h, lt - bootEnd + 1f, PLAIN)
            if (!after) interlace(c, w, h, t)
            fade(c, w, h, 1f - ease((lt - bootEnd) / 0.3f))
            EmuKit.readout(c, cx, h * 0.31f, if (after) "480p" else "480i", null, if (after) GREEN else AMBER, u, 8f)
        }
        fade(c, w, h, max(1f - lt / 0.2f, (lt - (loop - 0.3f)) / 0.3f))
    },
    usesScene = true,
    labels = R.string.help_preview_off to R.string.help_preview_on
)
