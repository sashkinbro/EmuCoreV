// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.BLUE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.FAINT
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.INK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.MUTED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ORANGE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.PANEL
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.PANEL_HI
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.RED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.TEAL
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.alpha
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.bar
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.chip
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.dot
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.frac
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.glow
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.label
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.line
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.mix
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.path
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ring
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rr
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rrStroke
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.smooth
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.stroke
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.exp
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.sin

private const val aaTAU = (2.0 * PI).toFloat()

// ---- Shared audio pieces ------------------------------------------------------------------------

/** A dark rounded "studio" panel that the audio drawings sit in. */
private fun aaAudioPanel(c: Canvas, l: Float, t: Float, r: Float, b: Float) {
    rr(c, l, t, r, b, (b - t) * 0.16f, 0xCC111925.toInt())
    rrStroke(c, l, t, r, b, (b - t) * 0.16f, 0xFF263243.toInt(), AudioAppKit.dp)
}

/** A rich music-like aaSignal at time [x] (seconds), normalised to about -1..1. [detail] 0..1 adds overtones. */
private fun aaSignal(x: Float, detail: Float): Float {
    val env = 0.55f + 0.45f * sin(x * 1.7f) * sin(x * 0.63f + 1f)
    return env * (sin(x * 9f) * 0.62f + sin(x * 23f + 1.3f) * 0.25f * detail + sin(x * 41f + 0.4f) * 0.13f * detail)
}

/**
 * A scrolling waveform between [x0] and [x1] centred on [cy]. Each column shows the aaSignal at
 * `t - distance`, so it streams from left to right like a aaScope. [ampAt] can carve gaps or spikes.
 */
private inline fun aaScope(
    c: Canvas, x0: Float, x1: Float, cy: Float, amp: Float, t: Float, detail: Float, color: Int, width: Float,
    speed: Float = 1f, span: Float = 0.9f, ampAt: (Float) -> Float = { 1f }
) {
    path.reset()
    val steps = 150
    for (i in 0..steps) {
        val f = i / steps.toFloat()
        val tx = (t - (1f - f) * span) * speed
        val taper = smooth(0f, 0.06f, f) * smooth(1f, 0.94f, f)
        val y = cy - amp * taper * ampAt(f) * aaSignal(tx * 3f, detail)
        val x = x0 + (x1 - x0) * f
        if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
    }
    stroke.color = color
    stroke.strokeWidth = width
    c.drawPath(path, stroke)
}

/** A speaker with sound arcs whose strength follows [level]. */
private fun aaLoudSpeaker(c: Canvas, x: Float, y: Float, s: Float, t: Float, level: Float, color: Int = INK) {
    glow(c, x, y, s * 1.1f, TEAL, 0.35f + level * 0.6f)
    AudioAppKit.speaker(c, x, y, s, color)
    if (level > 0.02f) AudioAppKit.soundArcs(c, x + s * 0.12f, y, s, TEAL, 3, frac(t * 1.1f), level.coerceIn(0f, 1f))
}

/** A horizontal aaSlider with a filled part, a knob and a value chip. */
private fun aaSlider(c: Canvas, x0: Float, x1: Float, y: Float, value: Float, color: Int, valueText: String, h: Float, dim: Float = 0f) {
    val th = h * 0.022f
    rr(c, x0, y - th, x1, y + th, th, FAINT)
    val kx = x0 + (x1 - x0) * value
    rr(c, x0, y - th, kx, y + th, th, alpha(color, 1f - dim * 0.6f))
    glow(c, kx, y, h * 0.06f, color, 1f - dim)
    dot(c, kx, y, h * 0.038f, mix(INK, MUTED, dim))
    chip(c, valueText, x1 + h * 0.21f, y, h * 0.06f, INK, PANEL_HI)
}

/** A small level aaMeter: [n] bars that bounce with the music, scaled by [level]. */
private fun aaMeter(c: Canvas, right: Float, bottom: Float, h: Float, t: Float, level: Float, n: Int = 6) {
    val bw = h * 0.03f
    val x = right - n * bw * 1.6f
    for (i in 0 until n) {
        val v = level * (0.35f + 0.65f * abs(sin(t * (2.3f + i * 1.37f) + i * 2.1f)))
        val bh = h * 0.28f * v
        val col = if (v > 0.82f) ORANGE else if (v > 0.6f) AMBER else TEAL
        rr(c, x + i * bw * 1.6f, bottom - bh, x + i * bw * 1.6f + bw, bottom, bw * 0.4f, col)
    }
}

