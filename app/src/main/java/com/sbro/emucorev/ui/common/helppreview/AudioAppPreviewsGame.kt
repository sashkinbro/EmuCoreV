// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import com.sbro.emucorev.R
import android.graphics.RectF
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.APP_BG
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.BLACK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.BLUE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.GLYPH_COLORS
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.INK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.MUTED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ORANGE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.PANEL_HI
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.RED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.TEAL
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.WHITE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.alpha
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.bar
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.chip
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.dot
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ease
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.fill
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.frac
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.glow
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.label
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.lerp
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.line
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.mix
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ring
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rr
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rrStroke
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.screen
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.smooth
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.window
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.min
import kotlin.math.sin

private val aaArea = RectF()
private val aaArea2 = RectF()
private val aaTurned = RectF()

/** Backdrop plus a landscape phone filling most of the panel; the game aaArea is [screen]. */
private fun aaLandscapePhone(c: Canvas, w: Float, h: Float, d: Float, scale: Float = 1f) {
    AudioAppKit.backdrop(c, w, h, d)
    AudioAppKit.phone(c, w / 2f, h * 0.5f, min(w * 0.86f, h * 1.86f) * scale, true)
}

/**
 * On-screen touch controls over the game in [s]: D-pad, face buttons and shoulders. [style] 0 is the
 * classic filled look, 1 the modern outlined neon look. Face button [pressed] (0..3) is held by [press].
 */
private fun aaTouchControls(c: Canvas, s: RectF, style: Int, pressed: Int = -1, press: Float = 0f, opacity: Float = 1f) {
    val u = min(s.height() / 10f, s.width() / 9f)
    val modern = style == 1
    val dp = AudioAppKit.dp
    fun shell(x: Float, y: Float, r: Float, on: Float) {
        if (modern) {
            glow(c, x, y, r * 1.5f, TEAL, (0.4f + on) * opacity)
            dot(c, x, y, r, alpha(if (on > 0f) 0xFF1D4E4A.toInt() else 0xFF0C1A1E.toInt(), 0.5f * opacity))
            ring(c, x, y, r, alpha(mix(TEAL, WHITE, on), 0.95f * opacity), dp * 1.6f)
        } else {
            dot(c, x, y, r, alpha(if (on > 0f) 0xFF6A7280.toInt() else 0xFF3A404B.toInt(), 0.88f * opacity))
            ring(c, x, y, r, alpha(0xFFB8C0CC.toInt(), 0.35f * opacity), dp)
        }
    }
    // D-pad.
    val dx = s.left + u * 2.1f
    val dy = s.bottom - u * 2.6f
    for (k in 0 until 4) {
        val a = k * PI.toFloat() / 2f
        shell(dx + cos(a) * u * 0.95f, dy + sin(a) * u * 0.95f, u * 0.52f, 0f)
    }
    for (k in 0 until 4) {
        val a = k * PI.toFloat() / 2f
        val ax = dx + cos(a) * u * 0.95f
        val ay = dy + sin(a) * u * 0.95f
        // A small chevron pointing out from the centre.
        val tipX = ax + cos(a) * u * 0.16f
        val tipY = ay + sin(a) * u * 0.16f
        val col = alpha(if (modern) INK else 0xFFDDE2EA.toInt(), 0.85f * opacity)
        line(c, tipX, tipY, tipX - cos(a + 0.8f) * u * 0.22f, tipY - sin(a + 0.8f) * u * 0.22f, col, dp * 1.6f)
        line(c, tipX, tipY, tipX - cos(a - 0.8f) * u * 0.22f, tipY - sin(a - 0.8f) * u * 0.22f, col, dp * 1.6f)
    }
    // Face buttons: triangle top, circle right, cross bottom, square left.
    val fx = s.right - u * 2.1f
    val fy = s.bottom - u * 2.6f
    for (k in 0 until 4) {
        val ox = when (k) { 1 -> 1f; 3 -> -1f; else -> 0f }
        val oy = when (k) { 0 -> -1f; 2 -> 1f; else -> 0f }
        val on = if (k == pressed) press else 0f
        val x = fx + ox * u * 0.98f
        val y = fy + oy * u * 0.98f
        shell(x, y, u * 0.55f, on)
        val gc = if (modern) mix(GLYPH_COLORS[k], WHITE, 0.2f) else GLYPH_COLORS[k]
        AudioAppKit.faceGlyph(c, k, x, y, u * 0.6f, alpha(gc, opacity), dp * (if (modern) 1.8f else 1.5f))
    }
    // Shoulders.
    for (side in 0 until 2) {
        val l = if (side == 0) s.left + u * 0.8f else s.right - u * 3f
        if (modern) {
            rrStroke(c, l, s.top + u * 0.7f, l + u * 2.2f, s.top + u * 1.6f, u * 0.45f, alpha(TEAL, 0.9f * opacity), dp * 1.5f)
        } else {
            rr(c, l, s.top + u * 0.7f, l + u * 2.2f, s.top + u * 1.6f, u * 0.45f, alpha(0xFF2B303A.toInt(), 0.7f * opacity))
        }
        label(c, if (side == 0) "L" else "R", l + u * 1.1f, s.top + u * 1.15f, u * 0.45f, alpha(INK, 0.85f * opacity))
    }
}

