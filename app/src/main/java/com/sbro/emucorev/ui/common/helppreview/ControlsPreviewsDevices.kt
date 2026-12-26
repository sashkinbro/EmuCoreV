// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.max
import kotlin.math.sin

/*
 * Device previews: touch haptics, controller rumble, player assignment, hotkeys and remaps. Each one is a
 * small scene of devices on the dark panel.
 */

/** A burst of light, as when something explodes in the game. */
private fun burst(c: Canvas, x: Float, y: Float, r: Float, k: Float) {
    if (k <= 0.01f) return
    Ck.glow(c, x, y, r, Ck.GOLD, k)
    Ck.stroke.color = Ck.alpha(Ck.GOLD, k)
    Ck.stroke.strokeWidth = max(1.6f * Ck.d, r * 0.12f)
    for (i in 0 until 8) {
        val a = i * PI.toFloat() / 4f + 0.3f
        c.drawLine(x + cos(a) * r * 0.45f, y + sin(a) * r * 0.45f, x + cos(a) * r * (0.75f + 0.35f * k), y + sin(a) * r * (0.75f + 0.35f * k), Ck.stroke)
    }
    Ck.fill.color = Ck.alpha(0xFFFFF3C4.toInt(), k)
    c.drawCircle(x, y, r * 0.32f, Ck.fill)
}

/** Haptic envelope of one tap at [p] seconds into the cycle: a press pulse and a lighter release pulse. */
private fun tapEnvelope(p: Float, press: Float, release: Float): Float {
    val e1 = if (p >= press) exp(-(p - press) * 16f) else 0f
    val e2 = if (p >= release) 0.45f * exp(-(p - release) * 20f) else 0f
    return e1 + e2
}

/** Touch haptics: tapping an on-screen button makes the phone tick, or stay still; [amps] set how hard. */
internal class PhoneTapDrawer(
    private val ampBefore: Float,
    private val ampAfter: Float,
    private val tagBefore: String? = null,
    private val tagAfter: String? = null
) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val cycle = 1.4f
        val p = Ck.frac(t / cycle) * cycle
        val contact = Ck.window(p, 0.15f, 0.42f, 0.05f)
        val amp = if (after) ampAfter else ampBefore
        val env = tapEnvelope(p, 0.15f, 0.42f) * amp
        val shake = env * sin(p * 150f) * h * 0.014f
        val cx = w * 0.5f + shake
        val cy = h * 0.47f
        val pw = h * 1.0f
        val ph = pw * 0.46f
        Ck.buzz(c, cx, cy, pw / 2f, ph * 0.5f, env * 1.6f, t)
        val save = Ck.phoneBegin(c, cx, cy, pw, ph, 0f)
        Ck.miniGame(c, Ck.screen, 0.75f)
        Ck.miniOverlay(c, Ck.screen, 0.95f, Ck.CROSS, contact)
        val s = Ck.screen.height()
        val fx = Ck.screen.right - s * 0.3f
        val fy = Ck.screen.top + s * 0.55f + s * 0.15f
        c.restoreToCount(save)
        Ck.finger(c, fx, fy - (1f - contact) * s * 0.12f, s * 0.14f, contact)
        val tag = if (after) tagAfter else tagBefore
        if (tag != null) Ck.tag(c, tag, w * 0.5f, h * 0.88f, h * 0.06f, Ck.AMBER)
        else if (amp <= 0f) Ck.ban(c, w * 0.5f + pw * 0.56f, cy - ph * 0.5f, h * 0.045f)
    }
}

/** A press-and-release haptic pair: strength and length of each pulse. */
internal class HapticFeel(val pressAmp: Float, val pressLen: Float, val releaseAmp: Float, val releaseLen: Float)

private val SOFT = HapticFeel(0.38f, 0.075f, 0.12f, 0.05f)
private val BALANCED = HapticFeel(0.75f, 0.05f, 0.3f, 0.03f)
private val STRONG = HapticFeel(1f, 0.1f, 0.6f, 0.07f)

