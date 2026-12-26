// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sin

/*
 * Stick, trigger and response-curve previews. Each one is a diagram on the dark panel: the thumb or
 * trigger on the left, what the game receives on the right.
 */

/** The output square on the right: a dark card with a centre cross and the full-tilt circle. */
private fun outputField(c: Canvas, fx: Float, fy: Float, half: Float) {
    Ck.card(c, fx - half, fy - half, fx + half, fy + half, half * 0.14f)
    Ck.stroke.color = 0x1AFFFFFF
    Ck.stroke.strokeWidth = 1f * Ck.d
    c.drawLine(fx - half * 0.9f, fy, fx + half * 0.9f, fy, Ck.stroke)
    c.drawLine(fx, fy - half * 0.9f, fx, fy + half * 0.9f, Ck.stroke)
    Ck.stroke.pathEffect = Ck.dashed()
    Ck.stroke.color = 0x33FFFFFF
    c.drawCircle(fx, fy, half * 0.82f, Ck.stroke)
    Ck.stroke.pathEffect = null
}

/** What moves in the game: a reticle for camera / aim, a glowing orb for movement. */
private fun marker(c: Canvas, x: Float, y: Float, s: Float, aim: Boolean, color: Int) {
    if (aim) {
        Ck.reticle(c, x, y, s, color)
    } else {
        Ck.glow(c, x, y, s * 0.6f, color, 1f)
        Ck.fill.color = color
        c.drawCircle(x, y, s * 0.45f, Ck.fill)
        Ck.fill.color = 0xCCFFFFFF.toInt()
        c.drawCircle(x - s * 0.12f, y - s * 0.12f, s * 0.16f, Ck.fill)
    }
}

/** The thumb's stick, with a fingertip on a touch stick or a rubber cap on a physical one. */
private fun inputStick(c: Canvas, x: Float, y: Float, r: Float, kx: Float, ky: Float, physical: Boolean, name: String?) {
    Ck.stick(c, x, y, r, kx, ky, 1f, active = min(1f, hypot(kx, ky) * 1.5f), physical = physical)
    val kxp = Ck.knobX(x, r, kx)
    val kyp = Ck.knobY(y, r, ky)
    if (physical && name != null) Ck.label(c, name, kxp, kyp, r * 0.3f, Ck.alpha(Ck.INK, 0.8f))
    if (!physical) Ck.finger(c, kxp, kyp, r * 0.42f, 1f)
}

/** Which kind of stick this is: a small gamepad for physical sticks, a tap icon for touch. */
private fun sourceIcon(c: Canvas, x: Float, y: Float, s: Float, physical: Boolean) {
    if (physical) Ck.gamepad(c, x, y, s, 0.9f) else Ck.icon(c, Ck.ICON_TOUCH, x, y, s * 0.8f, Ck.MUTED)
}

/** Sensitivity: the same small thumb tilt gives a small or a large move in the game. */
internal class SensitivityDrawer(
    private val aim: Boolean,
    private val physical: Boolean,
    private val name: String,
    /** The game's response to the 42% tilt on each side; the tags show it in percent. */
    private val outBefore: Float = 0.38f,
    private val outAfter: Float = 0.88f
) : PreviewDrawer {
    private val tagBefore = "${(outBefore * 100f).roundToInt()}%"
    private val tagAfter = "${(outAfter * 100f).roundToInt()}%"

    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val input = 0.42f
        val out = if (after) outAfter else outBefore
        val a = t * 0.9f
        val sx = w * 0.24f
        val sy = h * 0.53f
        val r = h * 0.24f
        sourceIcon(c, sx, h * 0.13f, h * 0.07f, physical)
        inputStick(c, sx, sy, r, cos(a) * input, sin(a) * input, physical, name)
        Ck.tag(c, "42%", sx, h * 0.89f, h * 0.065f, Ck.INK)
        val fx = w * 0.71f
        val half = h * 0.37f
        Ck.arrow(c, sx + r + 8f * Ck.d, sy, fx - half - 8f * Ck.d, sy, 0x88FFFFFF.toInt(), 2.4f * Ck.d)
        outputField(c, fx, sy, half)
        val ro = out * half * 0.82f
        // A fading arc behind the marker shows its path.
        Ck.rect.set(fx - ro, sy - ro, fx + ro, sy + ro)
        Ck.stroke.color = Ck.alpha(if (after) Ck.AMBER else Ck.TEAL, 0.45f)
        Ck.stroke.strokeWidth = 3f * Ck.d
        val deg = Math.toDegrees(a.toDouble()).toFloat()
        c.drawArc(Ck.rect, deg - 80f, 80f, false, Ck.stroke)
        marker(c, fx + cos(a) * ro, sy + sin(a) * ro, h * 0.075f, aim, if (after) Ck.AMBER else Ck.TEAL)
        Ck.tag(c, if (after) tagAfter else tagBefore, fx, sy + half - h * 0.02f, h * 0.06f, if (after) Ck.AMBER else Ck.TEAL)
    }
}