/** The in-game menu: a panel sliding in from the left with icon rows; row [sel] is highlighted. */
private fun aaGameMenu(c: Canvas, s: RectF, appear: Float, sel: Float) {
    if (appear <= 0f) return
    fill.color = alpha(BLACK, 0.45f * appear)
    c.drawRect(s, fill)
    val pw = s.width() * 0.36f
    val x0 = s.left - pw * (1f - ease(appear))
    rr(c, x0, s.top, x0 + pw, s.bottom, s.height() * 0.06f, 0xF0151D28.toInt())
    val rowH = s.height() * 0.15f
    val top = s.top + s.height() * 0.14f
    rr(c, x0 + pw * 0.06f, top + sel * rowH + rowH * 0.1f, x0 + pw * 0.94f, top + (sel + 1f) * rowH - rowH * 0.1f, rowH * 0.3f, alpha(TEAL, 0.25f))
    for (i in 0 until 5) {
        val cy = top + i * rowH + rowH / 2f
        dot(c, x0 + pw * 0.18f, cy, rowH * 0.16f, if (i == 4) RED else mix(MUTED, TEAL, if (frac(sel) < 0.01f && i == sel.toInt()) 1f else 0f))
        bar(c, x0 + pw * 0.32f, cy, pw * (0.38f + 0.12f * ((i * 3) % 4) / 3f), rowH * 0.16f, alpha(INK, 0.8f))
    }
}

