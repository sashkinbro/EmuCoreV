// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.APP_BG
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.BLUE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.FAINT
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.INK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.MUTED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.PANEL
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.PANEL_HI
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.RED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.RIM
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.TEAL
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.alpha
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.bar
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.chip
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.dot
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ease
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.frac
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.glow
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.label
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.lerp
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.line
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ring
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rr
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rrStroke
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.screen
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.smooth
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.stroke
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.window
import kotlin.math.cos
import kotlin.math.sin

/*
 * Previews for the options around the game: Discord status, Google Drive backups, the rear panel and the looks
 * of the drawer and of the in-game menu.
 */

private val vaArc = RectF()
private val vaBox = RectF()

// ---- Discord ----

/** A friend's view of the profile: [active] shows the game activity, [title] names the game, [serial] adds its ID. */
internal class DiscordCardDrawer(private val option: Int) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        AudioAppKit.backdrop(c, w, h, density)
        val active = after || option > 0
        val title = option == 2 || (option == 1 && after) || (option == 0 && after)
        val serial = option == 2 && after
        val l = w * 0.1f
        val r = w * 0.9f
        VitaKit.card(c, l, h * 0.1f, r, h * 0.9f, density)
        // The profile: an avatar with its status and a name.
        val ax = l + h * 0.17f
        val ay = h * 0.27f
        dot(c, ax, ay, h * 0.1f, 0xFF5865F2.toInt())
        dot(c, ax, ay - h * 0.02f, h * 0.035f, INK)
        rr(c, ax - h * 0.05f, ay + h * 0.025f, ax + h * 0.05f, ay + h * 0.065f, h * 0.02f, INK)
        dot(c, ax + h * 0.075f, ay + h * 0.075f, h * 0.036f, PANEL)
        dot(c, ax + h * 0.075f, ay + h * 0.075f, h * 0.025f, GREEN)
        bar(c, l + h * 0.34f, h * 0.24f, w * 0.26f, h * 0.05f, INK)
        bar(c, l + h * 0.34f, h * 0.33f, w * 0.16f, h * 0.03f, MUTED)
        // The activity under it.
        val top = h * 0.45f
        val bottom = h * 0.82f
        if (!active) {
            for (i in 0 until 2) bar(c, l + h * 0.08f, h * (0.58f + 0.12f * i), w * (0.5f - 0.14f * i), h * 0.035f, alpha(FAINT, 0.8f))
            return
        }
        rr(c, l + h * 0.06f, top, r - h * 0.06f, bottom, h * 0.04f, PANEL_HI)
        val cl = l + h * 0.1f
        val cs = bottom - top - h * 0.08f
        if (title) {
            AudioAppKit.cover(c, cl, top + h * 0.04f, cl + cs, top + h * 0.04f + cs, 4, h * 0.03f)
        } else {
            rr(c, cl, top + h * 0.04f, cl + cs, top + h * 0.04f + cs, h * 0.03f, FAINT)
            label(c, "?", cl + cs / 2f, top + h * 0.04f + cs / 2f, cs * 0.55f, MUTED)
        }
        val tx = cl + cs + h * 0.06f
        label(c, if (title) "Night Racer" else "EmuCoreV", tx, top + h * 0.085f, h * 0.075f, INK, Paint.Align.LEFT)
        val passed = 125 + (t * 1f).toInt() % 60
        label(c, "%d:%02d".format(passed / 60, passed % 60), tx, top + h * 0.185f, h * 0.058f, GREEN, Paint.Align.LEFT)
        if (option == 2) {
            if (serial) {
                val pop = 0.94f + 0.06f * sin(t * 3f)
                chip(c, "PCSA00001", tx + h * 0.19f, top + h * 0.29f, h * 0.056f * pop, APP_BG, AMBER)
            } else {
                bar(c, tx, top + h * 0.29f, w * 0.14f, h * 0.025f, FAINT)
            }
        }
    }
}

// ---- Home screen ----

