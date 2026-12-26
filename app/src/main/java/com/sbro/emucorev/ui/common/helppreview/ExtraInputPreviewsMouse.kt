// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.sign
import kotlin.math.sin

/*
 * Keyboard and mouse previews: input on/off, which player they drive, pointer capture, left-handed buttons,
 * the wheel, and the aiming sliders (sensitivity, vertical sensitivity, smoothing, dead zone, inversion).
 */

private val ARROW_ORDER = intArrayOf(Xi.KEY_RIGHT, Xi.KEY_UP, Xi.KEY_LEFT, Xi.KEY_DOWN)

/** Unit steps of the arrow keys, in [ARROW_ORDER] order: right, up, left, down. */
private val STEP_X = floatArrayOf(1f, 0f, -1f, 0f)
private val STEP_Y = floatArrayOf(0f, -1f, 0f, 1f)

/** Where the arrow-key walk is after [seg] segments plus [m] of the current one, on a square of half size 1. */
private fun walk(seg: Int, m: Float, out: FloatArray) {
    var x = -1f
    var y = 1f
    for (i in 0 until seg) { x += STEP_X[i] * 2f; y += STEP_Y[i] * 2f }
    out[0] = x + STEP_X[seg] * 2f * m
    out[1] = y + STEP_Y[seg] * 2f * m
}

private val walkPos = FloatArray(2)

/** Keyboard input: arrow keys walk a character round a square on the TV, or are ignored. */
internal val keyboardInputDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val seg = 0.8f
    val p = Ck.frac(t / (seg * 4f)) * seg * 4f
    val k = (p / seg).toInt().coerceIn(0, 3)
    val local = p - k * seg
    val press = Ck.window(local, 0.06f, 0.74f, 0.08f)
    val kx = w * 0.29f
    val ky = h * 0.56f
    val kw = h * 0.86f
    Xi.keyboard(c, kx, ky, kw, ARROW_ORDER[k], press)
    Ck.finger(c, Xi.keyX(ARROW_ORDER[k]), Xi.keyY(ARROW_ORDER[k]) + h * 0.01f, h * 0.045f, press)
    val tx = w * 0.79f
    val ty = h * 0.47f
    val ax1 = kx + kw / 2f + 6f * Ck.d
    val ax2 = tx - h * 0.28f - 8f * Ck.d
    Ck.arrow(c, ax1, ty, ax2, ty, if (after) Ck.alpha(Ck.TEAL, 0.4f + 0.6f * press) else 0x44FFFFFF, 2.4f * Ck.d)
    Ck.tv(c, tx, ty, h * 0.56f, h * 0.34f)
    val sx = Ck.screen.centerX()
    val sy = Ck.screen.centerY()
    val q = Ck.screen.height() * 0.26f
    if (after) {
        walk(k, ((local - 0.06f) / 0.68f).coerceIn(0f, 1f), walkPos)
        Xi.marker(c, sx + walkPos[0] * q, sy + walkPos[1] * q, h * 0.06f, aim = false, color = Ck.TEAL)
    } else {
        Xi.marker(c, sx, sy, h * 0.06f, aim = false, color = Ck.MUTED)
        Ck.ban(c, (ax1 + ax2) / 2f, ty, h * 0.05f, Ck.RED, 0.4f + 0.6f * press)
    }
}

/**
 * Keyboard / mouse player: the device's input drives player 1 (top half of a split screen) or player 2
 * (bottom half); the other half stays still.
 */