/** Back button: off opens the game menu over the running game; on asks to exit and closes the game. */
private val aaBackButtonExits = PreviewDrawer { c, w, h, t, after, scene, d ->
    aaLandscapePhone(c, w, h, d)
    val p = frac(t / 4.5f)
    AudioAppKit.beginScreen(c, BLACK)
    val exitK = if (after) smooth(0.62f, 0.75f, p) * (1f - smooth(0.92f, 1f, p)) else 0f
    AudioAppKit.game(c, scene, screen, t)
    if (after) {
        val ask = window(p, 0.18f, 0.25f, 0.55f, 0.62f)
        AudioAppKit.dialog(c, screen, screen.centerX(), screen.centerY(), screen.width() * 0.34f, screen.height() * 0.46f, ask)
        if (ask > 0f) {
            // An exit glyph: a door frame with an arrow leaving it.
            val card = AudioAppKit.rect2
            val ix = card.centerX()
            val iy = card.top + card.height() * 0.32f
            val s = card.height() * 0.3f
            AudioAppKit.rrStroke(c, ix - s * 0.5f, iy - s * 0.5f, ix + s * 0.05f, iy + s * 0.5f, s * 0.08f, alpha(INK, ask), s * 0.1f)
            line(c, ix - s * 0.1f, iy, ix + s * 0.55f, iy, alpha(ORANGE, ask), s * 0.12f)
            line(c, ix + s * 0.55f, iy, ix + s * 0.35f, iy - s * 0.2f, alpha(ORANGE, ask), s * 0.12f)
            line(c, ix + s * 0.55f, iy, ix + s * 0.35f, iy + s * 0.2f, alpha(ORANGE, ask), s * 0.12f)
            AudioAppKit.dialogButtons(c, ask, window(p, 0.4f, 0.43f, 0.5f, 0.53f))
            if (p in 0.36f..0.56f) AudioAppKit.finger(c, AudioAppKit.confirmX, AudioAppKit.buttonY, screen.height() * 0.06f, smooth(0.4f, 0.5f, p))
        }
        // The game closes back to the library.
        if (exitK > 0f) {
            c.save()
            fill.color = alpha(APP_BG, exitK)
            c.drawRect(screen, fill)
            val u = screen.height() / 8f
            for (i in 0 until 6) {
                val l = screen.left + u * 0.6f + i * u * 1.75f
                AudioAppKit.cover(c, l, screen.top + u * (1.2f + (1f - exitK) * 0.5f), l + u * 1.45f, screen.top + u * 3.2f, i, u * 0.2f, 1f - exitK)
            }
            c.restore()
        }
    } else {
        aaGameMenu(c, screen, window(p, 0.18f, 0.28f, 0.78f, 0.88f), 0f)
    }
    AudioAppKit.endScreen(c, true)
    // The Android back key under the phone, pressed at the start of each loop.
    val bx = w * 0.5f
    val by = screen.bottom + (h - screen.bottom) * 0.55f
    val press = window(p, 0.08f, 0.12f, 0.16f, 0.22f)
    if (by < h - d * 6f) {
        glow(c, bx, by, h * 0.07f, TEAL, press * 1.5f)
        AudioAppKit.line(c, bx + h * 0.02f, by - h * 0.025f, bx - h * 0.015f, by, mix(MUTED, INK, press), h * 0.012f)
        AudioAppKit.line(c, bx - h * 0.015f, by, bx + h * 0.02f, by + h * 0.025f, mix(MUTED, INK, press), h * 0.012f)
    }
    // A back-gesture arrow peeking from the screen edge at the same moment.
    if (press > 0f) {
        val ex = screen.left + screen.width() * 0.04f * press
        dot(c, ex, screen.centerY(), screen.height() * 0.08f, alpha(0xFF222B36.toInt(), press))
        line(c, ex + screen.height() * 0.02f, screen.centerY() - screen.height() * 0.03f, ex - screen.height() * 0.015f, screen.centerY(), alpha(INK, press), d * 2f)
        line(c, ex - screen.height() * 0.015f, screen.centerY(), ex + screen.height() * 0.02f, screen.centerY() + screen.height() * 0.03f, alpha(INK, press), d * 2f)
    }
}

/** Floating quick actions: two draggable save/load bubbles over the game, moved around by a finger. */
private val aaFloatingQuickActions = PreviewDrawer { c, w, h, t, after, scene, d ->
    aaLandscapePhone(c, w, h, d)
    AudioAppKit.beginScreen(c, BLACK)
    AudioAppKit.game(c, scene, screen, t)
    aaTouchControls(c, screen, 0, opacity = 0.6f)
    if (after) {
        val p = frac(t / 5f)
        val r = screen.height() * 0.075f
        // The save bubble drifts along a lazy path as it is dragged; the load bubble stays put.
        val drag = window(p, 0.15f, 0.25f, 0.7f, 0.8f)
        val k = ease(smooth(0.25f, 0.7f, p))
        val baseX = screen.left + screen.width() * 0.5f - r * 1.3f
        val baseY = screen.top + screen.height() * 0.17f
        val sx = lerp(baseX, screen.left + screen.width() * 0.33f, sin(k * PI.toFloat()))
        val sy = lerp(baseY, screen.top + screen.height() * 0.42f, sin(k * PI.toFloat()))
        val lx = screen.left + screen.width() * 0.5f + r * 1.3f
        for (i in 0 until 2) {
            val x = if (i == 0) sx else lx
            val y = if (i == 0) sy else baseY
            glow(c, x, y, r * 1.7f, if (i == 0) TEAL else AMBER, 0.7f + (if (i == 0) drag * 0.6f else 0f))
            dot(c, x, y, r, 0xCC141C26.toInt())
            ring(c, x, y, r, if (i == 0) TEAL else AMBER, d * 1.5f)
            AudioAppKit.saveLoad(c, x, y, r * 1.1f, INK, save = i == 0)
        }
        if (drag > 0.01f) AudioAppKit.finger(c, sx + r * 0.5f, sy + r * 0.6f, r * 0.75f, 0f)
    }
    AudioAppKit.endScreen(c, true)
}