/** The place a swipe leads to, over the whole screen: the rows of the settings, or the bubbles of the PS Vita mode. */
private fun vaSwipeTarget(c: Canvas, bubbles: Boolean) {
    val u = screen.width() / 20f
    rr(c, screen.left, screen.top, screen.right, screen.bottom, 0f, if (bubbles) 0xFF1B3A6B.toInt() else APP_BG)
    if (bubbles) {
        for (i in 0 until 9) {
            val x = screen.left + u * (4f + 6f * (i % 3)) + if (i / 3 % 2 == 0) 0f else u * 0.8f
            dot(c, x, screen.top + u * (7f + 7f * (i / 3)), u * 2.3f, AudioAppKit.coverColor(i))
        }
        return
    }
    bar(c, screen.left + u * 2f, screen.top + u * 4f, u * 8f, u * 1f, INK)
    for (i in 0 until 5) {
        val y = screen.top + u * (7f + 5f * i)
        rr(c, screen.left + u * 1.5f, y, screen.right - u * 1.5f, y + u * 4f, u, PANEL_HI)
        bar(c, screen.left + u * 3f, y + u * 2f, u * (7f + i % 3), u * 0.8f, MUTED)
        rr(c, screen.right - u * 6f, y + u * 1.1f, screen.right - u * 2.6f, y + u * 2.9f, u * 0.9f, if (i % 2 == 0) TEAL else FAINT)
    }
}

/** Swipes on the home screen: without them the finger changes nothing, with them it brings in the chosen screen. */
internal val vaHomeSwipes = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    XaKit.closePhone(c, h, w / 2f)
    val round = t / 3.2f
    val toLeft = round.toInt() % 2 == 0
    val p = frac(round)
    val swipe = ease(smooth(0.15f, 0.45f, p))
    val way = if (toLeft) -1f else 1f
    val shown = if (after) swipe * (1f - smooth(0.9f, 1f, p)) else 0f
    AudioAppKit.beginScreen(c)
    c.save()
    c.translate(way * shown * screen.width(), 0f)
    AudioAppKit.home(c, screen, t)
    c.translate(-way * screen.width(), 0f)
    if (shown > 0f) vaSwipeTarget(c, bubbles = toLeft)
    c.restore()
    AudioAppKit.endScreen(c, false)
    val seen = window(p, 0.05f, 0.14f, 0.5f, 0.6f)
    if (seen > 0.05f) {
        val x = screen.centerX() + way * lerp(-0.3f, 0.3f, swipe) * screen.width()
        AudioAppKit.finger(c, x, h * 0.62f, h * 0.06f, seen)
    }
}

// ---- Google Drive ----

private fun wifiIcon(c: Canvas, x: Float, y: Float, s: Float, color: Int, lit: Int) {
    dot(c, x, y + s * 0.3f, s * 0.08f, color)
    stroke.strokeWidth = s * 0.1f
    for (i in 0 until 3) {
        val r = s * (0.26f + 0.2f * i)
        stroke.color = if (i < lit) color else alpha(color, 0.25f)
        vaArc.set(x - r, y + s * 0.3f - r, x + r, y + s * 0.3f + r)
        c.drawArc(vaArc, 225f, 90f, false, stroke)
    }
}

private fun signalIcon(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
    for (i in 0 until 4) {
        val bh = s * (0.2f + 0.2f * i)
        val bx = x - s * 0.42f + i * s * 0.24f
        rr(c, bx, y + s * 0.4f - bh, bx + s * 0.15f, y + s * 0.4f, s * 0.04f, color)
    }
}

/** A battery with [level] of charge; [bolt] draws the charging sign on it. */
private fun batteryIcon(c: Canvas, x: Float, y: Float, s: Float, level: Float, bolt: Float, d: Float) {
    val hw = s * 0.5f
    val hh = s * 0.26f
    rrStroke(c, x - hw, y - hh, x + hw, y + hh, s * 0.08f, INK, 1.6f * d)
    rr(c, x + hw + s * 0.03f, y - hh * 0.4f, x + hw + s * 0.1f, y + hh * 0.4f, s * 0.03f, INK)
    val inner = s * 0.06f
    val color = if (level < 0.3f) RED else GREEN
    rr(c, x - hw + inner, y - hh + inner, x - hw + inner + (hw * 2f - inner * 2f) * level.coerceIn(0.04f, 1f), y + hh - inner, s * 0.04f, color)
    if (bolt > 0f) {
        val p = AudioAppKit.path
        p.reset()
        p.moveTo(x + s * 0.06f, y - s * 0.3f)
        p.lineTo(x - s * 0.13f, y + s * 0.05f)
        p.lineTo(x - s * 0.01f, y + s * 0.05f)
        p.lineTo(x - s * 0.06f, y + s * 0.3f)
        p.lineTo(x + s * 0.13f, y - s * 0.06f)
        p.lineTo(x + s * 0.01f, y - s * 0.06f)
        p.close()
        AudioAppKit.fill.color = alpha(AMBER, bolt)
        c.drawPath(p, AudioAppKit.fill)
    }
}