/** Vibration level of [f] at [tau] seconds after the press (release 0.28 s later). */
private fun feelAt(f: HapticFeel, tau: Float): Float {
    fun bump(x: Float, len: Float) = if (x in 0f..len) sin(x / len * PI.toFloat()) else 0f
    return f.pressAmp * bump(tau - 0.04f, f.pressLen) + f.releaseAmp * bump(tau - 0.32f, f.releaseLen)
}

/**
 * Haptic scope: a phone that buzzes over an oscilloscope trace of its press-and-release pair. [before] or
 * [after] null means that side stays silent (nothing tapped yet).
 */
internal class HapticScopeDrawer(private val before: HapticFeel?, private val after: HapticFeel?, private val testButton: Boolean) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val second = after
        val feel = if (second) this.after else before
        val cycle = 1.6f
        val p = Ck.frac(t / cycle) * cycle
        val tau = p - 0.2f
        val level = if (feel != null && tau >= 0f) feelAt(feel, tau) else 0f
        val shake = level * sin(p * 160f) * h * 0.016f
        val cx = w * 0.5f + shake
        val cy = h * 0.3f
        val pw = h * 0.78f
        val ph = pw * 0.46f
        Ck.buzz(c, cx, cy, pw / 2f, ph * 0.5f, level * 1.6f, t)
        val save = Ck.phoneBegin(c, cx, cy, pw, ph, 0f)
        val sx = Ck.screen.centerX()
        val sy = Ck.screen.centerY()
        val br = Ck.screen.height() * 0.28f
        if (testButton) {
            val tap = if (feel != null) Ck.window(p, 0.12f, 0.5f, 0.05f) else 0f
            Ck.glow(c, sx, sy, br, Ck.TEAL, tap)
            Ck.fill.color = Ck.mixColor(0xFF1B2533.toInt(), 0xFF24514E.toInt(), tap)
            c.drawCircle(sx, sy, br, Ck.fill)
            Ck.stroke.color = Ck.TEAL
            Ck.stroke.strokeWidth = 1.6f * Ck.d
            c.drawCircle(sx, sy, br, Ck.stroke)
            Ck.icon(c, Ck.ICON_PLAY, sx - br * 0.1f, sy, br * 0.5f, Ck.TEAL)
            c.restoreToCount(save)
            if (feel != null) Ck.finger(c, sx + br * 0.2f, sy + br * 0.3f - (1f - tap) * br * 0.5f, br * 0.6f, tap)
        } else {
            Ck.miniGame(c, Ck.screen, 0.75f)
            Ck.miniOverlay(c, Ck.screen, 0.95f, Ck.CROSS, if (tau in 0f..0.3f) 1f else 0f)
            c.restoreToCount(save)
        }

        // Oscilloscope of the pair, with a playhead.
        val l = w * 0.08f
        val r = w * 0.92f
        val top = h * 0.6f
        val bot = h * 0.94f
        Ck.card(c, l, top, r, bot, h * 0.04f)
        val mid = (top + bot) / 2f
        val amp = (bot - top) * 0.4f
        Ck.stroke.color = 0x22FFFFFF
        Ck.stroke.strokeWidth = 1f * Ck.d
        c.drawLine(l + h * 0.03f, mid, r - h * 0.03f, mid, Ck.stroke)
        val span = 0.5f
        val n = 160
        Ck.path.reset()
        for (i in 0..n) {
            val x = i / n.toFloat()
            val tt = x * span
            val v = if (feel != null) feelAt(feel, tt) * sin(tt * 2f * PI.toFloat() * 60f) else 0f
            val px = l + h * 0.03f + x * (r - l - h * 0.06f)
            val py = mid - v * amp
            if (i == 0) Ck.path.moveTo(px, py) else Ck.path.lineTo(px, py)
        }
        val color = if (second) Ck.AMBER else Ck.TEAL
        Ck.stroke.color = Ck.alpha(color, 0.3f)
        Ck.stroke.strokeWidth = 4f * Ck.d
        c.drawPath(Ck.path, Ck.stroke)
        Ck.stroke.color = color
        Ck.stroke.strokeWidth = 1.6f * Ck.d
        c.drawPath(Ck.path, Ck.stroke)
        if (feel != null && tau in 0f..span) {
            val px = l + h * 0.03f + tau / span * (r - l - h * 0.06f)
            Ck.stroke.color = 0x88FFFFFF.toInt()
            Ck.stroke.strokeWidth = 1.4f * Ck.d
            c.drawLine(px, top + h * 0.02f, px, bot - h * 0.02f, Ck.stroke)
        }
    }

    companion object {
        val soft = SOFT
        val balanced = BALANCED
        val strong = STRONG
    }
}