/** Invert: pushing the stick up (or right) moves the game the same way, or the opposite way. */
internal class InvertDrawer(private val vertical: Boolean, private val aim: Boolean, private val name: String) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val v = sin(t * 1.5f)
        val push = v * 0.85f
        val kx = if (vertical) 0f else push
        val ky = if (vertical) -push else 0f
        val sx = w * 0.24f
        val sy = h * 0.52f
        val r = h * 0.25f
        val m = if (after) -1f else 1f
        val fx = w * 0.71f
        val half = h * 0.37f
        val ox = if (vertical) 0f else push * m
        val oy = if (vertical) -push * m else 0f
        val color = if (after) Ck.AMBER else Ck.TEAL
        val strength = kotlin.math.abs(v)
        val sv = kotlin.math.sign(v)
        // The push direction, drawn under the stick so only its tip shows past the ring.
        if (strength > 0.15f) {
            val len = r * 1.42f
            Ck.arrow(c, sx, sy, sx + (if (vertical) 0f else len * sv), sy - (if (vertical) len * sv else 0f), Ck.alpha(Ck.TEAL, strength), 3f * Ck.d)
        }
        inputStick(c, sx, sy, r, kx, ky, physical = false, name = name)
        val ay = sy + (if (vertical) 0f else r * 0.62f)
        Ck.arrow(c, sx + r * 1.08f, ay, fx - half - 8f * Ck.d, ay, 0x66FFFFFF, 2f * Ck.d)
        outputField(c, fx, sy, half)
        if (strength > 0.15f) {
            val olen = half * 0.92f
            Ck.arrow(
                c, fx, sy,
                fx + (if (vertical) 0f else olen * kotlin.math.sign(ox)),
                sy + (if (vertical) olen * kotlin.math.sign(oy) else 0f),
                Ck.alpha(color, strength * 0.7f), 3f * Ck.d
            )
        }
        marker(c, fx + ox * half * 0.8f, sy + oy * half * 0.8f, h * 0.075f, aim, color)
    }
}

/** A stick drifting near the centre, with now and then a real push. Writes the input to [out]. */
private fun driftInput(t: Float, out: FloatArray) {
    val dx = 0.1f * sin(t * 1.3f) + 0.05f * sin(t * 3.1f + 1f)
    val dy = 0.08f * cos(t * 1.1f + 0.5f) + 0.04f * sin(t * 2.7f)
    val p = Ck.frac(t / 5f) * 5f
    val k = Ck.window(p, 3f, 4.6f, 0.4f)
    out[0] = Ck.lerp(dx, 0.8f * cos(3.6f), k)
    out[1] = Ck.lerp(dy, 0.8f * sin(3.6f), k)
}

