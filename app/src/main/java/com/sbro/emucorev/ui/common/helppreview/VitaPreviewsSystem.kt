// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.RectF
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.APP_BG
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.BLACK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.BLUE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.FAINT
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.GLYPH_COLORS
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.INK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.MUTED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ORANGE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.RED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.RIM
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.TEAL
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
import kotlin.math.sin

/*
 * Previews for the Vita system options: audio (NGS), microphone and camera, PSTV mode, the confirm button,
 * network switches and the touch helpers. Drawings stay symbolic: icons, waves and a few numbers.
 */

private const val TAU = (2.0 * PI).toFloat()
private val vpFull = RectF()

/** Base firmware: a console whose system chip is missing and whose game stays dark, then the chip in place and the game on. */
internal val vpFirmwareBase = PreviewDrawer { c, w, h, t, after, _, d ->
    VitaKit.landscape(c, w, h, d)
    val s = vpFull.apply { set(screen) }
    val sw = s.width()
    val sh = s.height()
    val cx = s.centerX()
    if (!after) {
        // The game is called again and again and nothing comes.
        val p = frac(t / 2.4f)
        val shake = if (p < 0.25f) sin(p * 60f) * sw * 0.012f else 0f
        val y = s.centerY()
        rr(c, cx - sh * 0.3f + shake, y - sh * 0.3f, cx + sh * 0.3f + shake, y + sh * 0.3f, 8f * d, alpha(FAINT, 0.55f))
        rrStroke(c, cx - sh * 0.3f + shake, y - sh * 0.3f, cx + sh * 0.3f + shake, y + sh * 0.3f, 8f * d, alpha(MUTED, 0.6f), d)
        AudioAppKit.chipIcon(c, cx + shake, y, sh * 0.34f, alpha(MUTED, 0.6f))
        AudioAppKit.badge(c, cx + sh * 0.3f + shake, y - sh * 0.3f, sh * 0.09f, false)
        return@PreviewDrawer
    }
    // One loop: the package slides in, its files fill the bar, the game opens.
    val p = frac(t / 5f)
    val open = smooth(0.52f, 0.62f, p) * (1f - smooth(0.95f, 1f, p))
    val slide = ease(p / 0.14f)
    val chipY = lerp(s.top - sh * 0.2f, s.top + sh * 0.4f, slide)
    c.save()
    c.clipRect(s)
    if (open < 1f) {
        AudioAppKit.chipIcon(c, cx, chipY, sh * 0.36f, TEAL)
        glow(c, cx, chipY, sh * 0.36f, TEAL, slide)
        val l = s.left + sw * 0.24f
        bar(c, l, s.top + sh * 0.78f, sw * 0.52f, sh * 0.06f, FAINT)
        bar(c, l, s.top + sh * 0.78f, sw * 0.52f * smooth(0.14f, 0.5f, p), sh * 0.06f, GREEN)
    }
    c.restore()
    if (open > 0f) {
        val hw = sw * 0.5f * open
        val hh = sh * 0.5f * open
        VitaKit.thumb(c, cx - hw, s.centerY() - hh, cx + hw, s.centerY() + hh, false, d)
        AudioAppKit.badge(c, s.right - sh * 0.16f, s.top + sh * 0.16f, sh * 0.09f * open, true)
    }
}

/** Font package: a system message made of empty boxes, then the same message in letters that appear one by one. */
internal val vpFirmwareFonts = PreviewDrawer { c, w, h, t, after, _, d ->
    VitaKit.landscape(c, w, h, d)
    val s = vpFull.apply { set(screen) }
    val sw = s.width()
    val sh = s.height()
    VitaKit.card(c, s.left + sw * 0.1f, s.top + sh * 0.12f, s.right - sw * 0.1f, s.bottom - sh * 0.12f, d)
    val lines = arrayOf("PS VITA", "Aa Bb Cc", "あ 가 Я ß 9")
    val size = sh * 0.15f
    val shown = if (after) frac(t / 4.5f) * 40f else 99f
    var index = 0
    lines.forEachIndexed { row, text ->
        val y = s.top + sh * (0.28f + 0.19f * row)
        val step = sw * 0.066f
        val x0 = s.centerX() - step * (text.length - 1) / 2f
        text.forEachIndexed { i, ch ->
            if (ch != ' ') {
                val x = x0 + i * step
                val on = smooth(index.toFloat(), index + 1.5f, shown)
                if (after) {
                    label(c, ch.toString(), x, y, size, alpha(if (row == 0) TEAL else INK, on))
                } else {
                    rrStroke(c, x - size * 0.28f, y - size * 0.4f, x + size * 0.28f, y + size * 0.4f, d, alpha(MUTED, 0.75f + 0.2f * sin(t * 3f + index)), d)
                }
                index++
            }
        }
    }
    val by = s.top + sh * 0.79f
    val pulse = 0.75f + 0.25f * sin(t * 3f)
    rr(c, s.centerX() - sw * 0.1f, by - sh * 0.055f, s.centerX() + sw * 0.1f, by + sh * 0.055f, sh * 0.055f, alpha(if (after) BLUE else FAINT, pulse))
    if (after) label(c, "OK", s.centerX(), by, size * 0.62f, INK)
}