internal class TargetPlayerDrawer(private val mouse: Boolean) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val color = if (after) Ck.AMBER else Ck.TEAL
        val player = if (after) 2 else 1
        val devX = w * 0.2f
        val devY = h * 0.6f
        var mx = 0f
        var my = 0f
        if (mouse) {
            mx = sin(t * 1.2f) * 0.8f
            my = sin(t * 0.9f + 1f) * 0.6f
            val click = Ck.window(Ck.frac(t / 1.6f) * 1.6f, 0.9f, 1.2f, 0.06f)
            Xi.pad(c, devX, devY, h * 0.26f)
            Xi.mouse(c, devX + mx * h * 0.08f, devY + my * h * 0.06f, h * 0.15f, left = click, leftColor = color)
        } else {
            val seg = 0.8f
            val p = Ck.frac(t / (seg * 4f)) * seg * 4f
            val k = (p / seg).toInt().coerceIn(0, 3)
            val local = p - k * seg
            val press = Ck.window(local, 0.06f, 0.74f, 0.08f)
            Xi.keyboard(c, devX, devY, h * 0.62f, ARROW_ORDER[k], press, litColor = color)
            walk(k, ((local - 0.06f) / 0.68f).coerceIn(0f, 1f), walkPos)
            mx = walkPos[0]
            my = walkPos[1]
        }
        Ck.badge(c, devX, h * 0.16f, h * 0.06f, player, color)

        // The TV, split into player 1 (top) and player 2 (bottom).
        val tx = w * 0.72f
        Ck.tv(c, tx, h * 0.45f, h * 0.78f, h * 0.56f)
        val sc = Ck.screen
        val l = sc.left
        val r = sc.right
        val top = sc.top
        val mid = sc.centerY()
        val bot = sc.bottom
        Ck.stroke.color = 0xCC0B1118.toInt()
        Ck.stroke.strokeWidth = 3f * Ck.d
        c.drawLine(l, mid, r, mid, Ck.stroke)
        for (half in 1..2) {
            val ht = if (half == 1) top else mid
            val hb = if (half == 1) mid else bot
            val active = half == player
            if (!active) {
                Ck.fill.color = 0x8C000000.toInt()
                c.drawRect(l, ht, r, hb, Ck.fill)
            }
            val hcx = (l + r) / 2f
            val hcy = (ht + hb) / 2f
            val sx = if (active) mx else 0f
            val sy = if (active) my else 0f
            if (mouse) {
                Xi.marker(c, hcx + sx * (r - l) * 0.3f, hcy + sy * (hb - ht) * 0.28f, h * 0.05f, aim = true, color = if (active) color else Ck.MUTED)
            } else {
                Xi.marker(c, hcx + sx * (r - l) * 0.16f, hcy + sy * (hb - ht) * 0.28f, h * 0.05f, aim = false, color = if (active) color else Ck.MUTED)
            }
            Ck.badge(c, l + h * 0.05f, ht + h * 0.05f, h * 0.03f, half, if (active) color else Ck.MUTED, if (active) 1f else 0.6f)
            if (active) {
                Ck.stroke.color = Ck.alpha(color, 0.9f)
                Ck.stroke.strokeWidth = 2f * Ck.d
                c.drawRect(l + Ck.d, ht + Ck.d, r - Ck.d, hb - Ck.d, Ck.stroke)
            }
        }
        // The device feeds the active half.
        val endY = if (after) (mid + bot) / 2f else (top + mid) / 2f
        Xi.link(c, devX + h * 0.08f, h * 0.16f, l - h * 0.06f - 6f * Ck.d, endY, color, 0.9f, t)
    }
}

/**
 * Mouse buttons: each click arrives in the game as ✕ (left) or ○ (right). [leftHanded]: off is the normal
 * mapping and on swaps the buttons; otherwise off means mouse input is switched off.
 */