/** Dead zone: a resting thumb or a worn stick drifts; a bigger dead ring keeps the game still. */
internal class DeadzoneDrawer(
    private val physical: Boolean,
    private val dzBefore: Float,
    private val dzAfter: Float,
    private val tagBefore: String,
    private val tagAfter: String
) : PreviewDrawer {
    private val input = FloatArray(2)

    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val dz = if (after) dzAfter else dzBefore
        val sx = w * 0.24f
        val sy = h * 0.52f
        val r = h * 0.25f
        driftInput(t, input)
        val ix = input[0]
        val iy = input[1]
        sourceIcon(c, sx, h * 0.12f, h * 0.065f, physical)
        Ck.stick(c, sx, sy, r, ix, iy, 1f, physical = physical)
        // The dead ring: while the cap stays inside it, nothing reaches the game.
        val travel = r - r * 0.47f * 0.55f
        val ring = r * 0.47f + dz * travel
        Ck.fill.color = Ck.alpha(Ck.AMBER, 0.14f)
        c.drawCircle(sx, sy, ring, Ck.fill)
        Ck.stroke.pathEffect = Ck.dashed()
        Ck.stroke.color = Ck.AMBER
        Ck.stroke.strokeWidth = 1.8f * Ck.d
        c.drawCircle(sx, sy, ring, Ck.stroke)
        Ck.stroke.pathEffect = null
        if (!physical) Ck.finger(c, Ck.knobX(sx, r, ix), Ck.knobY(sy, r, iy), r * 0.42f, 1f)
        Ck.tag(c, if (after) tagAfter else tagBefore, sx, h * 0.89f, h * 0.06f, Ck.AMBER)

        val fx = w * 0.71f
        val half = h * 0.37f
        Ck.arrow(c, sx + r + 8f * Ck.d, sy, fx - half - 8f * Ck.d, sy, 0x66FFFFFF, 2f * Ck.d)
        outputField(c, fx, sy, half)
        // Trail of recent output, then the marker. Small outputs are magnified so drift is easy to see.
        Ck.path.reset()
        var mx = 0f
        var my = 0f
        for (i in 16 downTo 0) {
            driftInput(t - i * 0.05f, input)
            val m = hypot(input[0], input[1])
            val outMag = if (m < dz) 0f else min(1f, (m - dz) / (1f - dz) * 3.5f)
            val k = if (m > 0f) outMag / m * half * 0.82f else 0f
            val px = fx + input[0] * k
            val py = sy + input[1] * k
            if (i == 16) Ck.path.moveTo(px, py) else Ck.path.lineTo(px, py)
            mx = px; my = py
        }
        Ck.stroke.color = Ck.alpha(Ck.TEAL, 0.5f)
        Ck.stroke.strokeWidth = 2f * Ck.d
        c.drawPath(Ck.path, Ck.stroke)
        val still = hypot(mx - fx, my - sy) < 1f
        if (still) {
            Ck.stroke.color = Ck.alpha(Ck.GREEN, 0.7f)
            Ck.stroke.strokeWidth = 2f * Ck.d
            c.drawCircle(fx, sy, h * 0.09f, Ck.stroke)
        }
        marker(c, mx, my, h * 0.07f, aim = false, color = if (still) Ck.GREEN else Ck.TEAL)
    }
}