/**
 * The delay from a button press to the sound: a pad button lights up, a pulse runs along a ruler, the
 * speaker answers. [latency] is the delay as a share of the 2-second loop; [crackle] adds dropouts.
 */
private fun aaPressToSound(c: Canvas, w: Float, h: Float, t: Float, latency: Float, ms: String, crackle: Boolean) {
    val p = frac(t / 2f)
    val press = 0.08f
    val arrive = press + latency
    val bx = w * 0.13f
    val sx = w * 0.86f
    val y = h * 0.42f
    // The button being pressed.
    val pressed = AudioAppKit.window(p, press - 0.01f, press, press + 0.08f, press + 0.16f)
    glow(c, bx, y, h * 0.2f, BLUE, 0.4f + pressed)
    dot(c, bx, y + h * 0.015f, h * 0.1f, 0xFF0A0F16.toInt())
    dot(c, bx, y + h * 0.01f * pressed, h * 0.1f, mix(0xFF2A3646.toInt(), 0xFF35507A.toInt(), pressed))
    AudioAppKit.faceGlyph(c, 1, bx, y + h * 0.01f * pressed, h * 0.13f, mix(0xFFFF6B6B.toInt(), INK, pressed * 0.5f), h * 0.016f)
    // The ruler with the travelling pulse.
    val rx0 = bx + h * 0.16f
    val rx1 = sx - h * 0.16f
    line(c, rx0, y, rx1, y, FAINT, h * 0.012f)
    for (i in 0..10) {
        val x = rx0 + (rx1 - rx0) * i / 10f
        line(c, x, y - h * 0.025f, x, y + h * 0.025f, FAINT, h * 0.008f)
    }
    if (p in press..arrive) {
        val k = (p - press) / (arrive - press)
        val x = rx0 + (rx1 - rx0) * k
        line(c, rx0, y, x, y, alpha(AMBER, 0.8f), h * 0.014f)
        glow(c, x, y, h * 0.07f, AMBER, 1.2f)
        dot(c, x, y, h * 0.02f, 0xFFFFF1C9.toInt())
    } else if (p > arrive) {
        line(c, rx0, y, rx1, y, alpha(AMBER, 0.5f * (1f - smooth(arrive, arrive + 0.25f, p))), h * 0.014f)
    }
    val sounding = AudioAppKit.window(p, arrive, arrive + 0.02f, arrive + 0.3f, arrive + 0.45f)
    aaLoudSpeaker(c, sx, y, h * 0.2f, t, sounding)
    chip(c, ms, (rx0 + rx1) / 2f, y - h * 0.13f, h * 0.06f, INK, alpha(AMBER, 0.28f))
    // The sound itself, below: clean, or with dropouts when the device buffer is too small.
    val wy = h * 0.76f
    aaScope(c, w * 0.08f, w * 0.92f, wy, h * 0.11f, t, 0.8f, alpha(TEAL, 0.9f), h * 0.011f) { f ->
        if (!crackle) 1f else {
            val g = frac(f * 3.2f - t * 0.7f)
            if (g < 0.07f) 0f else 1f
        }
    }
    if (crackle) {
        for (i in 0 until 3) {
            val f = frac((i + t * 0.7f) / 3.2f)
            val x = w * 0.08f + w * 0.84f * f
            if (f > 0.05f && f < 0.95f) {
                line(c, x, wy - h * 0.12f, x + h * 0.02f, wy + h * 0.1f, RED, h * 0.01f)
                glow(c, x, wy, h * 0.05f, RED, 0.8f)
            }
        }
    }
}

// ---- Drawers ------------------------------------------------------------------------------------

