// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import kotlin.math.abs
import kotlin.math.sign
import kotlin.math.sin

/* Gyro stick, light-gun aim source, gyro inversion and the game-menu handle's side, size and opacity. */

/** Gyro stick: the phone's turn drives the right stick (camera reticle) or the left stick (character). */
internal val gyroStickDrawer = PreviewDrawer { c, w, h, t, second, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val ang = 16f * sin(t * 1.1f)
    val px = w * 0.17f
    val py = h * 0.5f
    val save = Ck.phoneBegin(c, px, py, h * 0.44f, h * 0.22f, ang)
    Ck.miniGame(c, Ck.screen, 0.9f)
    c.restoreToCount(save)
    Ck.stroke.color = Ck.alpha(Ck.WHITE, 0.45f)
    Ck.stroke.strokeWidth = 1.6f * Ck.d
    Ck.rect.set(px - h * 0.27f, py - h * 0.27f, px + h * 0.27f, py + h * 0.27f)
    c.drawArc(Ck.rect, 55f, 70f, false, Ck.stroke)

    val sx = w * 0.45f
    val r = h * 0.15f
    val kx = ang / 16f * 0.85f
    val ky = 0.15f * sin(t * 2.2f)
    Ck.arrow(c, px + h * 0.26f, py, sx - r - 8f * Ck.d, py, 0x66FFFFFF, 2f * Ck.d)
    val color = if (second) Ck.TEAL else Ck.AMBER
    Xi.thumbStick(c, sx, py, r, kx, ky, physical = true, name = if (second) "L" else "R", active = 0.8f)
    val fx = w * 0.82f
    val half = h * 0.28f
    Ck.arrow(c, sx + r + 8f * Ck.d, py, fx - half - 8f * Ck.d, py, 0x66FFFFFF, 2f * Ck.d)
    Xi.field(c, fx, py, half)
    Xi.marker(c, fx + kx * half * 0.85f, py + ky * half * 0.85f, h * 0.065f, aim = !second, color = color)
}

/** Light-gun aim: the cursor follows the phone's tilt, or a stick under the thumb. */
internal val lightGunAimDrawer = PreviewDrawer { c, w, h, t, second, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, Xi.opts)
    val ax = sin(t * 0.9f)
    val ay = sin(t * 1.3f + 0.6f)
    val x = w * (0.5f + 0.3f * ax)
    val y = h * (0.42f + 0.16f * ay)
    if (!second) {
        val px = w * 0.15f
        val py = h * 0.22f
        val save = Ck.phoneBegin(c, px, py, h * 0.34f, h * 0.17f, ax * 16f)
        Ck.miniGame(c, Ck.screen, 0.9f)
        c.restoreToCount(save)
        Ck.stroke.color = Ck.alpha(Ck.WHITE, 0.5f)
        Ck.stroke.strokeWidth = 1.6f * Ck.d
        Ck.rect.set(px - h * 0.22f, py - h * 0.22f, px + h * 0.22f, py + h * 0.22f)
        c.drawArc(Ck.rect, 50f, 80f, false, Ck.stroke)
    } else {
        val sx = w - h * 0.3f
        val sy = h * 0.7f
        val r = h * 0.15f
        val kx = ax * 0.85f
        val ky = ay * 0.7f
        Ck.stick(c, sx, sy, r, kx, ky, 0.9f, active = 0.8f)
        Ck.finger(c, Ck.knobX(sx, r, kx), Ck.knobY(sy, r, ky), h * 0.06f, 1f)
    }
    val shot = Ck.frac(t / 1.4f)
    Ck.reticle(c, x, y, h * 0.075f, Ck.RED, 1f)
    if (shot < 0.25f) {
        Ck.stroke.color = Ck.alpha(Ck.GOLD, 1f - shot / 0.25f)
        Ck.stroke.strokeWidth = 2f * Ck.d
        c.drawCircle(x, y, h * (0.05f + shot * 0.4f), Ck.stroke)
    }
}

/**
 * Invert gyro X / Y: the phone turns (seen from the front) or tilts (seen edge-on); the aim moves the same
 * way, or the opposite way.
 */