/** Walk: with the Walk button held, full stick tilt is capped, so the character walks instead of running. */
internal val walkDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val limit = if (after) 0.7f else 0.35f
    // Walk button held by one finger.
    val bx = w * 0.1f
    val by = h * 0.27f
    val br = h * 0.085f
    Ck.glow(c, bx, by, br, Ck.AMBER, 0.8f)
    Ck.fill.color = 0xFF151A22.toInt()
    c.drawCircle(bx, by, br, Ck.fill)
    Ck.stroke.color = Ck.AMBER
    Ck.stroke.strokeWidth = 1.6f * Ck.d
    c.drawCircle(bx, by, br, Ck.stroke)
    Ck.icon(c, Ck.ICON_STEPS, bx, by, br * 0.55f, Ck.AMBER)
    Ck.finger(c, bx + br * 0.75f, by + br * 0.75f, br * 0.6f, 1f)

    // The thumb asks for full tilt; the stick stops at the limit ring.
    val sx = w * 0.3f
    val sy = h * 0.6f
    val r = h * 0.23f
    val ang = -0.35f + 0.25f * sin(t * 1.2f)
    val kx = cos(ang) * limit
    val ky = sin(ang) * limit
    Ck.stick(c, sx, sy, r, kx, ky, 1f, active = 0.8f)
    val travel = r - r * 0.47f * 0.55f
    Ck.stroke.pathEffect = Ck.dashed()
    Ck.stroke.color = Ck.AMBER
    Ck.stroke.strokeWidth = 1.8f * Ck.d
    c.drawCircle(sx, sy, limit * travel + r * 0.47f, Ck.stroke)
    Ck.stroke.pathEffect = null
    // The thumb itself is at full tilt; the cap is held back.
    Ck.stroke.color = 0x55FFFFFF
    Ck.stroke.strokeWidth = 1.4f * Ck.d
    c.drawLine(Ck.knobX(sx, r, kx), Ck.knobY(sy, r, ky), sx + cos(ang) * travel, sy + sin(ang) * travel, Ck.stroke)
    Ck.finger(c, sx + cos(ang) * travel, sy + sin(ang) * travel, r * 0.42f, 1f)

    // The lane: the character's pace follows the capped tilt.
    val l = w * 0.54f
    val rgt = w * 0.95f
    val top = h * 0.3f
    val bot = h * 0.62f
    Ck.card(c, l, top, rgt, bot, h * 0.05f)
    val ly = (top + bot) / 2f
    val run = Ck.frac(t * 0.42f * limit)
    val x = l + h * 0.06f + run * (rgt - l - h * 0.12f)
    for (i in 1..5) {
        val fxp = x - i * h * 0.055f
        if (fxp < l + h * 0.03f) break
        Ck.fill.color = Ck.alpha(Ck.TEAL, 0.5f * (1f - i / 6f))
        c.drawCircle(fxp, ly + (if (i % 2 == 0) -1f else 1f) * h * 0.02f, h * 0.012f, Ck.fill)
    }
    marker(c, x, ly, h * 0.07f, aim = false, color = Ck.TEAL)
    // Speed bar.
    Ck.rect.set(l, h * 0.72f, rgt, h * 0.77f)
    Ck.fill.color = 0x22FFFFFF
    c.drawRoundRect(Ck.rect, h * 0.025f, h * 0.025f, Ck.fill)
    Ck.rect.right = l + (rgt - l) * limit
    Ck.fill.color = Ck.AMBER
    c.drawRoundRect(Ck.rect, h * 0.025f, h * 0.025f, Ck.fill)
    Ck.tag(c, if (after) "70%" else "35%", (l + rgt) / 2f, h * 0.88f, h * 0.06f, Ck.AMBER)
}

private fun dz(v: Float, zone: Float) = if (v < zone) 0f else (v - zone) / (1f - zone)

/**
 * A response graph: the stick on the left travels up and down, the dot rides the curve. Optional shaded
 * bands: the stick dead zone along the travel axis and the game's own dead zone along the output axis.
 */