/** Three dots running from the phone to the cloud while a copy is on its way. */
private fun upload(c: Canvas, x0: Float, x1: Float, y: Float, t: Float, k: Float, color: Int, d: Float) {
    line(c, x0, y, x1, y, alpha(FAINT, 0.9f), 1.5f * d)
    if (k <= 0f) return
    for (i in 0 until 3) {
        val p = frac(t * 0.7f + i / 3f)
        dot(c, lerp(x0, x1, p), y, 3.2f * d, alpha(color, k * sin(p * Math.PI.toFloat())))
    }
}

/** What goes into the copy: settings only, or the saves and trophies with them. */
internal val vaDriveSaves = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val cx = w * 0.76f
    AudioAppKit.cloud(c, cx, h * 0.48f, h * 0.46f, BLUE)
    val rows = if (after) 3 else 1
    for (i in 0 until rows) {
        val y = h * (if (after) 0.22f + 0.28f * i else 0.5f)
        val x = w * 0.2f
        when (i) {
            0 -> AudioAppKit.file(c, x, y, h * 0.24f, INK)
            1 -> AudioAppKit.memoryCard(c, x, y, h * 0.24f, TEAL)
            else -> XaKit.trophy(c, x, y, h * 0.22f, AMBER)
        }
        val p = frac(t * 0.45f + i * 0.33f)
        val color = when (i) { 0 -> INK; 1 -> TEAL; else -> AMBER }
        line(c, x + h * 0.2f, y, cx - h * 0.3f, lerp(y, h * 0.48f, 0.75f), alpha(color, 0.25f), 1.5f * d)
        dot(c, lerp(x + h * 0.2f, cx - h * 0.3f, p), lerp(y, lerp(y, h * 0.48f, 0.75f), p), 3.4f * d, alpha(color, sin(p * Math.PI.toFloat())))
    }
}

/** The game closes: nothing happens, or its fresh progress goes to the cloud at once. */
internal val vaDriveAfterGame = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val p = frac(t / 5f)
    val open = 1f - ease((p - 0.22f) / 0.12f) + ease((p - 0.94f) / 0.06f)
    AudioAppKit.phone(c, w * 0.29f, h * 0.5f, h * 0.92f, true)
    AudioAppKit.beginScreen(c)
    val s = screen
    if (open > 0.02f) {
        val hw = s.width() / 2f * open
        val hh = s.height() / 2f * open
        VitaKit.thumb(c, s.centerX() - hw, s.centerY() - hh, s.centerX() + hw, s.centerY() + hh, false, d)
    }
    AudioAppKit.endScreen(c, true)
    val going = if (after) window(p, 0.36f, 0.42f, 0.7f, 0.76f) else 0f
    val cx = w * 0.82f
    AudioAppKit.cloud(c, cx, h * 0.46f, h * 0.36f, if (after) BLUE else FAINT)
    upload(c, w * 0.29f + h * 0.52f, cx - h * 0.24f, h * 0.48f, t, going, TEAL, d)
    val done = if (after) window(p, 0.72f, 0.78f, 0.94f, 1f) else 0f
    if (done > 0f) AudioAppKit.badge(c, cx + h * 0.13f, h * 0.6f, h * 0.075f * done, true)
}