internal class MouseButtonsDrawer(private val leftHanded: Boolean) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val cycle = 2.8f
        val p = Ck.frac(t / cycle) * cycle
        val cl = Ck.window(p, 0.3f, 0.9f, 0.08f)
        val cr = Ck.window(p, 1.7f, 2.3f, 0.08f)
        val enabled = leftHanded || after
        val swapped = leftHanded && after
        val leftSends = if (swapped) Ck.CIR else Ck.CROSS
        val rightSends = if (swapped) Ck.CROSS else Ck.CIR
        val mx = w * 0.25f
        val my = h * 0.56f
        val s = h * 0.3f
        Xi.mouse(
            c, mx, my, s, left = cl, right = cr,
            leftColor = if (enabled) Ck.GLYPH[leftSends] else Ck.MUTED,
            rightColor = if (enabled) Ck.GLYPH[rightSends] else Ck.MUTED
        )
        if (enabled) {
            Ck.glyph(c, leftSends, Xi.btnLX, Xi.btnY, s * 0.13f, Ck.GLYPH[leftSends], 0.9f)
            Ck.glyph(c, rightSends, Xi.btnRX, Xi.btnY, s * 0.13f, Ck.GLYPH[rightSends], 0.9f)
        }
        if (swapped) Xi.swapBadge(c, mx, my - s - h * 0.1f, h * 0.06f)
        val onLeft = p < 1.4f
        val press = if (onLeft) cl else cr
        Ck.finger(c, if (onLeft) Xi.btnLX else Xi.btnRX, Xi.btnY + s * 0.12f - (1f - press) * s * 0.15f, s * 0.2f, press)

        val tx = w * 0.76f
        val ty = h * 0.47f
        val ax1 = mx + s * 0.64f + 10f * Ck.d
        val ax2 = tx - h * 0.28f - 8f * Ck.d
        Ck.arrow(c, ax1, ty, ax2, ty, if (enabled) Ck.alpha(Ck.WHITE, 0.3f + 0.5f * (cl + cr)) else 0x44FFFFFF, 2.4f * Ck.d)
        Ck.tv(c, tx, ty, h * 0.56f, h * 0.34f)
        if (!enabled) {
            Ck.ban(c, (ax1 + ax2) / 2f, ty, h * 0.05f, Ck.RED, 0.4f + 0.6f * (cl + cr))
            return
        }
        val got = if (onLeft) leftSends else rightSends
        if (press > 0.02f) {
            val gx = Ck.screen.centerX()
            val gy = Ck.screen.centerY()
            Ck.glow(c, gx, gy, h * 0.06f, Ck.GLYPH[got], press)
            Ck.glyph(c, got, gx, gy, h * 0.06f * (0.8f + 0.2f * press), Ck.GLYPH[got], press)
        }
    }
}

/**
 * Pointer capture: the mouse keeps sweeping left and right. Uncaptured, the pointer shows over the game and
 * stops at the screen edge, and so does the camera; captured, the pointer is hidden and the camera follows.
 */
internal val mouseCaptureDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    val m = sin(t * 0.9f)
    val reach = 0.575f
    val used = if (after) m else m.coerceIn(-reach, reach)
    sceneCam(c, scene, w, h, t, used / reach * w * 0.04f)
    // The hand on the mouse, bottom left.
    Ck.card(c, h * 0.04f, h * 0.68f, h * 0.56f, h * 0.95f, h * 0.05f)
    Xi.mouse(c, h * 0.3f + m * h * 0.15f, h * 0.815f, h * 0.09f)
    if (after) {
        Ck.card(c, w - h * 0.2f, h * 0.05f, w - h * 0.05f, h * 0.2f, h * 0.04f, 1f, Ck.TEAL)
        Xi.lock(c, w - h * 0.125f, h * 0.125f, h * 0.05f, Ck.TEAL)
        Ck.reticle(c, w / 2f, h * 0.42f, h * 0.06f, Ck.TEAL, 0.9f)
    } else {
        val x = (w / 2f + m * w * 0.8f).coerceIn(w * 0.02f, w * 0.955f)
        val stuck = ((abs(m) - reach) / 0.12f).coerceIn(0f, 1f)
        if (stuck > 0f) {
            val ex = if (m > 0f) w - h * 0.02f else h * 0.02f
            Ck.fill.color = Ck.alpha(Ck.RED, 0.35f * stuck)
            c.drawRect(ex - h * 0.02f, 0f, ex + h * 0.02f, h, Ck.fill)
        }
        Ck.reticle(c, w / 2f, h * 0.42f, h * 0.06f, Ck.MUTED, 0.8f)
        Xi.pointer(c, x, h * 0.36f, h * 0.11f)
    }
}