/** A mini TV above a controller, where the game's impacts show. */
private fun impactTv(c: Canvas, w: Float, h: Float, k: Float) {
    Ck.tv(c, w * 0.5f, h * 0.21f, h * 0.56f, h * 0.3f)
    burst(c, Ck.screen.centerX() + h * 0.04f, Ck.screen.centerY(), h * 0.1f, k)
}

/** Controller rumble: game impacts (or button presses) shake the pad, or leave it still. */
internal class PadRumbleDrawer(
    private val buttons: Boolean,
    private val ampBefore: Float,
    private val ampAfter: Float,
    private val tagBefore: String? = null,
    private val tagAfter: String? = null
) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val amp = if (after) ampAfter else ampBefore
        val env: Float
        if (buttons) {
            val cycle = 1.1f
            val p = Ck.frac(t / cycle) * cycle
            val kind = (t / cycle).toInt() % 4
            Ck.padFace = kind
            Ck.padFacePress = Ck.window(p, 0.1f, 0.4f, 0.05f)
            env = if (p >= 0.1f) exp(-(p - 0.1f) * 26f) * 0.8f else 0f
        } else {
            val cycle = 2.4f
            val p = Ck.frac(t / cycle) * cycle
            val hit = if (p >= 0.3f) exp(-(p - 0.3f) * 3.2f) else 0f
            impactTv(c, w, h, if (p >= 0.3f) exp(-(p - 0.3f) * 5f) else 0f)
            env = hit * (0.8f + 0.2f * sin(p * 40f))
        }
        val e = env * amp
        val s = if (buttons) h * 0.34f else h * 0.27f
        val cx = w * 0.5f + e * sin(t * 170f) * h * 0.018f
        val cy = if (buttons) h * 0.5f else h * 0.68f
        Ck.buzz(c, cx, cy + s * 0.1f, s * 1.12f, s * 0.55f, e * 1.4f, t)
        Ck.padAccent = if (after) Ck.AMBER else Ck.TEAL
        Ck.gamepad(c, cx, cy, s)
        val tag = if (after) tagAfter else tagBefore
        if (tag != null) Ck.tag(c, tag, w * 0.12f, h * 0.88f, h * 0.06f, Ck.AMBER)
        else if (amp <= 0f) Ck.ban(c, cx + s * 1.25f, cy - s * 0.45f, h * 0.045f)
    }
}