/** Mobile data carries the copy, or it waits until Wi-Fi is there. */
internal val vaDriveWifi = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val p = frac(t / 5f)
    val home = ease((p - 0.42f) / 0.08f) * (1f - ease((p - 0.95f) / 0.05f))
    val x = w * 0.2f
    val cx = w * 0.8f
    AudioAppKit.cloud(c, cx, h * 0.48f, h * 0.38f, BLUE)
    val s = h * 0.34f
    if (home < 1f) signalIcon(c, x, h * 0.48f, s, alpha(AMBER, 1f - home))
    if (home > 0f) wifiIcon(c, x, h * 0.48f, s, alpha(GREEN, home), 1 + (t * 3f).toInt() % 3)
    val flow = if (after) home else 1f
    upload(c, x + h * 0.28f, cx - h * 0.26f, h * 0.5f, t, flow, if (home > 0.5f) GREEN else AMBER, d)
    if (after && home < 1f) AudioAppKit.cross(c, w * 0.5f, h * 0.5f, h * 0.12f, alpha(RED, 1f - home), 3f * d)
}

/** The copy drains the battery on the way, or waits for the charger. */
internal val vaDriveCharging = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val p = frac(t / 5f)
    val plugged = if (after) ease((p - 0.42f) / 0.08f) * (1f - ease((p - 0.95f) / 0.05f)) else 0f
    val x = w * 0.22f
    val cx = w * 0.8f
    val level = if (after) 0.55f + 0.35f * ease((p - 0.45f) / 0.5f) * plugged else 0.6f - 0.42f * p
    batteryIcon(c, x, h * 0.46f, h * 0.36f, level, plugged, d)
    if (plugged > 0f) {
        // The cable comes from below.
        val top = h * 0.46f + h * 0.36f * 0.26f
        line(c, x, h, x, lerp(h, top + h * 0.07f, plugged), alpha(MUTED, plugged), 3f * d)
        rr(c, x - h * 0.035f, lerp(h, top + h * 0.02f, plugged), x + h * 0.035f, lerp(h, top + h * 0.02f, plugged) + h * 0.08f, h * 0.015f, INK)
    }
    AudioAppKit.cloud(c, cx, h * 0.46f, h * 0.38f, BLUE)
    upload(c, x + h * 0.28f, cx - h * 0.26f, h * 0.48f, t, if (after) plugged else 1f, TEAL, d)
}

/** By hand a copy is made at a press; by schedule the clock makes one at every turn. */
internal val vaDriveSchedule = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val x = w * 0.22f
    val cx = w * 0.78f
    AudioAppKit.cloud(c, cx, h * 0.38f, h * 0.36f, BLUE)
    val turn = 2.4f
    if (after) {
        val a = t / turn * 2f * Math.PI.toFloat() - Math.PI.toFloat() / 2f
        val r = h * 0.17f
        dot(c, x, h * 0.42f, r, PANEL_HI)
        ring(c, x, h * 0.42f, r, TEAL, 2f * d)
        line(c, x, h * 0.42f, x + cos(a) * r * 0.75f, h * 0.42f + sin(a) * r * 0.75f, INK, 2f * d)
        line(c, x, h * 0.42f, x, h * 0.42f - r * 0.5f, alpha(INK, 0.6f), 2.5f * d)
    } else {
        rr(c, x - h * 0.17f, h * 0.34f, x + h * 0.17f, h * 0.5f, h * 0.08f, PANEL_HI)
        AudioAppKit.saveLoad(c, x, h * 0.42f, h * 0.13f, TEAL, false)
        // Pressed once in the loop, late.
        val p = frac(t / (turn * 4f))
        AudioAppKit.finger(c, x + h * 0.05f, h * 0.47f, h * 0.06f, window(p, 0.5f, 0.52f, 0.56f, 0.58f))
    }
    val run = if (after) window(frac(t / turn), 0.02f, 0.08f, 0.5f, 0.6f) else window(frac(t / (turn * 4f)), 0.56f, 0.58f, 0.7f, 0.73f)
    upload(c, x + h * 0.22f, cx - h * 0.25f, h * 0.42f, t, run, TEAL, d)
    // The copies made during the loop: one by hand, one a turn by the clock.
    val loop = frac(t / (turn * 4f)) * 4f
    for (i in 0 until 4) {
        val on = if (after) smooth(i + 0.5f, i + 0.7f, loop) else if (i == 0) smooth(2.85f, 3f, loop) else 0f
        val fx = cx - h * 0.27f + i * h * 0.18f
        rrStroke(c, fx - h * 0.06f, h * 0.7f, fx + h * 0.06f, h * 0.86f, 2f * d, alpha(MUTED, 0.4f), d)
        if (on > 0f) AudioAppKit.file(c, fx, h * 0.78f, h * 0.17f, alpha(INK, on))
    }
}