internal class CurveDrawer(
    private val before: Curve,
    private val after: Curve,
    private val tagBefore: String?,
    private val tagAfter: String?,
    private val physical: Boolean,
    private val deadIn: Float = 0f,
    private val gameDead: Float = 0f,
    /** The dead band as the stick feels it with the setting on, when it differs from [deadIn]. */
    private val deadInAfter: Float = deadIn,
    private val iconBefore: Int = -1,
    private val iconAfter: Int = -1
) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val second = after
        val x = 0.5f - 0.5f * cos(t * 0.9f)
        val sx = w * 0.15f
        val sy = h * 0.55f
        val r = h * 0.17f
        sourceIcon(c, sx, h * 0.17f, h * 0.06f, physical)
        Ck.stick(c, sx, sy, r, 0f, -x, 1f, active = x, physical = physical)
        if (!physical) Ck.finger(c, sx, Ck.knobY(sy, r, -x), r * 0.42f, 1f)
        val color = if (second) Ck.AMBER else Ck.TEAL
        val y = Ck.graph(c, w * 0.31f, h * 0.07f, w * 0.96f, h * 0.93f, if (second) this.after else before, x, color)
        val gl = Ck.graphLeft
        val gt = Ck.graphTop
        val gr = Ck.graphRight
        val gb = Ck.graphBottom
        Ck.stroke.pathEffect = Ck.dashed()
        Ck.stroke.strokeWidth = 1.4f * Ck.d
        val band = if (second) deadInAfter else deadIn
        if (band > 0f) {
            val dx = gl + band * (gr - gl)
            Ck.fill.color = Ck.alpha(Ck.AMBER, 0.12f)
            c.drawRect(gl, gt, dx, gb, Ck.fill)
            Ck.stroke.color = Ck.alpha(Ck.AMBER, 0.6f)
            c.drawLine(dx, gt, dx, gb, Ck.stroke)
        }
        if (gameDead > 0f) {
            val dy = gb - gameDead * (gb - gt)
            Ck.fill.color = Ck.alpha(Ck.RED, 0.12f)
            c.drawRect(gl, dy, gr, gb, Ck.fill)
            Ck.stroke.color = Ck.alpha(Ck.RED, 0.6f)
            c.drawLine(gl, dy, gr, dy, Ck.stroke)
        }
        Ck.stroke.pathEffect = null
        if (gameDead > 0f) {
            // Does the game react yet? Its character only moves above its own dead zone.
            val moving = y > gameDead + 0.005f
            val ix = sx
            val iy = h * 0.87f
            val tint = if (moving) Ck.GREEN else Ck.RED
            Ck.card(c, ix - h * 0.09f, iy - h * 0.07f, ix + h * 0.09f, iy + h * 0.07f, h * 0.07f, 1f, tint)
            Ck.glow(c, ix, iy, h * 0.05f, tint, if (moving) 0.8f else 0.3f)
            Ck.icon(c, Ck.ICON_STEPS, ix, iy, h * 0.045f, if (moving) Ck.GREEN else Ck.MUTED)
        }
        val tag = if (second) tagAfter else tagBefore
        val icon = if (second) iconAfter else iconBefore
        if (tag != null) Ck.tag(c, tag, gl + h * 0.12f, gt + h * 0.06f, h * 0.06f, color)
        if (icon >= 0) {
            Ck.card(c, gl + h * 0.02f, gt + h * 0.01f, gl + h * 0.16f, gt + h * 0.13f, h * 0.04f, 1f, color)
            Ck.icon(c, icon, gl + h * 0.09f, gt + h * 0.07f, h * 0.04f, color)
        }
    }

    companion object {
        val negativeBefore = Curve { x -> dz(x, 0.25f) }
        val negativeAfter = Curve { x -> dz(min(1f, x / 0.8f), 0.25f) }
        val antiBefore = Curve { x -> dz(x, 0.1f) }
        val antiAfter = Curve { x -> val s = dz(x, 0.1f); if (s > 0f) 0.28f + s * 0.72f else 0f }
        val linear = Curve { x -> x }
        val curved = Curve { x -> x.pow(1.8f) }
        val precise = Curve { x -> x.pow(2f) }
        val fast = Curve { x -> x.pow(0.6f) }
    }
}

/** A trigger seen from the side, pulled back by [travel] around its pivot at (x, y); [name] like "R2". */
private fun trigger(c: Canvas, x: Float, y: Float, s: Float, travel: Float, name: String) {
    // Housing above the pivot.
    Ck.rect.set(x - s * 0.55f, y - s * 0.32f, x + s * 0.5f, y + s * 0.04f)
    Ck.fill.color = Ck.BODY
    c.drawRoundRect(Ck.rect, s * 0.14f, s * 0.14f, Ck.fill)
    Ck.stroke.color = Ck.BODY_RIM
    Ck.stroke.strokeWidth = 1.4f * Ck.d
    c.drawRoundRect(Ck.rect, s * 0.14f, s * 0.14f, Ck.stroke)
    // The name sits upright on the housing; only the blade swings.
    Ck.label(c, name, x - s * 0.02f, y - s * 0.14f, s * 0.17f, Ck.INK)
    c.save()
    // Pulling swings the blade back (towards the right) around its pivot.
    c.rotate(-travel * 18f, x, y)
    val p = Ck.path
    p.reset()
    // A trigger blade seen from the side: a broad top under the pivot, a concave finger face on the left
    // and a rounded tip.
    p.moveTo(x - s * 0.34f, y + s * 0.02f)
    p.cubicTo(x - s * 0.28f, y + s * 0.3f, x - s * 0.36f, y + s * 0.6f, x - s * 0.2f, y + s * 0.84f)
    p.quadTo(x - s * 0.1f, y + s * 0.96f, x + s * 0.02f, y + s * 0.86f)
    p.cubicTo(x + s * 0.02f, y + s * 0.6f, x + s * 0.12f, y + s * 0.28f, x + s * 0.26f, y + s * 0.02f)
    p.close()
    Ck.glow(c, x - s * 0.12f, y + s * 0.5f, s * 0.32f, Ck.TEAL, travel)
    Ck.fill.color = Ck.mixColor(0xFF39414E.toInt(), 0xFF3E7F7A.toInt(), travel)
    c.drawPath(p, Ck.fill)
    Ck.stroke.color = Ck.mixColor(Ck.BODY_RIM, Ck.TEAL, travel)
    c.drawPath(p, Ck.stroke)
    // Grip ridges on the finger face.
    Ck.stroke.color = Ck.alpha(Ck.BODY_RIM, 0.7f)
    for (i in 0 until 3) {
        val ry = y + s * (0.42f + i * 0.12f)
        c.drawLine(x - s * 0.26f, ry, x - s * 0.1f, ry + s * 0.03f, Ck.stroke)
    }
    c.restore()
}