/** Mouse wheel: rolling up and down presses R1 and L1 one notch at a time, or does nothing. */
internal val mouseWheelDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val cycle = 3.4f
    val p = Ck.frac(t / cycle) * cycle
    val upRoll = Ck.window(p, 0.3f, 1.4f, 0.05f)
    val downRoll = Ck.window(p, 1.9f, 3.0f, 0.05f)
    val rolled = ((p - 1.9f).coerceIn(0f, 1.1f) - (p - 0.3f).coerceIn(0f, 1.1f)) * 3f
    var up = 0f
    var down = 0f
    for (i in 0 until 4) {
        if (p in (0.3f + i * 0.275f)..(0.42f + i * 0.275f)) up = 1f
        if (p in (1.9f + i * 0.275f)..(2.02f + i * 0.275f)) down = 1f
    }
    val mx = w * 0.24f
    val my = h * 0.55f
    val s = h * 0.32f
    Xi.mouse(c, mx, my, s, wheel = maxOf(upRoll, downRoll), roll = rolled)
    // Scroll direction beside the wheel.
    val wy = my - s * 0.57f
    if (upRoll > 0.05f) Ck.arrow(c, mx + s * 0.85f, wy + h * 0.06f, mx + s * 0.85f, wy - h * 0.08f, Ck.alpha(Ck.TEAL, upRoll), 2.6f * Ck.d)
    if (downRoll > 0.05f) Ck.arrow(c, mx + s * 0.85f, wy - h * 0.06f, mx + s * 0.85f, wy + h * 0.08f, Ck.alpha(Ck.TEAL, downRoll), 2.6f * Ck.d)

    val ox = w * 0.78f
    val sw = h * 0.36f
    val sh = h * 0.15f
    val y1 = h * 0.32f
    val y2 = h * 0.7f
    val inEdge = mx + s * 0.64f + 12f * Ck.d
    val outEdge = ox - sw / 2f - 6f * Ck.d
    if (after) {
        Xi.link(c, inEdge, wy, outEdge, y1, Ck.TEAL, up, t)
        Xi.link(c, inEdge, wy, outEdge, y2, Ck.TEAL, down, t)
    } else {
        Ck.arrow(c, inEdge, wy, outEdge, (y1 + y2) / 2f, 0x44FFFFFF, 2f * Ck.d)
        Ck.ban(c, (inEdge + outEdge) / 2f, (wy + (y1 + y2) / 2f) / 2f, h * 0.05f, Ck.RED, 0.4f + 0.6f * maxOf(upRoll, downRoll))
    }
    val a = if (after) 1f else 0.5f
    Ck.shoulder(c, ox - sw / 2f, y1 - sh / 2f, ox + sw / 2f, y1 + sh / 2f, "R1", a, if (after) up else 0f)
    Ck.shoulder(c, ox - sw / 2f, y2 - sh / 2f, ox + sw / 2f, y2 + sh / 2f, "L1", a, if (after) down else 0f)
}