/** A short row of kept copies against a long one; a new copy comes in and the oldest leaves. */
internal val vaDriveRetention = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val cols = if (after) 5 else 3
    val rows = if (after) 2 else 1
    val p = ease(frac(t / 3f) / 0.4f)
    AudioAppKit.cloud(c, w * 0.5f, h * 0.2f, h * 0.24f, BLUE)
    val step = h * 0.24f
    val x0 = w * 0.5f - step * (cols - 1) / 2f
    val n = cols * rows
    for (i in 0..n) {
        // Copy i moves on to the place i of the row; the last one goes past the end and fades.
        val from = i - 1
        fun px(k: Int) = x0 + (k.coerceIn(0, n - 1) % cols) * step
        fun py(k: Int) = h * (if (rows == 1) 0.66f else 0.54f + 0.27f * (k.coerceIn(0, n - 1) / cols))
        val x: Float
        val y: Float
        val a: Float
        when {
            from < 0 -> { x = lerp(w * 0.5f, px(0), p); y = lerp(h * 0.24f, py(0), p); a = p }
            i == n -> { x = px(n - 1) + p * step * 0.6f; y = py(n - 1) + p * h * 0.16f; a = 1f - p }
            else -> { x = lerp(px(from), px(i), p); y = lerp(py(from), py(i), p); a = 1f }
        }
        if (a > 0.02f) AudioAppKit.file(c, x, y, h * 0.22f, alpha(if (i == 0) TEAL else if (i == n) RED else INK, a))
    }
}

// ---- Rear panel ----

/** The back of the console with its touch panel; the panel is left in [vaBox]. */
private fun rearPanel(c: Canvas, cx: Float, cy: Float, width: Float, d: Float) {
    val hw = width / 2f
    val hh = hw * 0.5f
    rr(c, cx - hw, cy - hh, cx + hw, cy + hh, hh * 0.75f, PANEL_HI)
    rrStroke(c, cx - hw, cy - hh, cx + hw, cy + hh, hh * 0.75f, RIM, d)
    vaBox.set(cx - hw * 0.66f, cy - hh * 0.62f, cx + hw * 0.66f, cy + hh * 0.62f)
    rr(c, vaBox.left, vaBox.top, vaBox.right, vaBox.bottom, hh * 0.18f, PANEL)
    rrStroke(c, vaBox.left, vaBox.top, vaBox.right, vaBox.bottom, hh * 0.18f, alpha(TEAL, 0.5f), d)
    // The pattern of the panel.
    for (i in 1 until 8) for (j in 1 until 4) {
        dot(c, vaBox.left + vaBox.width() * i / 8f, vaBox.top + vaBox.height() * j / 4f, d * 0.9f, alpha(MUTED, 0.35f))
    }
    // The camera above it.
    dot(c, cx, cy - hh * 0.8f, hh * 0.08f, FAINT)
}

private fun rearTouch(c: Canvas, x: Float, y: Float, r: Float, on: Float, t: Float, d: Float) {
    if (on <= 0f) {
        ring(c, x, y, r * 0.8f, alpha(TEAL, 0.45f), 1.4f * d)
        return
    }
    glow(c, x, y, r * 1.8f, TEAL, on)
    dot(c, x, y, r * 0.8f, alpha(TEAL, 0.35f + 0.65f * on))
    ring(c, x, y, r * (1f + 0.5f * frac(t * 1.4f)), alpha(TEAL, on * (1f - frac(t * 1.4f))), 1.4f * d)
}

private fun padButton(c: Canvas, x: Float, y: Float, r: Float, press: Float, d: Float) {
    dot(c, x, y, r, if (press > 0.5f) BLUE else PANEL_HI)
    ring(c, x, y, r, if (press > 0.5f) INK else RIM, 1.4f * d)
    AudioAppKit.faceGlyph(c, 3, x, y, r * 0.9f, if (press > 0.5f) INK else MUTED, 1.8f * d)
}