/** Rumble test: the controller rumbles first, then the phone as the fallback. */
internal val padTestDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val cycle = 3.4f
    val p = Ck.frac(t / cycle) * cycle
    val tap = if (after) Ck.window(p, 0.15f, 0.45f, 0.05f) else 0f
    val padEnv = if (after) Ck.window(p, 0.45f, 1.4f, 0.1f) else 0f
    val phoneEnv = if (after) Ck.window(p, 1.6f, 2.5f, 0.1f) else 0f
    // Test button.
    val bx = w * 0.11f
    val by = h * 0.5f
    val br = h * 0.09f
    Ck.glow(c, bx, by, br, Ck.TEAL, tap)
    Ck.fill.color = 0xFF1B2533.toInt()
    c.drawCircle(bx, by, br, Ck.fill)
    Ck.stroke.color = Ck.TEAL
    Ck.stroke.strokeWidth = 1.6f * Ck.d
    c.drawCircle(bx, by, br, Ck.stroke)
    Ck.icon(c, Ck.ICON_PLAY, bx - br * 0.08f, by, br * 0.5f, Ck.TEAL)
    if (after) Ck.finger(c, bx + br * 0.2f, by + br * 0.3f - (1f - tap) * br * 0.6f, br * 0.7f, tap)
    // Controller first.
    val s = h * 0.2f
    val px = w * 0.38f + padEnv * sin(t * 170f) * h * 0.016f
    Ck.buzz(c, px, by, s * 1.12f, s * 0.32f, padEnv, t)
    Ck.gamepad(c, px, by, s)
    Ck.badge(c, w * 0.38f, by - s * 1.05f, h * 0.055f, 1, Ck.TEAL, if (after) 0.4f + 0.6f * padEnv else 0.35f)
    // Then the phone.
    Ck.arrow(c, w * 0.56f, by, w * 0.64f, by, Ck.alpha(Ck.WHITE, if (after) 0.25f + 0.5f * phoneEnv else 0.2f), 2f * Ck.d)
    val phx = w * 0.8f + phoneEnv * sin(t * 170f) * h * 0.016f
    val pw = h * 0.48f
    val ph = pw * 0.46f
    Ck.buzz(c, phx, by, pw / 2f, ph * 0.35f, phoneEnv, t)
    val save = Ck.phoneBegin(c, phx, by, pw, ph, 0f)
    Ck.miniGame(c, Ck.screen, 0.7f)
    c.restoreToCount(save)
    Ck.badge(c, w * 0.8f, by - s * 1.05f, h * 0.055f, 2, Ck.AMBER, if (after) 0.4f + 0.6f * phoneEnv else 0.35f)
}

/** Vibration fallback: a handheld whose rumble only works through the device vibrator. */
internal val fallbackDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val cycle = 2.4f
    val p = Ck.frac(t / cycle) * cycle
    val hit = if (p >= 0.3f) exp(-(p - 0.3f) * 3.2f) else 0f
    val e = if (after) hit else 0f
    val s = h * 0.2f
    val cx = w * 0.5f + e * sin(t * 170f) * h * 0.016f
    val cy = h * 0.52f
    Ck.buzz(c, cx, cy, s * 2.3f, s * 0.9f, e * 1.4f, t)
    Ck.handheld(c, cx, cy, s)
    burst(c, Ck.screen.centerX() + s * 0.2f, Ck.screen.centerY(), s * 0.5f, if (p >= 0.3f) exp(-(p - 0.3f) * 5f) else 0f)
    if (!after) Ck.ban(c, cx + s * 2.45f, cy - s * 1.15f, h * 0.05f)
}

/** Player numbers on three controllers: automatic order vs. a hand-picked Player 1 and one pad turned off. */
internal val assignmentDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val s = h * 0.19f
    val y = h * 0.62f
    val xs = floatArrayOf(w * 0.2f, w * 0.5f, w * 0.8f)
    val accents = intArrayOf(Ck.BLUE, Ck.TEAL, Ck.AMBER)
    // Automatic: connection order. Picked: the middle pad is Player 1, the first is 2, the last is off.
    val autoNums = intArrayOf(1, 2, 3)
    val pickNums = intArrayOf(2, 1, 0)
    for (i in 0 until 3) {
        val n = if (after) pickNums[i] else autoNums[i]
        val off = n == 0
        Ck.padAccent = accents[i]
        Ck.gamepad(c, xs[i], y, s, if (off) 0.35f else 1f)
        val by = h * 0.24f
        if (off) {
            Ck.ban(c, xs[i], by, h * 0.07f)
        } else {
            Ck.badge(c, xs[i], by, h * 0.07f, n, if (n == 1) Ck.TEAL else Ck.MUTED)
        }
    }
    if (after) {
        val p = Ck.frac(t / 2.6f) * 2.6f
        val tap = Ck.window(p, 0.4f, 0.75f, 0.06f)
        Ck.finger(c, xs[1] + h * 0.04f, h * 0.27f + (1f - tap) * h * 0.06f, h * 0.06f, tap, if (p in 0.45f..1.3f) (p - 0.45f) / 0.85f else -1f)
    }
}