/** A portrait layout for the game screen: the picture on top, the controls below. Drawn upright in [r]. */
private fun aaPortraitGame(c: Canvas, r: RectF, scene: MiniScene, t: Float) {
    fill.color = 0xFF0A0E13.toInt()
    c.drawRect(r, fill)
    aaArea.set(r.left, r.top + r.height() * 0.06f, r.right, r.top + r.height() * 0.06f + r.width() * 9f / 16f)
    AudioAppKit.game(c, scene, aaArea, t)
    aaArea2.set(r.left, aaArea.bottom, r.right, r.bottom)
    aaTouchControls(c, aaArea2, 1, opacity = 0.9f)
}

/**
 * Both orientations: the phone turns upright. Off: the game stays landscape, so it ends up sideways;
 * on: the screen re-lays out with the picture on top and the controls below.
 */
private val aaBothOrientations = PreviewDrawer { c, w, h, t, after, scene, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val p = frac(t / 6f)
    val k = ease(smooth(0.15f, 0.3f, p)) * (1f - ease(smooth(0.72f, 0.87f, p)))
    val long = lerp(min(w * 0.82f, h * 1.8f), h * 0.92f, k) * (1f - 0.22f * sin(k * PI.toFloat()))
    val cx = w / 2f
    val cy = h / 2f
    c.save()
    c.rotate(90f * k, cx, cy)
    AudioAppKit.phone(c, cx, cy, long, true)
    AudioAppKit.beginScreen(c, BLACK)
    val upright = after && k > 0.97f
    if (upright) {
        c.save()
        c.rotate(-90f, cx, cy)
        aaTurned.set(cx - screen.height() / 2f, cy - screen.width() / 2f, cx + screen.height() / 2f, cy + screen.width() / 2f)
        aaPortraitGame(c, aaTurned, scene, t)
        c.restore()
    } else {
        AudioAppKit.game(c, scene, screen, t)
        aaTouchControls(c, screen, 1, opacity = 0.75f)
    }
    AudioAppKit.endScreen(c, true)
    c.restore()
}

/** Keep screen on: during a cutscene with no touches the screen dims and locks; on, it stays bright. */
private val aaKeepScreenOn = PreviewDrawer { c, w, h, t, after, scene, d ->
    aaLandscapePhone(c, w, h, d)
    val p = frac(t / 7f)
    AudioAppKit.beginScreen(c, BLACK)
    AudioAppKit.game(c, scene, screen, t)
    // Cutscene bars.
    fill.color = BLACK
    c.drawRect(screen.left, screen.top, screen.right, screen.top + screen.height() * 0.1f, fill)
    c.drawRect(screen.left, screen.bottom - screen.height() * 0.1f, screen.right, screen.bottom, fill)
    // The idle timer in the corner.
    val tx = screen.right - screen.height() * 0.14f
    val ty = screen.top + screen.height() * 0.2f
    val tr = screen.height() * 0.07f
    val fillK = if (after) frac(t / 2.4f) else smooth(0f, 0.45f, p)
    ring(c, tx, ty, tr, 0x55FFFFFF, d * 2f)
    AudioAppKit.stroke.color = if (after) TEAL else AMBER
    AudioAppKit.stroke.strokeWidth = d * 2.5f
    AudioAppKit.rect.set(tx - tr, ty - tr, tx + tr, ty + tr)
    c.drawArc(AudioAppKit.rect, -90f, 360f * fillK, false, AudioAppKit.stroke)
    if (after) {
        // A bulb that never goes out.
        dot(c, tx, ty - tr * 0.1f, tr * 0.4f, AMBER)
        rr(c, tx - tr * 0.2f, ty + tr * 0.25f, tx + tr * 0.2f, ty + tr * 0.45f, tr * 0.06f, MUTED)
        glow(c, tx, ty, tr * 1.6f, AMBER, 0.5f + 0.2f * sin(t * 3f))
    } else {
        val dim = smooth(0.45f, 0.55f, p) * (1f - smooth(0.92f, 0.97f, p))
        val off = smooth(0.58f, 0.62f, p) * (1f - smooth(0.92f, 0.95f, p))
        fill.color = alpha(BLACK, dim * 0.55f + off * 0.45f)
        c.drawRect(screen, fill)
        if (off > 0f) AudioAppKit.lock(c, screen.centerX(), screen.centerY(), screen.height() * 0.22f, alpha(0xFF59657A.toInt(), off))
    }
    AudioAppKit.endScreen(c, true)
}