/** Hold: the panel is touched while the button is down. Toggle: from one press to the next. */
internal val vaRearTrigger = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val p = frac(t / 4f)
    val press: Float
    val touch: Float
    if (after) {
        press = window(p, 0.12f, 0.14f, 0.2f, 0.22f) + window(p, 0.66f, 0.68f, 0.74f, 0.76f)
        touch = window(p, 0.13f, 0.15f, 0.67f, 0.69f)
    } else {
        press = window(p, 0.2f, 0.22f, 0.66f, 0.68f)
        touch = press
    }
    padButton(c, w * 0.18f, h * 0.4f, h * 0.13f, press, d)
    rearPanel(c, w * 0.65f, h * 0.4f, w * 0.54f, d)
    rearTouch(c, vaBox.centerX(), vaBox.centerY(), h * 0.075f, touch, t, d)
    // Two strips below: the button and the touch over the loop.
    val l = w * 0.12f
    val len = w * 0.76f
    fun strip(y: Float, a: Float, b: Float, color: Int) = rr(c, l + len * a, y - h * 0.018f, l + len * b, y + h * 0.018f, h * 0.018f, color)
    strip(h * 0.8f, 0f, 1f, FAINT)
    strip(h * 0.89f, 0f, 1f, FAINT)
    if (after) {
        strip(h * 0.8f, 0.12f, 0.22f, BLUE)
        strip(h * 0.8f, 0.66f, 0.76f, BLUE)
        strip(h * 0.89f, 0.13f, 0.69f, TEAL)
    } else {
        strip(h * 0.8f, 0.2f, 0.68f, BLUE)
        strip(h * 0.89f, 0.2f, 0.68f, TEAL)
    }
    line(c, l + len * p, h * 0.76f, l + len * p, h * 0.93f, INK, 1.4f * d)
}

/** The same press lands on one point, or follows the finger on the screen. */
internal val vaRearPosition = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val mx = 0.5f + 0.34f * sin(t * 1.3f)
    val my = 0.5f + 0.28f * sin(t * 1.9f + 0.7f)
    if (after) {
        AudioAppKit.phone(c, w * 0.27f, h * 0.5f, w * 0.46f, true)
        AudioAppKit.beginScreen(c)
        val s = screen
        VitaKit.thumb(c, s.left, s.top, s.right, s.bottom, false, d)
        AudioAppKit.finger(c, s.left + s.width() * mx, s.top + s.height() * my, h * 0.055f, 1f)
        AudioAppKit.endScreen(c, true)
    } else {
        padButton(c, w * 0.24f, h * 0.5f, h * 0.13f, window(frac(t / 2f), 0.2f, 0.24f, 0.7f, 0.74f), d)
    }
    rearPanel(c, w * 0.75f, h * 0.5f, w * 0.44f, d)
    // From behind left and right are swapped for the eye, but the touch keeps the side of the screen.
    val x = if (after) vaBox.left + vaBox.width() * mx else vaBox.left + vaBox.width() * 0.68f
    val y = if (after) vaBox.top + vaBox.height() * my else vaBox.top + vaBox.height() * 0.42f
    rearTouch(c, x, y, h * 0.06f, if (after) 1f else window(frac(t / 2f), 0.2f, 0.24f, 0.7f, 0.74f), t, d)
}

/** The whole screen, or only its left half, stands for the whole rear panel. */
internal val vaRearZone = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val mx = 0.5f + 0.4f * sin(t * 1.1f)
    val my = 0.5f + 0.34f * sin(t * 1.7f + 0.5f)
    AudioAppKit.phone(c, w * 0.27f, h * 0.5f, w * 0.46f, true)
    AudioAppKit.beginScreen(c)
    val s = screen
    VitaKit.thumb(c, s.left, s.top, s.right, s.bottom, false, d)
    val right = if (after) s.centerX() else s.right
    rr(c, s.left, s.top, right, s.bottom, 3f * d, alpha(TEAL, 0.28f))
    rrStroke(c, s.left + d, s.top + d, right - d, s.bottom - d, 3f * d, TEAL, 1.8f * d)
    AudioAppKit.finger(c, s.left + (right - s.left) * mx, s.top + s.height() * my, h * 0.05f, 1f)
    AudioAppKit.endScreen(c, true)
    rearPanel(c, w * 0.75f, h * 0.5f, w * 0.44f, d)
    rearTouch(c, vaBox.left + vaBox.width() * mx, vaBox.top + vaBox.height() * my, h * 0.06f, 1f, t, d)
}