/** A vertical travel gauge with an optional dead band at the bottom. */
private fun gauge(c: Canvas, cx: Float, top: Float, bottom: Float, width: Float, value: Float, dead: Float, color: Int) {
    Ck.rect.set(cx - width / 2f, top, cx + width / 2f, bottom)
    Ck.fill.color = 0x22FFFFFF
    c.drawRoundRect(Ck.rect, width / 2f, width / 2f, Ck.fill)
    if (dead > 0f) {
        Ck.rect.set(cx - width / 2f, bottom - (bottom - top) * dead, cx + width / 2f, bottom)
        Ck.fill.color = Ck.alpha(Ck.AMBER, 0.3f)
        c.drawRoundRect(Ck.rect, width / 2f, width / 2f, Ck.fill)
        Ck.stroke.pathEffect = Ck.dashed()
        Ck.stroke.color = Ck.AMBER
        Ck.stroke.strokeWidth = 1.6f * Ck.d
        val dy = bottom - (bottom - top) * dead
        c.drawLine(cx - width, dy, cx + width, dy, Ck.stroke)
        Ck.stroke.pathEffect = null
    }
    if (value > 0.005f) {
        Ck.rect.set(cx - width * 0.32f, bottom - (bottom - top) * value, cx + width * 0.32f, bottom - width * 0.18f)
        Ck.fill.color = color
        if (Ck.rect.height() > 0f) c.drawRoundRect(Ck.rect, width * 0.32f, width * 0.32f, Ck.fill)
    }
}

/** Trigger dead zone: light, accidental travel lights the output with a small zone, but not with a larger one. */
internal val triggerDeadzoneDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val zone = if (after) 0.2f else 0.03f
    val p = Ck.frac(t / 5f) * 5f
    val light = 0.08f + 0.05f * sin(p * 9f) + 0.03f * sin(p * 23f)
    val travel = Ck.lerp(light, 1f, Ck.window(p, 2f, 3.5f, 0.4f))
    val out = dz(travel, zone)
    trigger(c, w * 0.21f, h * 0.24f, h * 0.5f, travel, "R2")
    gauge(c, w * 0.42f, h * 0.14f, h * 0.8f, h * 0.075f, travel, zone, Ck.TEAL)
    Ck.tag(c, if (after) "20%" else "3%", w * 0.42f, h * 0.9f, h * 0.06f, Ck.AMBER)
    Ck.arrow(c, w * 0.5f, h * 0.47f, w * 0.62f, h * 0.47f, 0x66FFFFFF, 2f * Ck.d)
    // What the game gets: a brake light.
    val lx = w * 0.78f
    val ly = h * 0.47f
    val lr = h * 0.15f
    Ck.glow(c, lx, ly, lr, Ck.RED, out * 1.4f)
    Ck.fill.color = 0xFF2A1416.toInt()
    c.drawCircle(lx, ly, lr, Ck.fill)
    Ck.fill.color = Ck.alpha(Ck.RED, 0.15f + 0.85f * min(1f, out * 3f))
    c.drawCircle(lx, ly, lr * 0.8f, Ck.fill)
    Ck.stroke.color = 0x55FFFFFF
    Ck.stroke.strokeWidth = 1.4f * Ck.d
    c.drawCircle(lx, ly, lr, Ck.stroke)
    if (out <= 0f) Ck.check(c, lx + lr * 0.85f, ly - lr * 0.85f, h * 0.035f)
}