/** NGS audio: a single faint voice against four voices mixing into the sound output. */
internal val vpNgs = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val cols = intArrayOf(TEAL, ORANGE, BLUE, AMBER)
    val x0 = w * 0.1f
    val x1 = w * 0.66f
    for (i in 0 until 4) {
        val y = h * (0.2f + 0.2f * i)
        val active = after || i == 0
        val amp = if (active) h * 0.06f * (0.7f + 0.3f * sin(t * 2f + i)) else h * 0.004f
        AudioAppKit.wave(c, x0, x1, y, amp, 2.2f + i * 0.4f, t * (3f + i), if (active) cols[i] else alpha(MUTED, 0.5f), 2f * d)
        if (active) line(c, x1, y, w * 0.74f, h * 0.5f, alpha(cols[i], 0.5f), 1.5f * d)
    }
    AudioAppKit.speaker(c, w * 0.8f, h * 0.5f, h * 0.3f, if (after) INK else MUTED)
    AudioAppKit.soundArcs(c, w * 0.8f + h * 0.08f, h * 0.5f, h * 0.3f, if (after) TEAL else FAINT, 3, t * 0.7f, if (after) 1f else 0.5f)
}

/** Microphone switch: games hear the voice, or hear silence with the microphone crossed out. */
internal val vpMicEnable = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val cx = w * 0.3f
    val cy = h * 0.5f
    VitaKit.mic(c, cx, cy, h * 0.55f, if (after) INK else MUTED)
    if (!after) {
        line(c, cx - h * 0.2f, cy + h * 0.25f, cx + h * 0.2f, cy - h * 0.3f, RED, 3f * d)
    } else {
        glow(c, cx, cy - h * 0.1f, h * 0.35f, TEAL, 0.7f + 0.3f * sin(t * 6f))
    }
    // The level meter that a game would read.
    val bx = w * 0.55f
    val n = 9
    for (i in 0 until n) {
        val level = if (after) 0.5f + 0.5f * sin(t * 5f + i * 0.9f) * sin(t * 1.7f + i) else 0f
        val on = level > i / n.toFloat() * 1.1f
        val col = if (!on) alpha(FAINT, 0.7f) else if (i > 6) RED else if (i > 4) AMBER else GREEN
        rr(c, bx + i * w * 0.045f, h * 0.5f - h * 0.05f * (1 + i * 0.3f), bx + i * w * 0.045f + w * 0.03f, h * 0.5f + h * 0.05f * (1 + i * 0.3f), 2f * d, col)
    }
}

/** Microphone input device: a phone's built-in microphone against a wired headset's boom microphone. */
internal val vpMicDevice = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val cx = w * 0.5f
    val cy = h * 0.5f
    val s = h * 0.56f
    if (!after) {
        // A phone with the microphone at its bottom edge.
        rr(c, cx - s * 0.24f, cy - s * 0.46f, cx + s * 0.24f, cy + s * 0.46f, s * 0.07f, 0xFF05070A.toInt())
        rrStroke(c, cx - s * 0.24f, cy - s * 0.46f, cx + s * 0.24f, cy + s * 0.46f, s * 0.07f, RIM, d)
        rr(c, cx - s * 0.2f, cy - s * 0.4f, cx + s * 0.2f, cy + s * 0.36f, s * 0.04f, APP_BG)
        dot(c, cx, cy + s * 0.43f, s * 0.025f, TEAL)
        glow(c, cx, cy + s * 0.43f, s * 0.2f, TEAL, 0.6f + 0.3f * sin(t * 5f))
    } else {
        // A headset: the band, two ear cups and the boom with the microphone at its tip.
        val st = AudioAppKit.stroke
        st.color = INK
        st.strokeWidth = s * 0.05f
        AudioAppKit.rect.set(cx - s * 0.34f, cy - s * 0.4f, cx + s * 0.34f, cy + s * 0.28f)
        c.drawArc(AudioAppKit.rect, 180f, 180f, false, st)
        rr(c, cx - s * 0.42f, cy - s * 0.1f, cx - s * 0.26f, cy + s * 0.24f, s * 0.06f, INK)
        rr(c, cx + s * 0.26f, cy - s * 0.1f, cx + s * 0.42f, cy + s * 0.24f, s * 0.06f, INK)
        line(c, cx - s * 0.34f, cy + s * 0.22f, cx - s * 0.2f, cy + s * 0.44f, INK, s * 0.04f)
        dot(c, cx - s * 0.18f, cy + s * 0.45f, s * 0.05f, TEAL)
        glow(c, cx - s * 0.18f, cy + s * 0.45f, s * 0.2f, TEAL, 0.6f + 0.3f * sin(t * 5f))
    }
}