/** Respect display cutout: off, the picture runs under the punch-hole camera; on, it is inset past it. */
private val aaRespectCutout = PreviewDrawer { c, w, h, t, _after, scene, d ->
    AudioAppKit.backdrop(c, w, h, d)
    AudioAppKit.phone(c, w * 0.56f, h * 0.5f, min(w * 1.02f, h * 2.2f), true)
    AudioAppKit.beginScreen(c, BLACK)
    if (_after) {
        aaArea.set(screen.left + screen.height() * 0.13f, screen.top, screen.right, screen.bottom)
        AudioAppKit.game(c, scene, aaArea, t)
    } else {
        AudioAppKit.game(c, scene, screen, t)
    }
    AudioAppKit.endScreen(c, true, cameraHighlight = 0.55f + 0.45f * sin(t * 3f))
}

/** Show patch messages: when the game starts, a notice slides in listing the active patches. */
private val aaPatchMessages = PreviewDrawer { c, w, h, t, after, scene, d ->
    aaLandscapePhone(c, w, h, d)
    val p = frac(t / 6f)
    AudioAppKit.beginScreen(c, BLACK)
    AudioAppKit.game(c, scene, screen, t)
    // The game boots from black each loop.
    val boot = 1f - smooth(0.02f, 0.12f, p)
    fill.color = alpha(BLACK, boot)
    c.drawRect(screen, fill)
    if (after) {
        val show = window(p, 0.16f, 0.24f, 0.78f, 0.86f)
        if (show > 0f) {
            val tw = screen.width() * 0.5f
            val th = screen.height() * 0.2f
            val x0 = screen.centerX() - tw / 2f
            val y0 = screen.top + screen.height() * 0.06f - (1f - ease(show)) * th * 1.5f
            rr(c, x0, y0, x0 + tw, y0 + th, th * 0.3f, alpha(0xFF161E29.toInt(), 0.94f * show))
            rrStroke(c, x0, y0, x0 + tw, y0 + th, th * 0.3f, alpha(TEAL, 0.7f * show), d)
            val cy = y0 + th / 2f
            // A puzzle piece: the patch icon.
            val px = x0 + th * 0.55f
            rr(c, px - th * 0.22f, cy - th * 0.18f, px + th * 0.18f, cy + th * 0.22f, th * 0.05f, alpha(TEAL, show))
            dot(c, px - th * 0.02f, cy - th * 0.22f, th * 0.08f, alpha(TEAL, show))
            dot(c, px + th * 0.22f, cy + th * 0.02f, th * 0.08f, alpha(TEAL, show))
            chip(c, "16:9", x0 + tw * 0.38f, cy, th * 0.26f, alpha(INK, show), alpha(PANEL_HI, show))
            chip(c, "60 fps", x0 + tw * 0.62f, cy, th * 0.26f, alpha(INK, show), alpha(PANEL_HI, show))
            AudioAppKit.file(c, x0 + tw * 0.83f, cy, th * 0.5f, alpha(AMBER, show))
            label(c, "3", x0 + tw * 0.92f, cy, th * 0.32f, alpha(INK, show))
        }
    }
    AudioAppKit.endScreen(c, true)
}