/** External pad as Player 1: on a TV, the plugged-in pad takes Player 1 and the handheld moves to 2. */
internal val externalPlayerOneDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    Ck.tv(c, w * 0.5f, h * 0.22f, h * 0.6f, h * 0.32f)
    val hx = w * 0.27f
    val hy = h * 0.72f
    val px = w * 0.76f
    val py = h * 0.72f
    // Cable from the handheld to the TV.
    Ck.stroke.pathEffect = Ck.dashed()
    Ck.stroke.color = 0x55FFFFFF
    Ck.stroke.strokeWidth = 1.6f * Ck.d
    c.drawLine(hx, hy - h * 0.12f, w * 0.5f - h * 0.2f, h * 0.38f, Ck.stroke)
    Ck.stroke.pathEffect = null
    val handheldNum = if (after) 2 else 1
    val padNum = if (after) 1 else 2
    val pulse = 0.5f + 0.5f * sin(t * 3f)
    if (handheldNum == 1) Ck.glow(c, hx, hy, h * 0.2f, Ck.TEAL, 0.4f + 0.3f * pulse)
    if (padNum == 1) Ck.glow(c, px, py, h * 0.2f, Ck.TEAL, 0.4f + 0.3f * pulse)
    Ck.handheld(c, hx, hy, h * 0.11f)
    Ck.padAccent = Ck.AMBER
    Ck.gamepad(c, px, py, h * 0.15f)
    // Wireless link arcs at the pad.
    Ck.stroke.color = Ck.alpha(Ck.TEAL, 0.6f)
    Ck.stroke.strokeWidth = 1.6f * Ck.d
    for (i in 1..2) {
        val r = h * 0.035f * i
        Ck.rect.set(px - h * 0.2f - r, py - h * 0.12f - r, px - h * 0.2f + r, py - h * 0.12f + r)
        c.drawArc(Ck.rect, 200f, 70f, false, Ck.stroke)
    }
    Ck.badge(c, hx + h * 0.33f, hy - h * 0.15f, h * 0.055f, handheldNum, if (handheldNum == 1) Ck.TEAL else Ck.MUTED)
    Ck.badge(c, px + h * 0.2f, py - h * 0.16f, h * 0.055f, padNum, if (padNum == 1) Ck.TEAL else Ck.MUTED)
}

/** A phone with touch controls on its screen, centred on (cx, cy). */
private fun touchPhone(c: Canvas, cx: Float, cy: Float, pw: Float, overlay: Float) {
    val save = Ck.phoneBegin(c, cx, cy, pw, pw * 0.46f, 0f)
    Ck.miniGame(c, Ck.screen, 0.8f)
    Ck.miniOverlay(c, Ck.screen, overlay)
    c.restoreToCount(save)
}

/** Gamepad mode: one pad replaces touch as Player 1, or touch stays Player 1 and the pad becomes Player 2. */
internal val gamepadModeDrawer = PreviewDrawer { c, w, h, t, second, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val phx = w * 0.3f
    val py = h * 0.58f
    val pw = h * 0.72f
    val gx = w * 0.77f
    val by = h * 0.18f
    if (!second) {
        touchPhone(c, phx, py, pw, 0.25f)
        Ck.ban(c, phx, by, h * 0.06f)
        Ck.glow(c, gx, py, h * 0.2f, Ck.TEAL, 0.5f + 0.2f * sin(t * 3f))
        Ck.gamepad(c, gx, py, h * 0.19f)
        Ck.badge(c, gx, by, h * 0.06f, 1, Ck.TEAL)
    } else {
        Ck.glow(c, phx, py, h * 0.25f, Ck.TEAL, 0.4f + 0.2f * sin(t * 3f))
        touchPhone(c, phx, py, pw, 0.95f)
        Ck.badge(c, phx, by, h * 0.06f, 1, Ck.TEAL)
        Ck.padAccent = Ck.AMBER
        Ck.gamepad(c, gx, py, h * 0.19f)
        Ck.badge(c, gx, by, h * 0.06f, 2, Ck.AMBER)
    }
}