/** Microphone gain: a weak voice against a boosted one; the level bar shows how loud games hear it. */
internal val vpMicGain = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val amp = if (after) h * 0.3f else h * 0.08f
    AudioAppKit.wave(c, w * 0.08f, w * 0.68f, h * 0.5f, amp * (0.8f + 0.2f * sin(t * 3f)), 3f, t * 4f, if (after) AMBER else TEAL, 2.4f * d)
    line(c, w * 0.08f, h * 0.5f, w * 0.68f, h * 0.5f, 0x22FFFFFF, d)
    val bx = w * 0.8f
    rr(c, bx - w * 0.04f, h * 0.15f, bx + w * 0.04f, h * 0.85f, 4f * d, 0xFF243040.toInt())
    val level = if (after) 0.88f else 0.26f
    val top = h * 0.85f - (h * 0.7f) * level
    rr(c, bx - w * 0.04f, top, bx + w * 0.04f, h * 0.85f, 4f * d, if (after) AMBER else GREEN)
}

/** Camera source: a flat colour and a still image on one side, the live camera feed on the other. */
internal val vpCameraSource = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val l = w * 0.14f
    val r = w * 0.86f
    val top = h * 0.1f
    val bottom = h * 0.84f
    if (!after) {
        // Placeholders: solid colour first, then a still picture, one after the other.
        if (frac(t / 4f) > 0.5f) {
            VitaKit.thumb(c, l, top, r, bottom, false, d)
        } else {
            rr(c, l, top, r, bottom, 8f * d, 0xFF3A6E8F.toInt())
        }
    } else {
        // The live feed: a scene with a figure that moves.
        fill.color = mix(0xFF2A3A55.toInt(), 0xFF5C7BA8.toInt(), 0.5f)
        c.drawRect(l, top, r, bottom, fill)
        dot(c, l + (r - l) * (0.25f + 0.5f * frac(t / 7f)), top + (bottom - top) * 0.28f, (bottom - top) * 0.08f, AMBER)
        val px = lerp(l + (r - l) * 0.3f, l + (r - l) * 0.7f, 0.5f + 0.5f * sin(t * 0.8f))
        dot(c, px, bottom - (bottom - top) * 0.45f, (bottom - top) * 0.1f, 0xFFE3B896.toInt())
        rr(c, px - (bottom - top) * 0.13f, bottom - (bottom - top) * 0.36f, px + (bottom - top) * 0.13f, bottom, (bottom - top) * 0.05f, 0xFF2F6FDE.toInt())
        val shutter = frac(t / 3.2f)
        if (shutter < 0.05f) {
            fill.color = alpha(0xFFFFFFFF.toInt(), 0.3f)
            c.drawRect(l, top, r, bottom, fill)
        }
    }
    rrStroke(c, l, top, r, bottom, 8f * d, RIM, 1.4f * d)
    dot(c, r - 12f * d, top + 12f * d, 4f * d, if (after) RED else FAINT)
}