/** The game screen without the button for the rear point, then with it under a thumb. */
internal val vaRearScreenButton = PreviewDrawer { c, w, h, t, after, scene, d ->
    AudioAppKit.backdrop(c, w, h, d)
    scene.draw(c, w, h, t, SceneOptions())
    if (after) {
        val press = window(frac(t / 2.6f), 0.25f, 0.3f, 0.72f, 0.77f)
        val x = w * 0.2f
        val y = h * 0.66f
        val s = h * 0.1f
        rr(c, x - s, y - s, x + s, y + s, s * 0.35f, alpha(if (press > 0.5f) TEAL else APP_BG, 0.75f))
        rrStroke(c, x - s, y - s, x + s, y + s, s * 0.35f, INK, 1.5f * d)
        label(c, "R1", x, y, s * 0.8f, INK)
        AudioAppKit.finger(c, x + s * 0.35f, y + s * 0.45f, h * 0.06f, press)
        // What the console feels at its back.
        rearPanel(c, w * 0.79f, h * 0.24f, w * 0.34f, d)
        rearTouch(c, vaBox.centerX(), vaBox.centerY(), h * 0.05f, press, t, d)
    }
}

// ---- Looks ----

private fun drawerPanel(c: Canvas, s: RectF, style: Int, a: Float, d: Float) {
    val u = s.width() / 20f
    val right = s.left + s.width() * (if (style == 1) 0.6f else 0.74f)
    val fill = when (style) { 2 -> alpha(0xFF2B3A4C.toInt(), 0.62f * a); 3 -> alpha(0xFF05080C.toInt(), a); else -> alpha(PANEL_HI, a) }
    val corner = when (style) { 0 -> u * 1.4f; 1 -> u * 0.6f; 2 -> u * 2.4f; else -> 0f }
    val inset = if (style == 2) u * 0.7f else 0f
    rr(c, s.left + inset, s.top + inset, right, s.bottom - inset, corner, fill)
    if (style >= 2) rrStroke(c, s.left + inset, s.top + inset, right, s.bottom - inset, corner, alpha(if (style == 2) INK else TEAL, 0.5f * a), d)
    val rowH = u * (when (style) { 1 -> 2.3f; 3 -> 3f; else -> 3.4f })
    val l = s.left + inset + u * 1.2f
    var y = s.top + inset + u * 3f
    dot(c, l + u * 1.1f, y, u * 1.1f, alpha(TEAL, a))
    bar(c, l + u * 3f, y, u * 4.6f, u * 0.7f, alpha(INK, a))
    y += u * 3.4f
    var i = 0
    while (y + rowH < s.bottom - inset) {
        val on = i == 1
        if (on) rr(c, l - u * 0.5f, y - rowH * 0.42f, right - u * 0.8f, y + rowH * 0.42f, if (style == 3) 0f else u * 0.8f, alpha(TEAL, 0.85f * a))
        val ink = alpha(if (on) APP_BG else INK, (if (on) 1f else 0.8f) * a)
        rr(c, l, y - u * 0.55f, l + u * 1.1f, y + u * 0.55f, if (style == 3) 0f else u * 0.35f, ink)
        bar(c, l + u * 2.1f, y, u * (if (i % 2 == 0) 5.4f else 4.2f), u * 0.6f, ink)
        y += rowH
        i++
    }
}

/** The classic navigation drawer against the compact, glass and console ones in turn. */
internal val vaDrawerStyle = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    XaKit.closePhone(c, h, w / 2f)
    AudioAppKit.beginScreen(c)
    AudioAppKit.home(c, screen, t, background = 2)
    if (after) {
        val k = t / 2.2f
        val f = frac(k)
        drawerPanel(c, screen, 1 + k.toInt() % 3, smooth(0f, 0.1f, f) * (1f - smooth(0.9f, 1f, f)), d)
    } else {
        drawerPanel(c, screen, 0, 1f, d)
    }
    AudioAppKit.endScreen(c, false)
}