/** Lightweight SPU2: off = rich sound with reverb echoes and a busy CPU; on = flatter sound, light CPU. */
private val aaLightweightSpu2 = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    aaAudioPanel(c, w * 0.05f, h * 0.08f, w * 0.95f, h * 0.62f)
    val cy = h * 0.35f
    if (!after) {
        // Reverb: delayed, fading copies of the same sound.
        for (k in 3 downTo 1) {
            aaScope(c, w * 0.08f, w * 0.92f, cy, h * 0.17f * (1f - k * 0.22f), t - k * 0.09f, 1f, alpha(BLUE, 0.5f - k * 0.12f), h * 0.009f)
        }
    }
    aaScope(c, w * 0.08f, w * 0.92f, cy, h * 0.17f, t, if (after) 0.2f else 1f, TEAL, h * 0.013f)
    // CPU load: a chip and a aaMeter.
    val load = if (after) 0.32f + 0.03f * sin(t * 3f) else 0.8f + 0.06f * sin(t * 4.3f)
    val my = h * 0.79f
    AudioAppKit.chipIcon(c, w * 0.12f, my, h * 0.16f, if (after) TEAL else ORANGE)
    val x0 = w * 0.22f
    val x1 = w * 0.74f
    rr(c, x0, my - h * 0.04f, x1, my + h * 0.04f, h * 0.04f, PANEL)
    val col = if (after) TEAL else mix(AMBER, RED, smooth(0.7f, 0.9f, load))
    rr(c, x0, my - h * 0.04f, x0 + (x1 - x0) * load, my + h * 0.04f, h * 0.04f, col)
    glow(c, x0 + (x1 - x0) * load, my, h * 0.07f, col, 0.8f)
    chip(c, if (after) "32%" else "80%", w * 0.85f, my, h * 0.07f, INK, PANEL_HI)
}

/** Audio backend: OpenSL ES queues several buffers (later, steady); AAudio goes almost straight through. */
private val aaAudioBackend = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val y = h * 0.42f
    val cx = w * 0.12f
    val sx = w * 0.85f
    AudioAppKit.chipIcon(c, cx, y, h * 0.2f, TEAL)
    val blocks = if (after) 1 else 4
    val travel = if (after) 0.35f else 1.15f
    val p = frac(t / 1.6f)
    // The buffer queue between the emulator and the speaker.
    val qx0 = w * 0.24f
    val qx1 = w * 0.7f
    rr(c, qx0, y - h * 0.09f, qx1, y + h * 0.09f, h * 0.09f, PANEL)
    rrStroke(c, qx0, y - h * 0.09f, qx1, y + h * 0.09f, h * 0.09f, 0xFF2A3646.toInt(), d)
    val bw = (qx1 - qx0 - h * 0.06f) / 4f
    for (i in 0 until blocks) {
        val l = qx1 - h * 0.03f - (i + 1) * bw
        val pulse = 0.5f + 0.5f * sin(t * 6f - i * 0.9f)
        rr(c, l + h * 0.012f, y - h * 0.06f, l + bw - h * 0.012f, y + h * 0.06f, h * 0.035f, mix(0xFF2B6F69.toInt(), TEAL, pulse * 0.5f))
    }
    val k = (p / (travel / 1.6f)).coerceIn(0f, 1f)
    if (k < 1f) {
        val x = cx + (sx - cx) * k
        glow(c, x, y, h * 0.08f, AMBER, 1.2f)
        dot(c, x, y, h * 0.022f, 0xFFFFF1C9.toInt())
    }
    val sounding = AudioAppKit.window(p, travel / 1.6f, travel / 1.6f + 0.02f, travel / 1.6f + 0.25f, travel / 1.6f + 0.4f)
    aaLoudSpeaker(c, sx, y, h * 0.2f, t, 0.2f + sounding)
    chip(c, if (after) "10 ms" else "40 ms", w * 0.5f, h * 0.68f, h * 0.075f, INK, alpha(if (after) TEAL else AMBER, 0.3f))
    // How many hops the sound takes, as dots.
    for (i in 0 until blocks) dot(c, w * 0.5f - (blocks - 1) * h * 0.04f + i * h * 0.08f, h * 0.84f, h * 0.022f, if (after) TEAL else AMBER)
}