internal class GyroInvertDrawer(private val vertical: Boolean) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val v = sin(t * 1.4f)
        val strength = abs(v)
        val sv = sign(v)
        val px = w * 0.2f
        val py = h * 0.52f
        if (vertical) {
            // Edge-on: positive v lifts the phone's right end.
            Xi.phoneEdge(c, px, py, h * 0.56f, -v * 20f)
            if (strength > 0.15f) {
                val ex = px + h * 0.33f
                Ck.arrow(c, ex, py, ex, py - sv * h * 0.2f, Ck.alpha(Ck.TEAL, strength * 0.85f), 3f * Ck.d)
            }
        } else {
            val save = Ck.phoneBegin(c, px, py, h * 0.46f, h * 0.23f, v * 18f)
            Ck.miniGame(c, Ck.screen, 0.9f)
            c.restoreToCount(save)
            // The turn, as a curved arrow over the phone.
            if (strength > 0.15f) {
                Ck.stroke.color = Ck.alpha(Ck.TEAL, strength * 0.85f)
                Ck.stroke.strokeWidth = 3f * Ck.d
                val rr = h * 0.3f
                Ck.rect.set(px - rr, py - rr, px + rr, py + rr)
                c.drawArc(Ck.rect, -90f - 22f, 44f, false, Ck.stroke)
                val endDeg = -90f + 22f * sv
                val rad = Math.toRadians(endDeg.toDouble())
                Ck.arrowHead(
                    c, px + (kotlin.math.cos(rad) * rr).toFloat(), py + (sin(rad) * rr).toFloat(),
                    h * 0.03f, if (sv > 0f) 0f else 180f, Ck.alpha(Ck.TEAL, strength * 0.85f)
                )
            }
        }
        val fx = w * 0.73f
        val half = h * 0.35f
        Ck.arrow(c, px + h * 0.41f, py, fx - half - 8f * Ck.d, py, 0x55FFFFFF, 2f * Ck.d)
        Xi.field(c, fx, py, half)
        val m = if (after) -1f else 1f
        val color = if (after) Ck.AMBER else Ck.TEAL
        val push = v * 0.85f * m
        // The same way: a right turn aims right, a lifted end aims up.
        val ox = if (vertical) 0f else push
        val oy = if (vertical) -push else 0f
        if (strength > 0.15f) {
            val olen = half * 0.92f
            Ck.arrow(
                c, fx, py, fx + (if (vertical) 0f else olen * sign(ox)), py + (if (vertical) olen * sign(oy) else 0f),
                Ck.alpha(color, strength * 0.7f), 3f * Ck.d
            )
        }
        Xi.marker(c, fx + ox * half * 0.8f, py + oy * half * 0.8f, h * 0.075f, aim = true, color = color)
    }
}

/** Handle side: the tab sits on the right or the left edge; pulling it brings the quick actions in from there. */
internal val handleSideDrawer = PreviewDrawer { c, w, h, t, second, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, Xi.opts)
    val left = second
    val cycle = 5f
    val p = Ck.frac(t / cycle) * cycle
    val pull = Ck.ease((p - 1.0f) / 0.6f) * (1f - Ck.ease((p - 1.6f) / 0.3f))
    val open = Ck.window(p, 1.45f, 4.2f, 0.35f)
    Xi.quickPanel(c, w, h, open, left)
    val edge = if (left) 0f else w
    val dir = if (left) 1f else -1f
    val hx = edge + dir * pull * w * 0.08f
    Xi.handle(c, hx, h * 0.5f, h, 0.7f * (1f - open * 0.6f), left)
    val fingerOn = Ck.window(p, 0.7f, 1.9f, 0.15f)
    if (fingerOn > 0f) Ck.finger(c, hx + dir * h * 0.03f, h * 0.5f, h * 0.06f, if (p in 0.95f..1.65f) 1f else 0f)
}

/** Handle size: a small or a big tab on the right edge; a tap shows how easy it is to hit. */
internal val handleSizeDrawer = PreviewDrawer { c, w, h, t, second, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, Xi.opts)
    val k = if (second) 1.6f else 0.6f
    Xi.handle(c, w, h * 0.5f, h, 0.75f, left = false, k = k)
    val p = Ck.frac(t / 2.6f) * 2.6f
    val tap = Ck.window(p, 0.9f, 1.2f, 0.06f)
    val near = Ck.window(p, 0.5f, 1.9f, 0.2f)
    if (near > 0f) {
        Ck.finger(c, w - h * 0.035f * k, h * 0.5f, h * 0.06f, tap, if (p in 0.95f..1.7f) (p - 0.95f) / 0.75f else -1f)
    }
    Ck.tag(c, if (second) "160%" else "60%", w / 2f, h * 0.1f, h * 0.055f, Ck.AMBER)
}

/** Handle opacity: the tab barely shows over the game, or stands out clearly. */
internal val handleOpacityDrawer = PreviewDrawer { c, w, h, t, second, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, Xi.opts)
    Xi.handle(c, w, h * 0.5f, h, if (second) 1f else 0.15f, left = false, k = 1.15f)
    Ck.tag(c, if (second) "100%" else "15%", w / 2f, h * 0.1f, h * 0.055f, Ck.AMBER)
}