/** Confirm save/load: off, one tap saves at once; on, a confirmation dialog asks first. */
private val aaConfirmSaveLoad = PreviewDrawer { c, w, h, t, after, scene, d ->
    aaLandscapePhone(c, w, h, d)
    val p = frac(t / 4.5f)
    AudioAppKit.beginScreen(c, BLACK)
    AudioAppKit.game(c, scene, screen, t)
    val r = screen.height() * 0.075f
    val bx = screen.right - r * 2f
    val by = screen.top + r * 2f
    dot(c, bx, by, r, 0xCC141C26.toInt())
    ring(c, bx, by, r, TEAL, d * 1.5f)
    AudioAppKit.saveLoad(c, bx, by, r * 1.1f, INK, true)
    val tap = window(p, 0.1f, 0.13f, 0.18f, 0.24f)
    if (tap > 0f) AudioAppKit.finger(c, bx, by, r * 0.8f, smooth(0.12f, 0.24f, p))
    val savedAt = if (after) 0.6f else 0.22f
    if (after) {
        val ask = window(p, 0.2f, 0.27f, 0.52f, 0.58f)
        AudioAppKit.dialog(c, screen, screen.centerX(), screen.centerY(), screen.width() * 0.36f, screen.height() * 0.5f, ask)
        if (ask > 0f) {
            val card = AudioAppKit.rect2
            AudioAppKit.saveLoad(c, card.centerX(), card.top + card.height() * 0.34f, card.height() * 0.36f, alpha(INK, ask), true)
            AudioAppKit.dialogButtons(c, ask, window(p, 0.42f, 0.45f, 0.5f, 0.53f))
            if (p in 0.36f..0.56f) AudioAppKit.finger(c, AudioAppKit.confirmX, AudioAppKit.buttonY, r * 0.8f, smooth(0.43f, 0.53f, p))
        }
    }
    // The saved slot: a thumbnail with a check pops up.
    val saved = window(p, savedAt, savedAt + 0.06f, savedAt + 0.3f, savedAt + 0.36f)
    if (saved > 0f) {
        val tw = screen.width() * 0.2f
        val th = tw * 9f / 16f
        val x0 = screen.left + screen.width() * 0.04f
        val y0 = screen.top + screen.height() * 0.06f
        fill.color = alpha(WHITE, 0.6f * smooth(savedAt, savedAt + 0.03f, p) * (1f - smooth(savedAt + 0.03f, savedAt + 0.1f, p)))
        c.drawRect(screen, fill)
        rr(c, x0 - d * 3f, y0 - d * 3f, x0 + tw + d * 3f, y0 + th + d * 3f, d * 6f, alpha(0xFF161E29.toInt(), saved))
        aaArea.set(x0, y0, x0 + tw, y0 + th)
        if (saved > 0.5f) AudioAppKit.game(c, scene, aaArea, t)
        AudioAppKit.badge(c, x0 + tw, y0 + th, th * 0.22f * saved, true)
    }
    AudioAppKit.endScreen(c, true)
}

private const val aaINFINITY = "∞"