/** Trigger to stick: pulling R2 (L2) also pushes the right stick up (down), or does nothing to it. */
internal class TriggerToStickDrawer(private val up: Boolean) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val press = 0.5f - 0.5f * cos(t * 1.6f)
        trigger(c, w * 0.21f, h * 0.24f, h * 0.5f, press, if (up) "R2" else "L2")
        val ax1 = w * 0.36f
        val ax2 = w * 0.54f
        val ay = h * 0.5f
        if (after) {
            Ck.arrow(c, ax1, ay, ax2, ay, Ck.alpha(Ck.TEAL, 0.4f + 0.6f * press), 3f * Ck.d)
        } else {
            Ck.arrow(c, ax1, ay, ax2, ay, 0x44FFFFFF, 2f * Ck.d)
            Ck.ban(c, (ax1 + ax2) / 2f, ay, h * 0.05f)
        }
        val sx = w * 0.75f
        val r = h * 0.25f
        val ky = if (after) (if (up) -press else press) * 0.95f else 0f
        Ck.stick(c, sx, ay, r, 0f, ky, 1f, active = if (after) press else 0f)
        Ck.label(c, "R", sx, Ck.knobY(ay, r, ky), r * 0.3f, Ck.alpha(Ck.INK, 0.8f))
        if (after && press > 0.2f) {
            val dir = if (up) -1f else 1f
            Ck.arrowHead(c, sx + r * 1.3f, ay + dir * r * 0.5f, h * 0.035f, if (up) -90f else 90f, Ck.alpha(Ck.TEAL, press))
        }
    }
}

/** Pressure modifier: while it is held, a press sends only the set share of full pressure. */
internal val pressureDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val amount = if (after) 0.7f else 0.3f
    val p = Ck.frac(t / 1.8f) * 1.8f
    val press = Ck.window(p, 0.25f, 1.3f, 0.2f)
    // The modifier, held.
    val mx = w * 0.12f
    val my = h * 0.28f
    val mr = h * 0.085f
    Ck.glow(c, mx, my, mr, Ck.AMBER, 0.8f)
    Ck.fill.color = 0xFF151A22.toInt()
    c.drawCircle(mx, my, mr, Ck.fill)
    Ck.stroke.color = Ck.AMBER
    Ck.stroke.strokeWidth = 1.6f * Ck.d
    c.drawCircle(mx, my, mr, Ck.stroke)
    Ck.icon(c, Ck.ICON_GAUGE, mx, my, mr * 0.55f, Ck.AMBER)
    Ck.finger(c, mx + mr * 0.15f, my + mr * 0.1f, mr * 0.8f, 1f)
    // ✕ pressed again and again.
    val bx = w * 0.32f
    val by = h * 0.62f
    val br = h * 0.13f
    Ck.faceButton(c, bx, by, br, Ck.CROSS, 1f, press)
    Ck.finger(c, bx + br * 0.1f, by + br * 0.15f - (1f - press) * br * 0.35f, br * 0.7f, press)
    Ck.arrow(c, bx + br * 1.3f, by, w * 0.56f, by, 0x55FFFFFF, 2f * Ck.d)
    // Pressure gauge: full press would reach the dashed 100% line.
    val gx = w * 0.66f
    val top = h * 0.12f
    val bottom = h * 0.88f
    gauge(c, gx, top, bottom, h * 0.11f, amount * press, 0f, Ck.mixColor(Ck.TEAL, Ck.AMBER, amount))
    Ck.stroke.pathEffect = Ck.dashed()
    Ck.stroke.color = 0x88FFFFFF.toInt()
    Ck.stroke.strokeWidth = 1.4f * Ck.d
    c.drawLine(gx - h * 0.1f, top + h * 0.02f, gx + h * 0.1f, top + h * 0.02f, Ck.stroke)
    Ck.stroke.pathEffect = null
    Ck.label(c, "100%", gx + h * 0.2f, top + h * 0.02f, h * 0.05f, Ck.MUTED)
    val level = bottom - (bottom - top) * amount
    Ck.tag(c, if (after) "70%" else "30%", gx + h * 0.22f, level, h * 0.06f, Ck.AMBER)
}