/** Camera device: the front camera of a phone's display against the camera module on its back. */
internal val vpCameraDevice = PreviewDrawer { c, w, h, t, after, _, d ->
    VitaKit.portrait(c, w, h, d)
    if (!after) {
        AudioAppKit.beginScreen(c, APP_BG)
        val u = screen.width() / 10f
        bar(c, screen.left + u, screen.top + u * 3f, u * 6f, u * 0.6f, alpha(INK, 0.4f))
        bar(c, screen.left + u, screen.top + u * 4.4f, u * 4f, u * 0.6f, alpha(INK, 0.25f))
        AudioAppKit.endScreen(c, false, 0.6f + 0.4f * sin(t * 4f))
    } else {
        AudioAppKit.beginScreen(c, 0xFF1B2433.toInt())
        val u = screen.width() / 10f
        rr(c, screen.left + u * 0.9f, screen.top + u * 1f, screen.left + u * 4.6f, screen.top + u * 4.6f, u * 0.9f, 0xFF0B0F16.toInt())
        for (i in 0 until 2) {
            val cy = screen.top + u * (2.0f + i * 1.6f)
            dot(c, screen.left + u * 2.2f, cy, u * 0.62f, 0xFF2C3A52.toInt())
            dot(c, screen.left + u * 2.2f, cy, u * 0.38f, 0xFF05070A.toInt())
            if (i == 0) glow(c, screen.left + u * 2.2f, cy, u * 1.4f, ORANGE, 0.6f + 0.4f * sin(t * 4f))
        }
        c.restore()
    }
}

/** PSTV mode: the game on a handheld screen against a TV with a gamepad. */
internal val vpPstv = PreviewDrawer { c, w, h, t, after, scene, d ->
    if (!after) {
        VitaKit.landscape(c, w, h, d)
        AudioAppKit.beginScreen(c, BLACK)
        AudioAppKit.game(c, scene, screen, t)
        AudioAppKit.endScreen(c, true)
    } else {
        AudioAppKit.backdrop(c, w, h, d)
        AudioAppKit.tv(c, w / 2f, h * 0.38f, w * 0.7f)
        AudioAppKit.beginScreen(c, BLACK)
        AudioAppKit.game(c, scene, screen, t)
        c.restore()
        // A gamepad under the TV.
        val px = w * 0.5f
        val py = h * 0.88f
        rr(c, px - w * 0.14f, py - h * 0.07f, px + w * 0.14f, py + h * 0.07f, h * 0.07f, 0xFF2B3544.toInt())
        rrStroke(c, px - w * 0.14f, py - h * 0.07f, px + w * 0.14f, py + h * 0.07f, h * 0.07f, RIM, d)
        dot(c, px - w * 0.08f, py, h * 0.03f, INK)
        dot(c, px + w * 0.08f, py, h * 0.03f, INK)
        val press = (t * 2f).toInt() % 4
        for (i in 0 until 4) {
            val a = i * TAU / 4f
            val bx = px + w * 0.035f * kotlin.math.cos(a)
            val by = py + h * 0.035f * sin(a)
            dot(c, bx, by, h * 0.012f, if (i == press) GLYPH_COLORS[i] else MUTED)
        }
    }
}

/** Confirm button: a dialog whose accept button is Cross, then Circle. */
internal val vpConfirmButton = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val cx = w * 0.5f
    val cy = h * 0.5f
    val dw = w * 0.76f
    val dh = h * 0.7f
    vpFull.set(0f, 0f, w, h)
    AudioAppKit.dialog(c, vpFull, cx, cy, dw, dh, 1f)
    bar(c, cx - dw * 0.3f, cy - dh * 0.28f, dw * 0.6f, dh * 0.08f, alpha(INK, 0.8f))
    bar(c, cx - dw * 0.3f, cy - dh * 0.1f, dw * 0.45f, dh * 0.06f, alpha(MUTED, 0.7f))
    val by = cy + dh * 0.28f
    val kind = if (after) 1 else 2
    val press = window(frac(t / 2f), 0.3f, 0.4f, 0.55f, 0.7f)
    val bw = dw * 0.34f
    val bh = dh * 0.24f
    rr(c, cx - dw * 0.4f, by - bh / 2f, cx - dw * 0.4f + bw, by + bh / 2f, bh / 2f, 0xFF243040.toInt())
    bar(c, cx - dw * 0.4f + bw * 0.25f, by, bw * 0.5f, bh * 0.2f, alpha(MUTED, 0.8f))
    val ax = cx + dw * 0.4f - bw
    rr(c, ax, by - bh / 2f, ax + bw, by + bh / 2f, bh / 2f, mix(TEAL, BLACK, 0.15f * press))
    AudioAppKit.faceGlyph(c, kind, ax + bw / 2f, by, bh * (1f + 0.15f * press), 0xFF08201D.toInt(), bh * 0.1f)
    glow(c, ax + bw / 2f, by, bh * 1.2f, GLYPH_COLORS[kind], 0.5f * press)
}