/** Wheel press duration: every notch holds R1 for a short or a long moment; the strip is the last 2 s. */
internal val wheelPulseDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val every = 0.5f
    val pulse = if (after) 0.26f else 0.05f
    val color = if (after) Ck.AMBER else Ck.TEAL
    val phase = Ck.frac(t / every) * every
    val held = phase < pulse
    val lx = w * 0.14f
    Ck.shoulder(c, lx - h * 0.15f, h * 0.17f, lx + h * 0.15f, h * 0.3f, "R1", 1f, if (held) 1f else 0f)
    Xi.mouse(c, lx, h * 0.64f, h * 0.21f, wheel = if (phase < 0.08f) 1f else 0f, roll = -t * 2f)

    val l = w * 0.31f
    val r = w * 0.96f
    val top = h * 0.12f
    val bot = h * 0.88f
    Ck.card(c, l, top, r, bot, h * 0.05f)
    val sl = l + h * 0.13f
    val ir = r - h * 0.05f
    val row1 = h * 0.35f
    val row2 = h * 0.64f
    // Row labels: a small mouse (its wheel lights on each notch) and R1.
    Xi.mouse(c, l + h * 0.07f, row1, h * 0.06f, wheel = if (phase < 0.08f) 1f else 0f)
    Ck.label(c, "R1", l + h * 0.07f, row2, h * 0.05f, Ck.INK)
    Ck.stroke.color = 0x33FFFFFF
    Ck.stroke.strokeWidth = 1.2f * Ck.d
    c.drawLine(sl, row1 + h * 0.07f, ir, row1 + h * 0.07f, Ck.stroke)
    c.drawLine(sl, row2 + h * 0.08f, ir, row2 + h * 0.08f, Ck.stroke)
    val span = 2f
    var n = kotlin.math.floor((t - span) / every)
    while (n * every <= t) {
        val at = n * every
        if (at >= t - span) {
            val x = ir - (t - at) / span * (ir - sl)
            Ck.stroke.color = Ck.INK
            Ck.stroke.strokeWidth = 2.4f * Ck.d
            c.drawLine(x, row1 - h * 0.06f, x, row1 + h * 0.06f, Ck.stroke)
        }
        val a = maxOf(at, t - span)
        val b = min(at + pulse, t)
        if (b > a) {
            val x1 = ir - (t - a) / span * (ir - sl)
            val x2 = ir - (t - b) / span * (ir - sl)
            Ck.rect.set(x1, row2 - h * 0.07f, maxOf(x2, x1 + 2f * Ck.d), row2 + h * 0.07f)
            Ck.fill.color = color
            c.drawRoundRect(Ck.rect, 2f * Ck.d, 2f * Ck.d, Ck.fill)
        }
        n += 1f
    }
    Ck.stroke.pathEffect = Ck.dashed()
    Ck.stroke.color = 0x66FFFFFF
    Ck.stroke.strokeWidth = 1.2f * Ck.d
    c.drawLine(ir, top + h * 0.06f, ir, bot - h * 0.06f, Ck.stroke)
    Ck.stroke.pathEffect = null
}

/** The mouse on its pad on the left, moved by ([mx], [my]) in -1..1; returns nothing, draws an arrow to the field. */
private fun mouseOnPad(c: Canvas, w: Float, h: Float, mx: Float, my: Float, fieldLeft: Float, py: Float = h * 0.46f) {
    val px = w * 0.24f
    val pr = h * 0.3f
    Xi.pad(c, px, py, pr)
    Xi.mouse(c, px + mx * pr * 0.45f, py + my * pr * 0.45f, pr * 0.42f)
    Ck.arrow(c, px + pr + 6f * Ck.d, py, fieldLeft - 8f * Ck.d, py, 0x66FFFFFF, 2f * Ck.d)
}

/**
 * Mouse sensitivity: the same circling mouse traces a small or a large aim circle. [vertical] scales only the
 * up-and-down part, so the circle becomes a flat or a tall ellipse.
 */
internal class MouseGainDrawer(private val vertical: Boolean) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val ang = t * 1.1f
        val mx = cos(ang)
        val my = sin(ang)
        val fx = w * 0.71f
        val fy = h * 0.46f
        val half = h * 0.35f
        mouseOnPad(c, w, h, mx * 0.75f, my * 0.75f, fx - half)
        Xi.field(c, fx, fy, half)
        val gx = if (vertical) 0.62f else if (after) 0.9f else 0.3f
        val gy = if (vertical) (if (after) 0.93f else 0.31f) else gx
        val color = if (after) Ck.AMBER else Ck.TEAL
        val rx = gx * half * 0.88f
        val ry = gy * half * 0.88f
        Ck.rect.set(fx - rx, fy - ry, fx + rx, fy + ry)
        Ck.stroke.pathEffect = Ck.dashed()
        Ck.stroke.color = Ck.alpha(color, 0.5f)
        Ck.stroke.strokeWidth = 1.6f * Ck.d
        c.drawOval(Ck.rect, Ck.stroke)
        Ck.stroke.pathEffect = null
        Xi.marker(c, fx + mx * rx, fy + my * ry, h * 0.07f, aim = true, color = color)
        Ck.tag(c, if (after) "150%" else "50%", fx, fy + half + h * 0.08f, h * 0.05f, color)
    }
}