/** Cheats: a gameplay patch over the game: health stops draining and the coin counter is maxed out. */
internal val aaCheats = PreviewDrawer { c, w, h, t, after, scene, d ->
    aaLandscapePhone(c, w, h, d)
    AudioAppKit.beginScreen(c, BLACK)
    AudioAppKit.game(c, scene, screen, t)
    val u = screen.height() / 10f
    val x0 = screen.left + u * 1.6f
    val y0 = screen.top + u * 0.9f
    // A heart and a health bar.
    val hp = if (after) 1f else 1f - frac(t / 5f) * 0.85f
    val hx = x0 - u * 0.6f
    dot(c, hx - u * 0.18f, y0 - u * 0.08f, u * 0.24f, RED)
    dot(c, hx + u * 0.18f, y0 - u * 0.08f, u * 0.24f, RED)
    AudioAppKit.path.reset()
    AudioAppKit.path.moveTo(hx - u * 0.42f, y0)
    AudioAppKit.path.lineTo(hx, y0 + u * 0.42f)
    AudioAppKit.path.lineTo(hx + u * 0.42f, y0)
    AudioAppKit.path.close()
    fill.color = RED
    c.drawPath(AudioAppKit.path, fill)
    val bw = screen.width() * 0.28f
    rr(c, x0, y0 - u * 0.22f, x0 + bw, y0 + u * 0.22f, u * 0.22f, 0x99000000.toInt())
    val col = if (after) GREEN else mix(RED, GREEN, hp)
    rr(c, x0, y0 - u * 0.22f, x0 + bw * hp, y0 + u * 0.22f, u * 0.22f, col)
    if (after) {
        glow(c, x0 + bw, y0, u * 0.9f, GREEN, 0.8f + 0.3f * sin(t * 4f))
        label(c, aaINFINITY, x0 + bw + u * 0.7f, y0, u * 0.9f, GREEN)
    }
    // Coins.
    val cx = screen.right - u * 3.6f
    dot(c, cx, y0, u * 0.32f, AMBER)
    dot(c, cx, y0, u * 0.18f, 0xFFB8862A.toInt())
    label(c, if (after) "999" else aaCOINS[((t * 2f).toInt()) % aaCOINS.size], cx + u * 0.5f, y0, u * 0.6f, INK, android.graphics.Paint.Align.LEFT)
    if (after) {
        // The cheat badge.
        val bx = screen.right - u * 0.9f
        val by = screen.bottom - u * 0.9f
        glow(c, bx, by, u * 0.9f, AMBER, 0.8f)
        dot(c, bx, by, u * 0.45f, 0xFF1A1405.toInt())
        AudioAppKit.star(c, bx, by, u * 0.6f, AMBER)
    }
    AudioAppKit.endScreen(c, true)
}

private val aaCOINS = arrayOf("12", "13", "13", "14", "15", "15", "16", "17", "18", "18")

/** Local multiplayer: the same frame duplicated side by side, each half with its own touch controls. */
private val aaLocalMultiplayer = PreviewDrawer { c, w, h, t, after, scene, d ->
    aaLandscapePhone(c, w, h, d)
    AudioAppKit.beginScreen(c, BLACK)
    if (after) {
        val half = screen.width() / 2f
        for (i in 0 until 2) {
            val l = screen.left + i * half
            val gh = (half - d * 4f) * 9f / 16f
            aaArea.set(l + d * 2f, screen.top + screen.height() * 0.08f, l + half - d * 2f, screen.top + screen.height() * 0.08f + gh)
            AudioAppKit.game(c, scene, aaArea, t)
            aaArea2.set(l, aaArea.bottom - screen.height() * 0.1f, l + half, screen.bottom)
            aaTouchControls(c, aaArea2, 1, pressed = ((t * 1.3f).toInt() + i * 2) % 4, press = 1f, opacity = 0.9f)
            chip(c, if (i == 0) "1" else "2", l + half / 2f, aaArea.bottom + screen.height() * 0.1f, screen.height() * 0.06f, INK, alpha(if (i == 0) BLUE else ORANGE, 0.6f))
        }
        line(c, screen.centerX(), screen.top, screen.centerX(), screen.bottom, 0x55FFFFFF, d)
    } else {
        AudioAppKit.game(c, scene, screen, t)
        aaTouchControls(c, screen, 1, pressed = (t * 1.3f).toInt() % 4, press = 1f, opacity = 0.8f)
    }
    AudioAppKit.endScreen(c, true)
}

/** Side artwork: a 4:3 picture leaves side gutters; off they are black, on they show artwork. */
private val aaSideArtwork = PreviewDrawer { c, w, h, t, after, scene, d ->
    aaLandscapePhone(c, w, h, d)
    AudioAppKit.beginScreen(c, BLACK)
    val gw = screen.height() * 4f / 3f
    val gl = screen.centerX() - gw / 2f
    if (after) {
        aaArea.set(screen.left, screen.top, gl, screen.bottom)
        AudioAppKit.artBackground(c, aaArea, t, true)
        aaArea.set(gl + gw, screen.top, screen.right, screen.bottom)
        AudioAppKit.artBackground(c, aaArea, t, true)
        fill.color = 0x40000000
        c.drawRect(screen, fill)
    }
    aaArea.set(gl, screen.top, gl + gw, screen.bottom)
    AudioAppKit.game(c, scene, aaArea, t)
    AudioAppKit.endScreen(c, true)
}