/** Volume and fast-forward volume: the same music at a low and at a high level. */
private fun aaVolumeDrawer(fastForward: Boolean) = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val level = if (after) 1f else 0.3f
    val y = h * 0.4f
    aaLoudSpeaker(c, w * 0.13f, y, h * 0.22f, t, level)
    if (fastForward) {
        dot(c, w * 0.13f + h * 0.12f, y - h * 0.16f, h * 0.07f, AMBER)
        AudioAppKit.fastForward(c, w * 0.13f + h * 0.12f, y - h * 0.16f, h * 0.09f, 0xFF231A08.toInt())
    }
    val speed = if (fastForward) 2.6f else 1f
    aaScope(c, w * 0.28f, w * 0.78f, y, h * 0.24f * level, t, 0.8f, TEAL, h * 0.013f, speed)
    aaMeter(c, w * 0.95f, y + h * 0.16f, h, t * speed, level)
    aaSlider(c, w * 0.1f, w * 0.78f, h * 0.8f, if (after) 1f else 0.3f, TEAL, if (after) "100%" else "30%", h)
}

/** Mute: the sound stops, but the volume aaSlider keeps its saved level. */
private val aaAudioMute = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val y = h * 0.4f
    if (after) {
        AudioAppKit.speaker(c, w * 0.13f, y, h * 0.22f, MUTED)
        AudioAppKit.cross(c, w * 0.13f + h * 0.13f, y, h * 0.12f, RED, h * 0.022f)
        line(c, w * 0.28f, y, w * 0.78f, y, alpha(MUTED, 0.6f), h * 0.01f)
    } else {
        aaLoudSpeaker(c, w * 0.13f, y, h * 0.22f, t, 0.85f)
        aaScope(c, w * 0.28f, w * 0.78f, y, h * 0.2f, t, 0.8f, TEAL, h * 0.013f)
    }
    aaMeter(c, w * 0.95f, y + h * 0.16f, h, t, if (after) 0.02f else 0.85f)
    aaSlider(c, w * 0.1f, w * 0.78f, h * 0.8f, 0.8f, TEAL, "80%", h, dim = if (after) 1f else 0f)
}

/** Interpolation: the same samples joined as hard steps (nearest) or as a smooth curve (Gaussian). */
private val aaAudioInterpolation = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    aaAudioPanel(c, w * 0.05f, h * 0.1f, w * 0.95f, h * 0.9f)
    val x0 = w * 0.09f
    val x1 = w * 0.91f
    val cy = h * 0.5f
    val amp = h * 0.27f
    val n = 14
    val step = (x1 - x0) / n
    val shift = frac(t * 0.5f)
    fun sample(i: Float) = sin((i - shift * 2f) * 0.75f) * 0.75f + sin((i - shift * 2f) * 1.9f + 1f) * 0.25f
    // Faint grid.
    for (i in 0..n) line(c, x0 + i * step, h * 0.18f, x0 + i * step, h * 0.82f, 0x14FFFFFF, d)
    path.reset()
    if (after) {
        val steps = 160
        for (k in 0..steps) {
            val f = k / steps.toFloat() * n
            val x = x0 + f * step
            val y = cy - amp * sample(f)
            if (k == 0) path.moveTo(x, y) else path.lineTo(x, y)
        }
    } else {
        for (i in 0 until n) {
            val y = cy - amp * sample(i.toFloat())
            val x = x0 + i * step
            if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
            path.lineTo(x + step, y)
        }
    }
    stroke.color = if (after) TEAL else AMBER
    stroke.strokeWidth = h * 0.014f
    c.drawPath(path, stroke)
    for (i in 0..n) {
        val x = x0 + i * step
        val y = cy - amp * sample(i.toFloat())
        glow(c, x, y, h * 0.035f, INK, 0.6f)
        dot(c, x, y, h * 0.014f, INK)
    }
}

/**
 * Synchronization: the emulation speed dips now and then (top graph). Without TimeStretch the sound
 * breaks up and its pitch wobbles; with it the sound stays whole and steady.
 */