/** Auto gamepad: when a pad connects, input switches to it and the touch controls step back. */
internal val autoGamepadDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val cycle = 5f
    val p = Ck.frac(t / cycle) * cycle
    val connected = Ck.window(p, 0.8f, 4.5f, 0.3f)
    val switched = if (after) Ck.window(p, 1.3f, 4.5f, 0.3f) else 0f
    val phx = w * 0.3f
    val py = h * 0.55f
    val pw = h * 0.72f
    val gx = w * 0.77f
    // The active input wears a glowing frame.
    activeFrame(c, phx, py, pw * 0.58f, pw * 0.3f, 1f - switched)
    activeFrame(c, gx, py, h * 0.27f, h * 0.2f, switched)
    touchPhone(c, phx, py, pw, 0.95f - 0.75f * switched)
    Ck.gamepad(c, gx, py, h * 0.19f, 0.25f + 0.75f * connected)
    // Connection pulse.
    val since = p - 0.8f
    if (since in 0f..0.8f) {
        Ck.stroke.color = Ck.alpha(Ck.TEAL, 1f - since / 0.8f)
        Ck.stroke.strokeWidth = 2f * Ck.d
        c.drawCircle(gx, py, h * (0.2f + since * 0.25f), Ck.stroke)
    }
    if (connected > 0.5f) Ck.check(c, gx + h * 0.2f, py - h * 0.17f, h * 0.035f, Ck.GREEN, connected)
}

private fun activeFrame(c: Canvas, cx: Float, cy: Float, hw: Float, hh: Float, k: Float) {
    if (k <= 0.01f) return
    Ck.rect.set(cx - hw, cy - hh, cx + hw, cy + hh)
    Ck.fill.color = Ck.alpha(Ck.TEAL, 0.1f * k)
    c.drawRoundRect(Ck.rect, hh * 0.3f, hh * 0.3f, Ck.fill)
    Ck.stroke.color = Ck.alpha(Ck.TEAL, 0.8f * k)
    Ck.stroke.strokeWidth = 2f * Ck.d
    c.drawRoundRect(Ck.rect, hh * 0.3f, hh * 0.3f, Ck.stroke)
}

/** Hotkeys: Select + R1 either reaches the game, or fires an action (fast-forward) the game never sees. */
internal val hotkeysDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val cycle = 2.6f
    val p = Ck.frac(t / cycle) * cycle
    val combo = Ck.window(p, 0.3f, 1.5f, 0.12f)
    val gx = w * 0.26f
    val gy = h * 0.55f
    Ck.padSelect = combo
    Ck.padR1 = combo
    Ck.gamepad(c, gx, gy, h * 0.24f)
    // Action card (top) and the game (bottom).
    val ax = w * 0.8f
    val ay = h * 0.25f
    val actOn = if (after) combo else 0f
    Ck.card(c, ax - h * 0.16f, ay - h * 0.12f, ax + h * 0.16f, ay + h * 0.12f, h * 0.05f, 1f, if (after) Ck.AMBER else Ck.WHITE)
    Ck.glow(c, ax, ay, h * 0.08f, Ck.AMBER, actOn)
    Ck.icon(c, Ck.ICON_FF, ax, ay, h * 0.07f, if (actOn > 0.1f) Ck.AMBER else Ck.MUTED)
    Ck.tv(c, ax, h * 0.68f, h * 0.36f, h * 0.22f)
    val screenX = Ck.screen.centerX()
    val screenY = Ck.screen.centerY()
    val sx = gx + h * 0.3f
    if (after) {
        Ck.arrow(c, sx, gy - h * 0.06f, ax - h * 0.2f, ay + h * 0.02f, Ck.alpha(Ck.AMBER, 0.3f + 0.7f * combo), 2.6f * Ck.d)
        Ck.arrow(c, sx, gy + h * 0.04f, ax - h * 0.22f, h * 0.66f, 0x33FFFFFF, 2f * Ck.d)
        Ck.ban(c, (sx + ax - h * 0.22f) / 2f, (gy + h * 0.04f + h * 0.66f) / 2f, h * 0.04f)
    } else {
        Ck.arrow(c, sx, gy - h * 0.06f, ax - h * 0.2f, ay + h * 0.02f, 0x33FFFFFF, 2f * Ck.d)
        Ck.arrow(c, sx, gy + h * 0.04f, ax - h * 0.22f, h * 0.66f, Ck.alpha(Ck.TEAL, 0.3f + 0.7f * combo), 2.6f * Ck.d)
        // The game receives the combo.
        if (combo > 0.05f) {
            Ck.card(c, screenX - h * 0.1f, screenY - h * 0.05f, screenX + h * 0.1f, screenY + h * 0.05f, h * 0.03f, combo, Ck.TEAL)
            Ck.label(c, "R1", screenX + h * 0.045f, screenY, h * 0.045f, Ck.alpha(Ck.INK, combo))
            Ck.fill.color = Ck.alpha(Ck.INK, combo)
            Ck.rect.set(screenX - h * 0.075f, screenY - h * 0.012f, screenX - h * 0.025f, screenY + h * 0.012f)
            c.drawRoundRect(Ck.rect, h * 0.01f, h * 0.01f, Ck.fill)
        }
    }
}