/** Smoothing: a shaky hand on the mouse gives a jagged aim path, or a smooth one that trails a little. */
internal val mouseSmoothingDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val k = if (after) 0.75f else 0f
    val fx = w * 0.71f
    val fy = h * 0.46f
    val half = h * 0.35f
    mouseOnPad(c, w, h, smBaseX(t) + smNoiseX(t), smBaseY(t) + smNoiseY(t), fx - half)
    Xi.field(c, fx, fy, half)
    val color = if (after) Ck.AMBER else Ck.TEAL
    Ck.path.reset()
    var lx = 0f
    var ly = 0f
    for (i in 20 downTo 0) {
        val ti = t - i * 0.03f
        lx = fx + (smBaseX(ti - 0.12f * k) + smNoiseX(ti) * (1f - k)) * half * 0.85f
        ly = fy + (smBaseY(ti - 0.12f * k) + smNoiseY(ti) * (1f - k)) * half * 0.85f
        if (i == 20) Ck.path.moveTo(lx, ly) else Ck.path.lineTo(lx, ly)
    }
    Ck.stroke.color = Ck.alpha(color, 0.6f)
    Ck.stroke.strokeWidth = 2f * Ck.d
    c.drawPath(Ck.path, Ck.stroke)
    Xi.marker(c, lx, ly, h * 0.07f, aim = true, color = color)
    Ck.tag(c, if (after) "75%" else "0%", fx, fy + half + h * 0.08f, h * 0.05f, color)
}

private fun smBaseX(t: Float) = 0.6f * sin(t * 1.2f)
private fun smBaseY(t: Float) = 0.35f * sin(t * 0.9f + 1f)
private fun smNoiseX(t: Float) = 0.07f * (sin(t * 21f) + 0.6f * sin(t * 33f + 1f))
private fun smNoiseY(t: Float) = 0.07f * (sin(t * 25f + 2f) + 0.6f * sin(t * 39f))

/** A resting hand: tiny twitches of the mouse, and now and then a real move. Writes the speed vector to [out]. */
private fun twitch(t: Float, out: FloatArray) {
    val dx = 0.08f * sin(t * 2.3f) + 0.05f * sin(t * 5.3f + 1f)
    val dy = 0.07f * cos(t * 1.9f + 0.5f) + 0.04f * sin(t * 4.7f)
    val p = Ck.frac(t / 5f) * 5f
    val k = Ck.window(p, 3f, 4.6f, 0.4f)
    out[0] = Ck.lerp(dx, 0.75f * cos(2.6f), k)
    out[1] = Ck.lerp(dy, 0.75f * sin(2.6f), k)
}

private val twitchIn = FloatArray(2)