private val aaAudioSyncMode = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    fun speedAt(time: Float): Float {
        val ph = frac(time / 3f)
        return 1f - 0.28f * exp(-((ph - 0.5f) * (ph - 0.5f)) / 0.006f)
    }
    val x0 = w * 0.07f
    val x1 = w * 0.76f
    val span = 2.2f
    // Speed graph; the audio below shares its time axis, so each dip lines up with its effect.
    aaAudioPanel(c, w * 0.04f, h * 0.07f, w * 0.96f, h * 0.36f)
    path.reset()
    val steps = 90
    for (i in 0..steps) {
        val f = i / steps.toFloat()
        val v = speedAt(t - (1f - f) * span)
        val x = x0 + (x1 - x0) * f
        val y = h * 0.3f - (v - 0.6f) / 0.4f * h * 0.18f
        if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
    }
    stroke.color = AMBER
    stroke.strokeWidth = h * 0.011f
    c.drawPath(path, stroke)
    val now = speedAt(t)
    val pct = (floor(now * 100f / 2f) * 2f).toInt().coerceIn(70, 100)
    chip(c, aaPCT[pct - 70], w * 0.86f, h * 0.215f, h * 0.065f, INK, alpha(if (pct < 95) ORANGE else TEAL, 0.3f))
    // The audio, streaming on the same clock.
    val wy = h * 0.66f
    val sx = w * 0.87f
    if (after) {
        aaScope(c, x0, x1, wy, h * 0.17f, t, 0.35f, TEAL, h * 0.013f, span = span)
        aaLoudSpeaker(c, sx, wy, h * 0.15f, t, 0.8f)
    } else {
        aaScope(c, x0, x1, wy, h * 0.17f, t, 0.35f, alpha(ORANGE, 0.95f), h * 0.013f, span = span) { f ->
            if (speedAt(t - (1f - f) * span) < 0.9f) 0f else 1f
        }
        // Crackles where the sound breaks off and comes back.
        val n = 80
        for (i in 1..n) {
            val fa = (i - 1) / n.toFloat()
            val fb = i / n.toFloat()
            val va = speedAt(t - (1f - fa) * span) < 0.9f
            val vb = speedAt(t - (1f - fb) * span) < 0.9f
            if (va != vb) {
                val x = x0 + (x1 - x0) * fb
                line(c, x - h * 0.015f, wy - h * 0.13f, x + h * 0.015f, wy + h * 0.11f, RED, h * 0.01f)
                glow(c, x, wy, h * 0.06f, RED, 0.8f)
            }
        }
        val broken = speedAt(t) < 0.9f
        aaLoudSpeaker(c, sx, wy, h * 0.15f, t, if (broken) 0f else 0.8f)
        if (broken) glow(c, sx, wy, h * 0.18f, RED, 1f)
    }
}

private val aaPCT = Array(31) { "${70 + it}%" }

/**
 * Buffer size: a small buffer runs dry and crackles but answers quickly; a large one stays full and
 * clean but the sound comes later.
 */
private val aaAudioBufferSize = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val y = h * 0.34f
    AudioAppKit.chipIcon(c, w * 0.1f, y, h * 0.16f, TEAL)
    // The tank: its length is the buffer size; the fill is how much sound is waiting.
    val x0 = w * 0.2f
    val cap = if (after) w * 0.56f else w * 0.16f
    val x1 = x0 + cap
    val level = if (after) 0.82f + 0.08f * sin(t * 2.3f) else (0.45f + 0.55f * sin(t * 2.1f)).coerceIn(0f, 1f)
    rr(c, x0, y - h * 0.09f, x1, y + h * 0.09f, h * 0.05f, PANEL)
    val dry = level < 0.08f
    rr(c, x0 + h * 0.015f, y - h * 0.07f, x0 + h * 0.015f + (cap - h * 0.03f) * level, y + h * 0.07f, h * 0.04f, if (dry) RED else TEAL)
    // Block seams, so the tank reads as stacked chunks of audio.
    var sx = x0 + h * 0.1f
    while (sx < x1 - h * 0.02f) {
        line(c, sx, y - h * 0.07f, sx, y + h * 0.07f, 0x55000000, d)
        sx += h * 0.1f
    }
    rrStroke(c, x0, y - h * 0.09f, x1, y + h * 0.09f, h * 0.05f, 0xFF2D3A4C.toInt(), d)
    val spk = x1 + h * 0.22f
    aaLoudSpeaker(c, spk, y, h * 0.17f, t, if (dry) 0f else 0.8f)
    if (dry) {
        glow(c, spk, y, h * 0.2f, RED, 1.2f)
        label(c, "!", spk + h * 0.16f, y - h * 0.1f, h * 0.12f, RED)
    }
    aaDelayBar(c, w, h, h * 0.74f, if (after) 0.62f else 0.12f, if (after) "200 ms" else "30 ms")
}