/** Remap: pressing ✕ on any input (touch, pad, keyboard) sends ✕ to the game, or ○ after a remap. */
internal val remapDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val cycle = 1.8f
    val p = Ck.frac(t / cycle) * cycle
    val press = Ck.window(p, 0.25f, 0.85f, 0.1f)
    // Input sources feeding the button.
    val sx = w * 0.09f
    val bx = w * 0.3f
    val by = h * 0.5f
    val ys = floatArrayOf(h * 0.2f, h * 0.5f, h * 0.8f)
    Ck.stroke.color = 0x33FFFFFF
    Ck.stroke.strokeWidth = 1.6f * Ck.d
    for (y in ys) c.drawLine(sx + h * 0.07f, y, bx - h * 0.13f, by, Ck.stroke)
    Ck.icon(c, Ck.ICON_TOUCH, sx, ys[0], h * 0.06f, Ck.INK)
    Ck.gamepad(c, sx, ys[1], h * 0.055f)
    Ck.icon(c, Ck.ICON_KEYS, sx, ys[2], h * 0.06f, Ck.INK)
    Ck.faceButton(c, bx, by, h * 0.11f, Ck.CROSS, 1f, press)
    // To the game.
    val gx = w * 0.76f
    Ck.arrow(c, bx + h * 0.16f, by, gx - h * 0.3f, by, Ck.alpha(Ck.WHITE, 0.3f + 0.5f * press), 2.4f * Ck.d)
    if (after) {
        val mx = (bx + h * 0.16f + gx - h * 0.3f) / 2f
        Ck.card(c, mx - h * 0.11f, by - h * 0.15f, mx + h * 0.11f, by - h * 0.05f, h * 0.04f, 1f, Ck.AMBER)
        Ck.glyph(c, Ck.CROSS, mx - h * 0.06f, by - h * 0.1f, h * 0.028f, Ck.GLYPH[Ck.CROSS], 1f)
        Ck.arrowHead(c, mx, by - h * 0.1f, h * 0.016f, 0f, Ck.INK)
        Ck.glyph(c, Ck.CIR, mx + h * 0.06f, by - h * 0.1f, h * 0.028f, Ck.GLYPH[Ck.CIR], 1f)
    }
    Ck.tv(c, gx, by, h * 0.5f, h * 0.32f)
    val got = if (after) Ck.CIR else Ck.CROSS
    if (press > 0.02f) {
        val k = 0.8f + 0.2f * press
        Ck.glow(c, Ck.screen.centerX(), Ck.screen.centerY(), h * 0.06f, Ck.GLYPH[got], press)
        Ck.glyph(c, got, Ck.screen.centerX(), Ck.screen.centerY(), h * 0.06f * k, Ck.GLYPH[got], press)
    }
}