/** Menu sounds: the in-game menu opens, moves and closes; on, each step makes a small sound. */
private val aaMenuSound = PreviewDrawer { c, w, h, t, after, scene, d ->
    aaLandscapePhone(c, w, h, d)
    val p = frac(t / 5f)
    AudioAppKit.beginScreen(c, BLACK)
    AudioAppKit.game(c, scene, screen, t)
    val open = window(p, 0.08f, 0.18f, 0.8f, 0.9f)
    val sel = smooth(0.3f, 0.36f, p) + smooth(0.5f, 0.56f, p) + smooth(0.66f, 0.72f, p)
    aaGameMenu(c, screen, open, sel)
    AudioAppKit.endScreen(c, true)
    // A speaker by the phone: sound bursts at each menu event, or a muted speaker.
    val sx = screen.right - screen.height() * 0.15f
    val sy = screen.top + screen.height() * 0.17f
    dot(c, sx, sy, screen.height() * 0.12f, 0xCC141C26.toInt())
    if (after) {
        var burst = 0f
        for (e in aaEVENTS) burst = maxOf(burst, window(p, e, e + 0.01f, e + 0.06f, e + 0.12f))
        glow(c, sx, sy, screen.height() * 0.2f, TEAL, burst)
        AudioAppKit.speaker(c, sx - screen.height() * 0.03f, sy, screen.height() * 0.13f, INK)
        AudioAppKit.soundArcs(c, sx, sy, screen.height() * 0.13f, TEAL, 3, frac(t * 2f), burst)
    } else {
        AudioAppKit.speaker(c, sx - screen.height() * 0.03f, sy, screen.height() * 0.13f, MUTED)
        AudioAppKit.cross(c, sx + screen.height() * 0.05f, sy, screen.height() * 0.07f, RED, d * 1.8f)
    }
}

private val aaEVENTS = floatArrayOf(0.08f, 0.3f, 0.5f, 0.66f, 0.8f)

/**
 * Orientation lock: the phone turns sideways. Auto: the library re-lays out upright; Locked: the app
 * stays in portrait, so it ends up sideways, and a lock shows.
 */
private val aaOrientationLock = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val p = frac(t / 6f)
    val k = ease(smooth(0.15f, 0.3f, p)) * (1f - ease(smooth(0.72f, 0.87f, p)))
    val long = lerp(h * 0.92f, min(w * 0.7f, h * 1.3f), k) * (1f - 0.22f * sin(k * PI.toFloat()))
    val cx = w / 2f
    val cy = h / 2f
    c.save()
    c.rotate(90f * k, cx, cy)
    AudioAppKit.phone(c, cx, cy, long, false)
    AudioAppKit.beginScreen(c)
    if (!after && k > 0.97f) {
        c.save()
        c.rotate(-90f, cx, cy)
        aaTurned.set(cx - screen.height() / 2f, cy - screen.width() / 2f, cx + screen.height() / 2f, cy + screen.width() / 2f)
        AudioAppKit.home(c, aaTurned, t, cols = 6)
        c.restore()
    } else {
        AudioAppKit.home(c, screen, t, cols = 3)
    }
    AudioAppKit.endScreen(c, false)
    c.restore()
    if (after) {
        val lx = w * 0.92f
        val ly = h * 0.16f
        glow(c, lx, ly, h * 0.12f, AMBER, 0.8f)
        AudioAppKit.lock(c, lx, ly, h * 0.12f, AMBER)
    }
}

internal val audioAppGameEntries: List<Pair<Int, CustomPreview>> by lazy {
    val offOn = R.string.help_preview_off to R.string.help_preview_on
    listOf(
        R.string.settings_help_floating_quick_actions to CustomPreview(aaFloatingQuickActions, usesScene = true, labels = offOn),
        R.string.settings_help_confirm_save_load_actions to CustomPreview(aaConfirmSaveLoad, usesScene = true, labels = offOn),
    )
}