/** A ruler from the left edge whose length is the added delay, with its value. */
private fun aaDelayBar(c: Canvas, w: Float, h: Float, ly: Float, length: Float, ms: String) {
    val lx0 = w * 0.1f
    val lx1 = lx0 + length * w
    line(c, lx0, ly, lx1, ly, alpha(AMBER, 0.8f), h * 0.014f)
    line(c, lx0, ly - h * 0.05f, lx0, ly + h * 0.05f, AMBER, h * 0.012f)
    line(c, lx1, ly - h * 0.05f, lx1, ly + h * 0.05f, AMBER, h * 0.012f)
    chip(c, ms, lx1 + h * 0.3f, ly, h * 0.07f, INK, PANEL_HI)
}

/** Minimal output latency: off = latency set by hand on a aaSlider; on = Android picks a tiny burst-sized buffer. */
private val aaAudioMinimalLatency = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val y = h * 0.3f
    if (after) {
        // A aaSparkle: picked automatically. Small blocks snap onto the device's burst grid.
        aaSparkle(c, w * 0.12f, y, h * 0.16f, TEAL, t)
        val x0 = w * 0.24f
        val cell = w * 0.045f
        for (i in 0 until 12) {
            val x = x0 + i * cell
            line(c, x, y - h * 0.08f, x, y + h * 0.08f, 0x22FFFFFF, d)
        }
        val p = frac(t * 1.2f)
        for (i in 0 until 2) {
            val l = x0 + (i + p) * cell
            rr(c, l + d, y - h * 0.05f, l + cell - d, y + h * 0.05f, h * 0.02f, TEAL)
        }
    } else {
        val drag = 0.5f + 0.06f * sin(t * 1.4f)
        aaSlider(c, w * 0.12f, w * 0.72f, y, drag, AMBER, "60 ms", h)
        AudioAppKit.finger(c, w * 0.12f + w * 0.6f * drag, y, h * 0.055f, 0f)
    }
    aaDelayBar(c, w, h, h * 0.72f, if (after) 0.1f else 0.5f, if (after) "8 ms" else "60 ms")
}

/** A four-point aaSparkle: "chosen automatically". */
private fun aaSparkle(c: Canvas, x: Float, y: Float, s: Float, color: Int, t: Float) {
    glow(c, x, y, s * 0.8f, color, 0.8f + 0.3f * sin(t * 3f))
    path.reset()
    path.moveTo(x, y - s * 0.5f)
    path.quadTo(x, y, x + s * 0.5f, y)
    path.quadTo(x, y, x, y + s * 0.5f)
    path.quadTo(x, y, x - s * 0.5f, y)
    path.quadTo(x, y, x, y - s * 0.5f)
    AudioAppKit.fill.color = color
    c.drawPath(path, AudioAppKit.fill)
    val k = 0.5f + 0.5f * sin(t * 4f)
    AudioAppKit.fill.color = alpha(color, 0.6f + 0.4f * k)
    c.drawCircle(x + s * 0.42f, y - s * 0.4f, s * 0.08f * (0.6f + k * 0.4f), AudioAppKit.fill)
}

/** Output latency: the press-to-sound delay is short (but may crackle) or long and clean. */
private val aaAudioOutputLatency = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    aaPressToSound(c, w, h, t, if (after) 0.42f else 0.08f, if (after) "120 ms" else "20 ms", crackle = !after)
}

// ---- Registry part ------------------------------------------------------------------------------

internal val audioAppAudioEntries: List<Pair<Int, CustomPreview>> by lazy {
    listOf(
        R.string.settings_help_audio_volume to CustomPreview(
            aaVolumeDrawer(false), labels = R.string.help_preview_less to R.string.help_preview_more
        ),
    )
}