private fun menuRows(c: Canvas, l: Float, t: Float, r: Float, b: Float, u: Float, a: Float) {
    var y = t
    var i = 0
    while (y + u * 2.2f <= b) {
        rr(c, l, y, r, y + u * 2.2f, u * 0.6f, alpha(FAINT, 0.75f * a))
        bar(c, l + u * 0.7f, y + u * 1.1f, (r - l) * (if (i % 2 == 0) 0.45f else 0.34f), u * 0.5f, alpha(INK, 0.85f * a))
        dot(c, r - u * 1.1f, y + u * 1.1f, u * 0.55f, alpha(if (i % 2 == 0) TEAL else MUTED, a))
        y += u * 2.8f
        i++
    }
}

private fun menuTabs(c: Canvas, l: Float, t: Float, r: Float, u: Float, a: Float) {
    val tw = (r - l - u * 1.5f) / 4f
    for (i in 0 until 4) {
        val x = l + i * (tw + u * 0.5f)
        rr(c, x, t, x + tw, t + u * 1.7f, u * 0.5f, alpha(if (i == 0) TEAL else FAINT, a))
    }
}

/** The in-game menu as the four layouts place it, over a paused game. */
private fun gameMenu(c: Canvas, s: RectF, style: Int, a: Float, d: Float) {
    val u = s.height() / 20f
    val panel = alpha(0xFF141D28.toInt(), 0.94f * a)
    when (style) {
        0 -> { // Sidebar: a panel at the right with its tabs in a strip.
            val l = s.right - s.width() * 0.52f
            rr(c, l, s.top, s.right, s.bottom, u, panel)
            for (i in 0 until 5) {
                val y = s.top + u * (2.6f + 3.6f * i)
                rr(c, s.right - u * 3.4f, y - u * 1.2f, s.right - u * 1f, y + u * 1.2f, u * 0.6f, alpha(if (i == 0) TEAL else FAINT, a))
            }
            menuRows(c, l + u, s.top + u * 1.4f, s.right - u * 4.4f, s.bottom - u, u, a)
        }
        1 -> { // Dashboard: a wide window with a column of tabs.
            val l = s.left + u * 2f
            val r = s.right - u * 2f
            rr(c, l, s.top + u * 1.6f, r, s.bottom - u * 1.6f, u * 1.2f, panel)
            for (i in 0 until 5) {
                val y = s.top + u * (4f + 3f * i)
                rr(c, l + u, y - u, l + u * 7f, y + u, u * 0.5f, alpha(if (i == 0) TEAL else FAINT, a))
            }
            menuRows(c, l + u * 8f, s.top + u * 3f, r - u, s.bottom - u * 2.4f, u, a)
        }
        2 -> { // Command center: tabs along the top of a wide window.
            val l = s.left + u * 2f
            val r = s.right - u * 2f
            rr(c, l, s.top + u * 1.6f, r, s.bottom - u * 1.6f, u * 1.2f, panel)
            menuTabs(c, l + u, s.top + u * 2.8f, r - u, u, a)
            menuRows(c, l + u, s.top + u * 5.8f, r - u, s.bottom - u * 2.4f, u, a)
        }
        else -> { // Compact: a narrow window at the edge, most of the game stays in sight.
            val l = s.right - s.width() * 0.36f
            rr(c, l, s.top + u * 1.2f, s.right - u * 0.8f, s.bottom - u * 1.2f, u * 0.8f, panel)
            menuTabs(c, l + u * 0.7f, s.top + u * 2.2f, s.right - u * 1.5f, u, a)
            menuRows(c, l + u * 0.7f, s.top + u * 5f, s.right - u * 1.5f, s.bottom - u * 1.8f, u, a)
        }
    }
}

/** The sidebar menu against the other layouts in turn. */
internal val vaMenuLayout = PreviewDrawer { c, w, h, t, after, _, d ->
    VitaKit.landscape(c, w, h, d)
    AudioAppKit.beginScreen(c)
    VitaKit.thumb(c, screen.left, screen.top, screen.right, screen.bottom, false, d)
    if (after) {
        val k = t / 2.4f
        val f = frac(k)
        gameMenu(c, screen, 1 + k.toInt() % 3, smooth(0f, 0.1f, f) * (1f - smooth(0.9f, 1f, f)), d)
    } else {
        gameMenu(c, screen, 0, 1f, d)
    }
    AudioAppKit.endScreen(c, true)
}