/** Left stick as D-pad: the same circling thumb gives a smooth analog path, or snaps to eight D-pad directions. */
internal class DpadStickDrawer : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val ang = t * 1.4f
        val kx = cos(ang) * 0.85f
        val ky = sin(ang) * 0.85f
        val sx = w * 0.24f
        val sy = h * 0.52f
        val r = h * 0.25f
        inputStick(c, sx, sy, r, kx, ky, physical = true, name = "L")
        val fx = w * 0.71f
        val half = h * 0.37f
        Ck.arrow(c, sx + r * 1.08f, sy, fx - half - 8f * Ck.d, sy, 0x66FFFFFF, 2f * Ck.d)
        if (!after) {
            outputField(c, fx, sy, half)
            marker(c, fx + kx * half * 0.8f, sy + ky * half * 0.8f, h * 0.075f, aim = false, color = Ck.TEAL)
            return
        }
        // Eight sectors: the nearest of the four arms, plus its neighbour on a diagonal.
        val deg = ((Math.toDegrees(ang.toDouble()).toFloat() % 360f) + 360f) % 360f
        val sector = ((deg + 22.5f) / 45f).toInt() % 8
        val s = half * 0.82f
        Ck.dpad(c, fx, sy, s, 1f)
        // Sector 0 is right (arm 1), going clockwise in screen space.
        val arms = when (sector) {
            0 -> intArrayOf(1); 1 -> intArrayOf(1, 2); 2 -> intArrayOf(2); 3 -> intArrayOf(2, 3)
            4 -> intArrayOf(3); 5 -> intArrayOf(3, 0); 6 -> intArrayOf(0); else -> intArrayOf(0, 1)
        }
        val arm = s * 0.36f
        for (k in arms) {
            val a = k * 90f - 90f
            val rad = Math.toRadians(a.toDouble()).toFloat()
            val ax = fx + cos(rad) * s * 0.64f
            val ay = sy + sin(rad) * s * 0.64f
            Ck.glow(c, ax, ay, arm * 0.9f, Ck.AMBER, 1f)
            Ck.arrowHead(c, ax, ay, arm * 0.42f, a, Ck.AMBER)
        }
    }
}

/** Mouse aiming: moving the mouse turns the aim, or does nothing to it. */
internal class MouseAimDrawer : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val mx = sin(t * 1.1f) * 0.8f
        val my = sin(t * 1.7f + 0.6f) * 0.5f
        // A mouse sliding over its pad.
        val px = w * 0.24f
        val py = h * 0.52f
        val pr = h * 0.3f
        Ck.card(c, px - pr, py - pr, px + pr, py + pr, pr * 0.16f)
        val bx = px + mx * pr * 0.45f
        val by = py + my * pr * 0.45f
        val bw = pr * 0.34f
        val bh = pr * 0.5f
        Ck.rect.set(bx - bw, by - bh, bx + bw, by + bh)
        Ck.fill.color = 0xFF3B4454.toInt()
        c.drawRoundRect(Ck.rect, bw, bw, Ck.fill)
        Ck.stroke.color = Ck.alpha(Ck.WHITE, 0.45f)
        Ck.stroke.strokeWidth = 1.3f * Ck.d
        c.drawRoundRect(Ck.rect, bw, bw, Ck.stroke)
        c.drawLine(bx, by - bh, bx, by - bh * 0.15f, Ck.stroke)
        c.drawLine(bx - bw, by - bh * 0.15f, bx + bw, by - bh * 0.15f, Ck.stroke)
        val fx = w * 0.71f
        val half = h * 0.37f
        Ck.arrow(c, px + pr + 6f * Ck.d, py, fx - half - 8f * Ck.d, py, 0x66FFFFFF, 2f * Ck.d)
        outputField(c, fx, py, half)
        if (after) {
            marker(c, fx + mx * half * 0.8f, py + my * half * 0.8f, h * 0.075f, aim = true, color = Ck.AMBER)
        } else {
            marker(c, fx, py, h * 0.075f, aim = true, color = Ck.MUTED)
            Ck.ban(c, fx + half * 0.62f, py - half * 0.62f, h * 0.06f)
        }
    }
}