/** Quick bar: double-tapping the game brings up a bar with the quick actions. */
internal val vpQuickBar = PreviewDrawer { c, w, h, t, after, scene, d ->
    VitaKit.landscape(c, w, h, d)
    AudioAppKit.beginScreen(c, BLACK)
    AudioAppKit.game(c, scene, screen, t)
    val u = screen.height() / 10f
    val p = frac(t / 4.2f)
    if (after) {
        val show = window(p, 0.2f, 0.32f, 0.8f, 0.92f)
        if (show > 0f) {
            val bw = u * 8.2f
            val top = screen.bottom - u * 2.4f - u * 0.6f * (1f - ease(show))
            rr(c, screen.centerX() - bw / 2f, top, screen.centerX() + bw / 2f, top + u * 1.6f, u * 0.8f, alpha(0xFF10161F.toInt(), 0.92f * show))
            for (i in 0 until 5) {
                val x = screen.centerX() - bw / 2f + u * 0.9f + i * u * 1.6f
                val col = alpha(if (i == 4) TEAL else INK, show)
                when (i) {
                    0 -> AudioAppKit.saveLoad(c, x, top + u * 0.8f, u * 1f, col, true)
                    1 -> AudioAppKit.saveLoad(c, x, top + u * 0.8f, u * 1f, col, false)
                    2 -> rrStroke(c, x - u * 0.4f, top + u * 0.45f, x + u * 0.4f, top + u * 1.15f, u * 0.1f, col, u * 0.12f)
                    3 -> { rr(c, x - u * 0.3f, top + u * 0.4f, x - u * 0.1f, top + u * 1.2f, u * 0.05f, col); rr(c, x + u * 0.1f, top + u * 0.4f, x + u * 0.3f, top + u * 1.2f, u * 0.05f, col) }
                    else -> for (k in -1..1) line(c, x - u * 0.4f, top + u * (0.8f + k * 0.28f), x + u * 0.4f, top + u * (0.8f + k * 0.28f), col, u * 0.12f)
                }
            }
        }
        // Two quick taps on the screen.
        val tap = window(p, 0.08f, 0.1f, 0.2f, 0.22f)
        if (tap > 0f) AudioAppKit.finger(c, screen.centerX(), screen.centerY(), u * 0.8f, if ((p * 40f).toInt() % 2 == 0) 1f else 0.4f)
    } else if (window(p, 0.08f, 0.1f, 0.2f, 0.22f) > 0f) {
        AudioAppKit.finger(c, screen.centerX(), screen.centerY(), u * 0.8f, 0.6f)
    }
    AudioAppKit.endScreen(c, true)
}

/** PSN sign-in state: an offline, signed-out profile against a signed-in profile with an online dot. */
internal val vpPsn = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val cx = w * 0.5f
    val cy = h * 0.46f
    val r = h * 0.24f
    dot(c, cx, cy, r, if (after) 0xFF2F6FDE.toInt() else 0xFF2B3544.toInt())
    dot(c, cx, cy - r * 0.25f, r * 0.32f, if (after) INK else MUTED)
    rr(c, cx - r * 0.55f, cy + r * 0.15f, cx + r * 0.55f, cy + r * 0.85f, r * 0.3f, if (after) INK else MUTED)
    val ox = cx + r * 0.75f
    val oy = cy + r * 0.72f
    dot(c, ox, oy, r * 0.26f, 0xFF0E141C.toInt())
    dot(c, ox, oy, r * 0.18f, if (after) GREEN else RED)
    if (after) glow(c, ox, oy, r * 0.6f, GREEN, 0.5f + 0.3f * sin(t * 3f))
    chip(c, "PSN", cx, h * 0.84f, h * 0.075f, INK, alpha(if (after) GREEN else FAINT, 0.55f))
}