/** Aim dead zone: small bumps of the mouse jiggle the aim, or are ignored until the mouse really moves. */
internal val mouseDeadzoneDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val dz = if (after) 0.2f else 0.02f
    val fx = w * 0.71f
    val fy = h * 0.47f
    val half = h * 0.37f
    twitch(t, twitchIn)
    val vx = twitchIn[0]
    val vy = twitchIn[1]
    // Mouse on its pad (shifted up to leave room for the speed bar).
    val px = w * 0.24f
    val py = h * 0.42f
    val pr = h * 0.26f
    Xi.pad(c, px, py, pr)
    Xi.mouse(c, px + vx * pr * 0.5f, py + vy * pr * 0.5f, pr * 0.4f)
    Ck.arrow(c, px + pr + 6f * Ck.d, fy, fx - half - 8f * Ck.d, fy, 0x66FFFFFF, 2f * Ck.d)
    // Speed bar with the dead band.
    val bl = px - pr
    val br = px + pr
    val by = h * 0.85f
    val bh = h * 0.035f
    Ck.rect.set(bl, by - bh, br, by + bh)
    Ck.fill.color = 0x22FFFFFF
    c.drawRoundRect(Ck.rect, bh, bh, Ck.fill)
    Ck.rect.set(bl, by - bh, bl + (br - bl) * dz, by + bh)
    Ck.fill.color = Ck.alpha(Ck.AMBER, 0.35f)
    c.drawRoundRect(Ck.rect, bh, bh, Ck.fill)
    val speed = min(1f, hypot(vx, vy))
    Ck.rect.set(bl, by - bh * 0.55f, bl + (br - bl) * speed, by + bh * 0.55f)
    Ck.fill.color = if (speed > dz) Ck.TEAL else Ck.MUTED
    c.drawRoundRect(Ck.rect, bh * 0.55f, bh * 0.55f, Ck.fill)
    Ck.stroke.pathEffect = Ck.dashed()
    Ck.stroke.color = Ck.AMBER
    Ck.stroke.strokeWidth = 1.6f * Ck.d
    val dxl = bl + (br - bl) * dz
    c.drawLine(dxl, by - bh * 1.8f, dxl, by + bh * 1.8f, Ck.stroke)
    Ck.stroke.pathEffect = null

    Xi.field(c, fx, fy, half)
    Ck.path.reset()
    var mx = 0f
    var my = 0f
    for (i in 16 downTo 0) {
        twitch(t - i * 0.05f, twitchIn)
        val m = hypot(twitchIn[0], twitchIn[1])
        val outMag = if (m < dz) 0f else min(1f, (m - dz) / (1f - dz) * 3.5f)
        val k = if (m > 0f) outMag / m * half * 0.82f else 0f
        val ex = fx + twitchIn[0] * k
        val ey = fy + twitchIn[1] * k
        if (i == 16) Ck.path.moveTo(ex, ey) else Ck.path.lineTo(ex, ey)
        mx = ex; my = ey
    }
    Ck.stroke.color = Ck.alpha(Ck.TEAL, 0.5f)
    Ck.stroke.strokeWidth = 2f * Ck.d
    c.drawPath(Ck.path, Ck.stroke)
    val still = hypot(mx - fx, my - fy) < 1f
    if (still) {
        Ck.stroke.color = Ck.alpha(Ck.GREEN, 0.7f)
        Ck.stroke.strokeWidth = 2f * Ck.d
        c.drawCircle(fx, fy, h * 0.09f, Ck.stroke)
    }
    Xi.marker(c, mx, my, h * 0.07f, aim = true, color = if (still) Ck.GREEN else Ck.TEAL)
    Ck.tag(c, if (after) "20%" else "2%", fx, fy + half + h * 0.06f, h * 0.05f, Ck.AMBER)
}

/** Invert mouse X / Y: moving the mouse one way moves the aim the same way, or the opposite way. */
internal class MouseInvertDrawer(private val vertical: Boolean) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val v = sin(t * 1.5f)
        val push = v * 0.85f
        val fx = w * 0.71f
        val fy = if (vertical) h * 0.5f else h * 0.42f
        val half = h * 0.35f
        val px = w * 0.24f
        val strength = abs(v)
        val sv = sign(v)
        if (strength > 0.15f) {
            // Drawn under the pad, so only its tip shows past the edge, pointing where the hand goes.
            if (vertical) {
                val len = h * 0.43f
                Ck.arrow(c, px, fy, px, fy + len * sv, Ck.alpha(Ck.TEAL, strength * 0.8f), 3f * Ck.d)
            } else {
                // Under the pad, so it never runs into the arrow towards the aim field.
                val ay = fy + h * 0.39f
                val len = h * 0.17f
                Ck.arrow(c, px - len * sv, ay, px + len * sv, ay, Ck.alpha(Ck.TEAL, strength * 0.8f), 3f * Ck.d)
            }
        }
        mouseOnPad(c, w, h, if (vertical) 0f else push, if (vertical) push else 0f, fx - half, fy)
        Xi.field(c, fx, fy, half)
        val m = if (after) -1f else 1f
        val color = if (after) Ck.AMBER else Ck.TEAL
        val ox = if (vertical) 0f else push * m
        val oy = if (vertical) push * m else 0f
        if (strength > 0.15f) {
            val olen = half * 0.92f
            Ck.arrow(
                c, fx, fy, fx + (if (vertical) 0f else olen * sign(ox)), fy + (if (vertical) olen * sign(oy) else 0f),
                Ck.alpha(color, strength * 0.7f), 3f * Ck.d
            )
        }
        Xi.marker(c, fx + ox * half * 0.8f, fy + oy * half * 0.8f, h * 0.075f, aim = true, color = color)
    }
}