/** HTTP features: games that try to reach a server get no answer, or get one back. */
internal val vpHttp = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val y = h * 0.5f
    val gx = w * 0.18f
    val sx = w * 0.82f
    rr(c, gx - h * 0.14f, y - h * 0.1f, gx + h * 0.14f, y + h * 0.1f, 5f * d, 0xFF243040.toInt())
    label(c, "GET", gx, y, h * 0.075f, INK)
    AudioAppKit.server(c, sx, y, h * 0.4f, if (after) TEAL else FAINT, t)
    line(c, gx + h * 0.18f, y, sx - h * 0.3f, y, alpha(if (after) TEAL else FAINT, 0.5f), 1.6f * d)
    val p = frac(t / 1.8f)
    if (after) {
        val out = (p * 2f).coerceAtMost(1f)
        dot(c, lerp(gx + h * 0.18f, sx - h * 0.3f, if (p < 0.5f) out else 1f - (p - 0.5f) * 2f), y, 4f * d, if (p < 0.5f) AMBER else GREEN)
    } else {
        val out = smooth(0f, 0.5f, p)
        val x = lerp(gx + h * 0.18f, w * 0.52f, out)
        dot(c, x, y, 4f * d, alpha(AMBER, 1f - smooth(0.5f, 0.6f, p)))
        AudioAppKit.cross(c, w * 0.52f, y, h * 0.14f, alpha(RED, smooth(0.45f, 0.6f, p)))
    }
}

/** File loading delay: files reach the game quickly, or only after a pause between each. */
internal val vpFileLoadingDelay = PreviewDrawer { c, w, h, t, after, scene, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val y = h * 0.5f
    val x0 = w * 0.12f
    val x1 = w * 0.78f
    line(c, x0, y, x1, y, alpha(MUTED, 0.4f), 2f * d)
    val period = if (after) 2.4f else 0.8f
    val n = 4
    for (i in 0 until n) {
        val k = frac(t / period + i.toFloat() / n)
        val x = lerp(x0, x1, k)
        AudioAppKit.file(c, x, y - h * 0.05f, h * 0.26f, alpha(AudioAppKit.coverColor(i + 3), if (k < 0.92f) 1f else 0.4f))
    }
    rr(c, x1 + w * 0.02f, y - h * 0.16f, x1 + w * 0.14f, y + h * 0.16f, 5f * d, 0xFF243040.toInt())
    AudioAppKit.chipIcon(c, x1 + w * 0.08f, y, h * 0.2f, TEAL)
    if (after) AudioAppKit.clock(c, w * 0.45f, h * 0.2f, h * 0.2f, AMBER, t)
}

/** Touch mode switch: a small button in the corner of the game that turns the touch controls on and off. */
internal val vpTouchSwitch = PreviewDrawer { c, w, h, t, after, scene, d ->
    VitaKit.landscape(c, w, h, d)
    AudioAppKit.beginScreen(c, BLACK)
    AudioAppKit.game(c, scene, screen, t)
    val u = screen.height() / 10f
    if (after) {
        val p = frac(t / 3.6f)
        val on = p < 0.5f
        val bx = screen.right - u * 2.6f
        val by = screen.top + u * 1.2f
        rr(c, bx - u * 1.1f, by - u * 0.55f, bx + u * 1.1f, by + u * 0.55f, u * 0.55f, alpha(0xFF10161F.toInt(), 0.9f))
        val knob = if (on) bx + u * 0.55f else bx - u * 0.55f
        dot(c, knob, by, u * 0.4f, if (on) TEAL else MUTED)
        if (window(p, 0.46f, 0.5f, 0.52f, 0.56f) > 0f || window(p, 0.96f, 0.99f, 1f, 1f) > 0f) {
            AudioAppKit.finger(c, bx, by + u * 0.4f, u * 0.6f, 1f)
        }
    }
    AudioAppKit.endScreen(c, true)
}

/** Button profile: the same four face buttons with Cross/Circle swapped, or the Nintendo layout. */
internal val vpButtonProfile = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val cx = w * 0.5f
    val cy = h * 0.5f
    val s = h * 0.22f
    // Positions top, right, bottom, left hold the glyph chosen by the profile.
    val standard = intArrayOf(0, 1, 2, 3)
    val swapped = intArrayOf(0, 2, 1, 3)
    val nintendo = intArrayOf(3, 2, 1, 0)
    val layout = if (!after) standard else if ((t / 2.4f).toInt() % 2 == 0) swapped else nintendo
    val dx = intArrayOf(0, 1, 0, -1)
    val dy = intArrayOf(-1, 0, 1, 0)
    for (i in 0 until 4) {
        val x = cx + dx[i] * s
        val y = cy + dy[i] * s
        val g = layout[i]
        dot(c, x, y, s * 0.42f, alpha(GLYPH_COLORS[g], 0.22f))
        ring(c, x, y, s * 0.42f, alpha(GLYPH_COLORS[g], 0.8f), 1.6f * d)
        AudioAppKit.faceGlyph(c, g, x, y, s * 0.8f, GLYPH_COLORS[g], s * 0.08f)
    }
}
