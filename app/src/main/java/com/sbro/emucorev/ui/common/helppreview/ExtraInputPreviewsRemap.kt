// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.Path
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.ceil
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

/*
 * Previews for the touch stick feel and the remap profile: floating sticks, 8-way snapping, idle opacity,
 * per-game own settings, swaps, D-pad / stick conversions, turbo and digital triggers.
 */

/**
 * Floating stick: the thumb lands away from the stick's centre. Fixed, the stick jumps to a full tilt at once;
 * floating, the stick moves under the thumb and starts from neutral, so only the slide afterwards tilts it.
 */
internal class FloatingStickDrawer(private val right: Boolean) : PreviewDrawer {
    private val clip = Path()

    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = false)
        scene.draw(c, w, h, t, Xi.opts)
        val o = Xi.look
        o.reset()
        o.alpha = 0.85f
        // The right stick is optional on the PSP layout: it is on screen when it is the one that floats.
        o.rightStick = right
        // The other stick idles under the other thumb.
        if (right) {
            o.lx = 0.45f * sin(t * 1.1f); o.ly = -0.3f * cos(t * 0.8f); o.lActive = 0.5f
        } else {
            o.rx = 0.4f * cos(t * 0.9f + 1f); o.ry = 0.3f * sin(t * 1.3f); o.rActive = 0.5f
        }
        o.layout(w, h)
        val hx = if (right) o.rsX else o.lsX
        val hy = if (right) o.rsY else o.lsY
        val r = o.stickR
        // The overlay without its own copy of this stick; this one is drawn below where it really is.
        clip.reset()
        clip.addCircle(hx, hy, r * 1.12f, Path.Direction.CW)
        c.save()
        c.clipOutPath(clip)
        drawOverlay(c, w, h, o)
        c.restore()

        // The stick's touch area.
        val zone = r * 1.5f
        Ck.rect.set(hx - zone, hy - zone, hx + zone, min(h - 2f * Ck.d, hy + zone))
        Ck.stroke.pathEffect = Ck.dashed()
        Ck.stroke.color = Ck.alpha(Ck.WHITE, 0.4f)
        Ck.stroke.strokeWidth = 1.4f * Ck.d
        c.drawRoundRect(Ck.rect, r * 0.4f, r * 0.4f, Ck.stroke)
        Ck.stroke.pathEffect = null

        val cycle = 3.6f
        val p = Ck.frac(t / cycle) * cycle
        val out = if (right) 1f else -1f
        // The thumb lands up and outwards inside the area, then slides inwards a little.
        val lx = hx + out * r * 0.85f
        val ly = hy - r * 0.9f
        val contact = Ck.window(p, 0.6f, 2.7f, 0.08f)
        val slide = Ck.ease((p - 1.1f) / 1.1f)
        val fx = lx - out * r * 0.75f * slide
        val fy = ly
        val follow = if (after) Ck.window(p, 0.6f, 2.78f, 0.14f) else 0f
        val cx = Ck.lerp(hx, lx, follow)
        val cy = Ck.lerp(hy, ly, follow)
        // Fixed: tilt measured from the stick's home. Floating: from where the thumb landed.
        val ox = if (after) lx else hx
        val oy = if (after) ly else hy
        var kx = (fx - ox) / r
        var ky = (fy - oy) / r
        val m = hypot(kx, ky)
        if (m > 1f) { kx /= m; ky /= m }
        kx *= contact
        ky *= contact
        val tilt = hypot(kx, ky)
        Ck.stick(c, cx, cy, r, kx, ky, 0.9f, active = contact)

        if (!after) {
            // The jolt: a full tilt the moment the thumb lands.
            val jolt = (p - 0.6f) / 0.6f
            if (jolt in 0f..1f) {
                Ck.stroke.color = Ck.alpha(Ck.AMBER, 1f - jolt)
                Ck.stroke.strokeWidth = 3f * Ck.d
                c.drawCircle(hx, hy, r * (1f + 0.7f * jolt), Ck.stroke)
            }
        } else {
            val pop = (p - 0.62f) / 0.5f
            if (pop in 0f..1f) {
                Ck.stroke.color = Ck.alpha(Ck.TEAL, 1f - pop)
                Ck.stroke.strokeWidth = 3f * Ck.d
                c.drawCircle(cx, cy, r * (0.6f + 0.6f * pop), Ck.stroke)
            }
        }
        // How far the game is pushed: a tilt arrow from the stick's centre.
        if (tilt > 0.08f) {
            val color = if (tilt > 0.7f) Ck.AMBER else Ck.TEAL
            val len = r * 1.45f * tilt
            Ck.arrow(c, cx, cy, cx + kx / tilt * len, cy + ky / tilt * len, Ck.alpha(color, 0.9f), 3f * Ck.d)
            Ck.tag(c, Xi.PCT[(tilt * 100f).roundToInt().coerceIn(0, 100)], cx, cy - r * 1.55f - h * 0.03f, h * 0.05f, color)
        }
        if (p in 0.3f..2.95f) Ck.finger(c, fx, fy, h * 0.06f, contact)
    }
}

/** Touches through the buttons: the finger presses a button; what the game shows under it reacts only when touches go through. */
internal val touchThroughDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val p = Ck.frac(t / 2.4f) * 2.4f
    val contact = if (p in 0.6f..1.5f) 1f else 0f
    val x = w * 0.5f
    val y = h * 0.5f
    val half = h * 0.3f
    val lit = after && contact > 0f
    val color = if (lit) Ck.AMBER else Ck.MUTED
    // the touch spot of the game
    Ck.rect.set(x - half * 1.5f, y - half, x + half * 1.5f, y + half)
    Ck.stroke.color = Ck.alpha(color, if (lit) 1f else 0.6f)
    Ck.stroke.strokeWidth = (if (lit) 3f else 1.6f) * Ck.d
    c.drawRoundRect(Ck.rect, half * 0.2f, half * 0.2f, Ck.stroke)
    if (lit) {
        Ck.stroke.color = Ck.alpha(Ck.AMBER, 0.5f)
        val grow = half * 0.18f * (1f + sin(p * 9f) * 0.3f)
        Ck.rect.inset(-grow, -grow)
        c.drawRoundRect(Ck.rect, half * 0.3f, half * 0.3f, Ck.stroke)
    }
    // the button over it
    Ck.stroke.color = if (contact > 0f) Ck.TEAL else Ck.alpha(Ck.WHITE, 0.7f)
    Ck.stroke.strokeWidth = 2.4f * Ck.d
    c.drawCircle(x, y, half * 0.55f, Ck.stroke)
    Ck.finger(c, x + half * 0.1f, y + half * 0.15f, h * 0.07f, contact)
}

/** 8-way snapping: the same circling thumb gives any angle, or one of eight directions at the same tilt. */
internal val snap8Drawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val ang = t * 0.9f
    val tilt = 0.8f
    val kx = cos(ang) * tilt
    val ky = sin(ang) * tilt
    val sx = w * 0.24f
    val sy = h * 0.53f
    val r = h * 0.25f
    Ck.icon(c, Ck.ICON_TOUCH, sx, h * 0.12f, h * 0.056f, Ck.MUTED)
    Xi.thumbStick(c, sx, sy, r, kx, ky, physical = false, name = null)
    val fx = w * 0.71f
    val half = h * 0.37f
    Ck.arrow(c, sx + r + 8f * Ck.d, sy, fx - half - 8f * Ck.d, sy, 0x66FFFFFF, 2f * Ck.d)
    Xi.field(c, fx, sy, half)
    val ro = tilt * half * 0.82f
    var outA = ang
    val color = if (after) Ck.AMBER else Ck.TEAL
    if (after) {
        val step = (PI / 4.0).toFloat()
        val n = floor(ang / step + 0.5f)
        outA = n * step
        for (i in 0 until 8) {
            val a = i * step
            val lit = abs(Ck.frac((outA - a) / (2f * PI.toFloat()) + 0.5f) - 0.5f) < 0.01f
            Ck.stroke.color = if (lit) Ck.alpha(Ck.AMBER, 0.8f) else 0x24FFFFFF
            Ck.stroke.strokeWidth = (if (lit) 2.4f else 1.4f) * Ck.d
            c.drawLine(fx + cos(a) * half * 0.14f, sy + sin(a) * half * 0.14f, fx + cos(a) * half * 0.86f, sy + sin(a) * half * 0.86f, Ck.stroke)
        }
        // A click ring right after each snap.
        val since = (ang / step + 0.5f) - n
        if (since < 0.35f) {
            Ck.stroke.color = Ck.alpha(Ck.AMBER, 1f - since / 0.35f)
            Ck.stroke.strokeWidth = 2f * Ck.d
            c.drawCircle(fx + cos(outA) * ro, sy + sin(outA) * ro, h * (0.05f + since * 0.12f), Ck.stroke)
        }
    } else {
        Ck.rect.set(fx - ro, sy - ro, fx + ro, sy + ro)
        Ck.stroke.color = Ck.alpha(Ck.TEAL, 0.45f)
        Ck.stroke.strokeWidth = 3f * Ck.d
        val deg = Math.toDegrees(ang.toDouble()).toFloat()
        c.drawArc(Ck.rect, deg - 80f, 80f, false, Ck.stroke)
    }
    Xi.marker(c, fx + cos(outA) * ro, sy + sin(outA) * ro, h * 0.075f, aim = false, color = color)
}

/** Idle opacity: a tap brings the controls back; after the idle time they fade to a faint or a firmer level. */
internal val dimOpacityDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, Xi.opts)
    val o = Xi.look
    o.reset()
    val cycle = 5f
    val p = Ck.frac(t / cycle) * cycle
    val level = if (after) 0.6f else 0.15f
    // Dim at the start of the loop, a two-thumb tap at 0.3 s brings them back, the fade starts at 2.2 s.
    val fade = if (p < 0.33f) 1f else Ck.ease((p - 2.2f) / 0.8f)
    o.alpha = Ck.lerp(0.92f, 0.92f * level, fade)
    o.layout(w, h)
    val tap = Ck.window(p, 0.3f, 0.62f, 0.08f)
    o.face[Ck.CROSS] = tap
    o.dpadDir = 1
    o.dpadPress = tap
    drawOverlay(c, w, h, o)
    if (p in 0.1f..1.1f) {
        val ripple = if (p in 0.3f..1f) (p - 0.3f) / 0.7f else -1f
        Ck.finger(c, o.faceX(Ck.CROSS), o.faceY(Ck.CROSS), h * 0.06f, tap, ripple)
        Ck.finger(c, o.dpadX + o.dpadS * 0.62f, o.dpadY, h * 0.06f, tap, ripple)
    }
    Ck.tag(c, if (after) "60%" else "15%", if (after) w * 0.75f else w * 0.25f, h * 0.1f, h * 0.055f, Ck.AMBER)
}

/**
 * Own settings for this game: off, both games follow the global settings; on, this game (the top disc) is fed
 * by its own copy, while the other game still follows the global one. [remap] picks the remap or stick feel.
 */
internal class OwnSettingsDrawer(private val remap: Boolean) : PreviewDrawer {
    private fun config(c: Canvas, x: Float, y: Float, s: Float, own: Boolean, t: Float) {
        val color = if (own) Ck.AMBER else Ck.TEAL
        if (remap) {
            Ck.glyph(c, Ck.CROSS, x - s * 0.62f, y, s * 0.34f, Ck.GLYPH[Ck.CROSS], 1f)
            Ck.arrowHead(c, x, y, s * 0.16f, 0f, Ck.alpha(color, 0.9f))
            val got = if (own) Ck.CIR else Ck.CROSS
            Ck.glyph(c, got, x + s * 0.62f, y, s * 0.34f, Ck.GLYPH[got], 1f)
        } else {
            val a = t * 1.3f
            Ck.stick(c, x, y, s * 0.62f, cos(a) * 0.6f, sin(a) * 0.6f, 1f, active = 0.5f)
            // The dead ring differs: a small one globally, a bigger one in the game's own feel.
            Ck.stroke.pathEffect = Ck.dashed()
            Ck.stroke.color = color
            Ck.stroke.strokeWidth = 1.4f * Ck.d
            c.drawCircle(x, y, s * (if (own) 0.46f else 0.33f), Ck.stroke)
            Ck.stroke.pathEffect = null
        }
    }

    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val gx = w * 0.2f
        val gy = h * 0.5f
        val dx = w * 0.83f
        val y1 = h * 0.27f
        val y2 = h * 0.74f
        val dr = h * 0.12f
        val ox = w * 0.55f
        // Links first, so the cards and discs sit on top.
        if (!after) Xi.link(c, gx + h * 0.17f, gy - h * 0.05f, dx - dr - 6f * Ck.d, y1, Ck.TEAL, 0.85f, t)
        Xi.link(c, gx + h * 0.17f, gy + h * 0.05f, dx - dr - 6f * Ck.d, y2, Ck.TEAL, 0.85f, t + 0.4f)
        if (after) Xi.link(c, ox + h * 0.13f, y1, dx - dr - 6f * Ck.d, y1, Ck.AMBER, 1f, t + 0.2f)

        // The global settings card.
        Ck.card(c, gx - h * 0.16f, gy - h * 0.24f, gx + h * 0.16f, gy + h * 0.24f, h * 0.05f, 1f, Ck.TEAL)
        Xi.globe(c, gx, gy - h * 0.11f, h * 0.06f, Ck.TEAL)
        config(c, gx, gy + h * 0.09f, h * 0.11f, own = false, t = t)

        if (after) {
            val pop = 0.92f + 0.08f * sin(t * 2.4f)
            Ck.glow(c, ox, y1, h * 0.12f, Ck.AMBER, 0.35f)
            Ck.card(c, ox - h * 0.13f * pop, y1 - h * 0.13f * pop, ox + h * 0.13f * pop, y1 + h * 0.13f * pop, h * 0.04f, 1f, Ck.AMBER)
            config(c, ox, y1, h * 0.1f, own = true, t = t)
        }
        Xi.disc(c, dx, y1, dr, if (after) Ck.AMBER else Ck.TEAL, 0.8f)
        Xi.disc(c, dx, y2, dr, Ck.TEAL, 0f, 0.8f)
    }
}

/**
 * A swap of two buttons: ✕ / ○ or R2 / R1 are pressed in turn. Off, each one reaches the game as itself;
 * on, each one arrives as the other.
 */
internal class SwapPairDrawer(private val shoulders: Boolean) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val cycle = 2.8f
        val p = Ck.frac(t / cycle) * cycle
        val pa = Ck.window(p, 0.35f, 1.05f, 0.1f)
        val pb = Ck.window(p, 1.75f, 2.45f, 0.1f)
        val inX = w * 0.19f
        val outX = w * 0.81f
        val ys = floatArrayOfCache
        ys[0] = h * 0.3f
        ys[1] = h * 0.72f
        val r = h * 0.11f
        val sw = h * 0.34f
        val sh = h * 0.14f
        val inEdge = inX + (if (shoulders) sw / 2f else r) + 10f * Ck.d
        val outEdge = outX - h * 0.16f - 4f * Ck.d
        val ta = if (after) 1 else 0
        val tb = if (after) 0 else 1
        Xi.link(c, inEdge, ys[0], outEdge, ys[ta], slotColor(ta, after), pa, t)
        Xi.link(c, inEdge, ys[1], outEdge, ys[tb], slotColor(tb, after), pb, t)
        if (after) Xi.swapBadge(c, (inEdge + outEdge) / 2f, (ys[0] + ys[1]) / 2f, h * 0.065f)

        // The two inputs, pressed in turn.
        if (shoulders) {
            Ck.shoulder(c, inX - sw / 2f, ys[0] - sh / 2f, inX + sw / 2f, ys[0] + sh / 2f, "R2", 1f, pa)
            Ck.shoulder(c, inX - sw / 2f, ys[1] - sh / 2f, inX + sw / 2f, ys[1] + sh / 2f, "R1", 1f, pb)
        } else {
            Ck.faceButton(c, inX, ys[0], r, Ck.CROSS, 1f, pa)
            Ck.faceButton(c, inX, ys[1], r, Ck.CIR, 1f, pb)
        }
        val onA = p < 1.4f
        val fy = if (onA) ys[0] else ys[1]
        val press = if (onA) pa else pb
        // On a shoulder button the finger presses its far end, so the button name stays readable.
        val fingerX = if (shoulders) inX + sw * 0.36f else inX + h * 0.02f
        Ck.finger(c, fingerX, fy + h * 0.03f - (1f - press) * h * 0.05f, h * 0.065f, press)

        // What the game receives.
        Ck.card(c, outX - h * 0.16f, h * 0.1f, outX + h * 0.16f, h * 0.92f, h * 0.06f, 1f, Ck.WHITE)
        Ck.icon(c, Ck.ICON_PLAY, outX, h * 0.51f, h * 0.035f, Ck.MUTED)
        for (slot in 0..1) {
            val lit = (if (slot == ta) pa else 0f) + (if (slot == tb) pb else 0f)
            val y = ys[slot]
            if (shoulders) {
                val k = 0.8f
                Ck.shoulder(c, outX - sw * 0.4f * k, y - sh * 0.5f * k, outX + sw * 0.4f * k, y + sh * 0.5f * k, if (slot == 0) "R2" else "R1", 0.5f + 0.5f * lit, lit)
            } else {
                val kind = if (slot == 0) Ck.CROSS else Ck.CIR
                Ck.glow(c, outX, y, h * 0.06f, Ck.GLYPH[kind], lit)
                Ck.glyph(c, kind, outX, y, h * 0.06f * (1f + 0.2f * lit), Ck.GLYPH[kind], 0.3f + 0.7f * lit)
            }
        }
    }

    private fun slotColor(slot: Int, after: Boolean): Int = when {
        !shoulders -> Ck.GLYPH[if (slot == 0) Ck.CROSS else Ck.CIR]
        after -> Ck.AMBER
        else -> Ck.TEAL
    }

    private val floatArrayOfCache = FloatArray(2)
}

/** Swap sticks: the left stick circles, the right one sways; their jobs (move / camera) trade places. */
internal val swapSticksDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val inX = w * 0.17f
    val ya = h * 0.29f
    val yb = h * 0.72f
    val r = h * 0.15f
    val lkx = cos(t * 1.3f) * 0.7f
    val lky = sin(t * 1.3f) * 0.7f
    val rkx = sin(t * 0.9f) * 0.8f
    val rky = 0.2f * sin(t * 1.8f)
    val outX = w * 0.8f
    val half = h * 0.17f
    // Off: L moves the character (top), R turns the camera (bottom). On: crossed.
    val inEdge = inX + r + 8f * Ck.d
    val outEdge = outX - half - 4f * Ck.d
    Xi.link(c, inEdge, ya, outEdge, if (after) yb else ya, if (after) Ck.AMBER else Ck.TEAL, 0.85f, t)
    Xi.link(c, inEdge, yb, outEdge, if (after) ya else yb, if (after) Ck.TEAL else Ck.AMBER, 0.85f, t + 0.5f)
    if (after) Xi.swapBadge(c, (inEdge + outEdge) / 2f, (ya + yb) / 2f, h * 0.065f)
    Xi.thumbStick(c, inX, ya, r, lkx, lky, physical = true, name = "L", active = 0.7f)
    Xi.thumbStick(c, inX, yb, r, rkx, rky, physical = true, name = "R", active = 0.7f)
    // Movement field (orb) and camera field (reticle).
    Xi.field(c, outX, ya, half)
    Xi.field(c, outX, yb, half)
    Ck.icon(c, Ck.ICON_STEPS, outX - half * 0.68f, ya - half * 0.68f, h * 0.025f, Ck.alpha(Ck.TEAL, 0.8f))
    val mx = if (after) rkx else lkx
    val my = if (after) rky else lky
    val cx = if (after) lkx else rkx
    val cy = if (after) lky else rky
    Xi.marker(c, outX + mx * half * 0.8f, ya + my * half * 0.8f, h * 0.06f, aim = false, color = Ck.TEAL)
    Xi.marker(c, outX + cx * half * 0.8f, yb + cy * half * 0.8f, h * 0.06f, aim = true, color = Ck.AMBER)
}

/** D-pad drives the left stick: D-pad presses move nothing in a stick-only game, or tilt the left stick fully. */
internal val dpadAsStickDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val seg = 0.8f
    val p = Ck.frac(t / (seg * 4f)) * seg * 4f
    val dir = (p / seg).toInt() % 4
    val local = p - dir * seg
    val press = Ck.window(local, 0.08f, 0.68f, 0.1f)
    val dx = w * 0.22f
    val dy = h * 0.52f
    val s = h * 0.24f
    Ck.dpad(c, dx, dy, s, 1f, dir, press)
    val rad = Math.toRadians((dir * 90 - 90).toDouble()).toFloat()
    Ck.finger(c, dx + cos(rad) * s * 0.64f, dy + sin(rad) * s * 0.64f, h * 0.06f, press)
    val fx = w * 0.71f
    val half = h * 0.37f
    Ck.arrow(c, dx + s + 12f * Ck.d, dy, fx - half - 8f * Ck.d, dy, 0x66FFFFFF, 2f * Ck.d)
    Xi.field(c, fx, dy, half)
    Ck.tag(c, "L", fx - half + h * 0.07f, dy - half + h * 0.07f, h * 0.05f, if (after) Ck.AMBER else Ck.MUTED)
    if (after) {
        val ex = fx + cos(rad) * press * half * 0.8f
        val ey = dy + sin(rad) * press * half * 0.8f
        if (press > 0.1f) Ck.arrow(c, fx, dy, ex, ey, Ck.alpha(Ck.AMBER, 0.6f * press), 3f * Ck.d)
        Xi.marker(c, ex, ey, h * 0.075f, aim = false, color = Ck.AMBER)
    } else {
        Xi.marker(c, fx, dy, h * 0.075f, aim = false, color = Ck.MUTED)
        if (press > 0.1f) Ck.ban(c, fx + half * 0.6f, dy - half * 0.6f, h * 0.055f, Ck.RED, press)
    }
}

/**
 * Turbo: ✕ is held for three seconds. Without turbo the game sees one long press; with it, a train of presses
 * at [rateBefore] / [rateAfter] per second (0 = no turbo). The strip on the right is the last 1.6 s.
 */
internal class TurboDrawer(private val rateBefore: Int, private val rateAfter: Int) : PreviewDrawer {
    private val cycle = 4.2f
    private val holdFrom = 0.4f
    private val holdTo = 3.4f

    private fun on(time: Float, rate: Int): Boolean {
        val pc = Ck.frac(time / cycle) * cycle
        if (pc < holdFrom || pc > holdTo) return false
        return rate == 0 || Ck.frac((pc - holdFrom) * rate) < 0.5f
    }

    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        val rate = if (after) rateAfter else rateBefore
        val color = if (after) Ck.AMBER else Ck.TEAL
        val p = Ck.frac(t / cycle) * cycle
        val contact = Ck.window(p, holdFrom, holdTo, 0.06f)
        val bx = w * 0.15f
        val by = h * 0.5f
        val br = h * 0.12f
        Ck.faceButton(c, bx, by, br, Ck.CROSS, 1f, if (on(t, rate)) 1f else 0f)
        Ck.finger(c, bx + br * 0.1f, by + br * 0.15f - (1f - contact) * br * 0.4f, br * 0.72f, contact)

        val l = w * 0.32f
        val r = w * 0.96f
        val top = h * 0.24f
        val bot = h * 0.76f
        Ck.card(c, l, top, r, bot, h * 0.05f)
        val sl = l + h * 0.12f
        val ir = r - h * 0.05f
        val baseY = bot - h * 0.1f
        val topY = top + h * 0.12f
        Ck.glyph(c, Ck.CROSS, l + h * 0.06f, (baseY + topY) / 2f, h * 0.03f, Ck.GLYPH[Ck.CROSS], 0.9f)
        Ck.stroke.color = 0x44FFFFFF
        Ck.stroke.strokeWidth = 1.2f * Ck.d
        c.drawLine(sl, baseY, ir, baseY, Ck.stroke)
        val span = 1.6f
        val from = t - span
        val k0 = floor(from / cycle).toInt()
        val k1 = floor(t / cycle).toInt()
        Ck.fill.color = color
        for (k in k0..k1) {
            val hs = k * cycle + holdFrom
            val he = k * cycle + holdTo
            if (rate == 0) {
                bar(c, max(hs, from), min(he, t), t, span, sl, ir, topY, baseY)
            } else {
                val n = ceil((holdTo - holdFrom) * rate).toInt()
                for (i in 0 until n) {
                    val ps = hs + i / rate.toFloat()
                    val pe = min(ps + 0.5f / rate, he)
                    if (pe < from || ps > t) continue
                    bar(c, max(ps, from), min(pe, t), t, span, sl, ir, topY, baseY)
                }
            }
        }
        // Now.
        Ck.stroke.pathEffect = Ck.dashed()
        Ck.stroke.color = 0x66FFFFFF
        c.drawLine(ir, topY - h * 0.04f, ir, baseY + h * 0.03f, Ck.stroke)
        Ck.stroke.pathEffect = null
    }

    private fun bar(c: Canvas, a: Float, b: Float, t: Float, span: Float, sl: Float, ir: Float, top: Float, base: Float) {
        if (b <= a) return
        val x1 = ir - (t - a) / span * (ir - sl)
        val x2 = ir - (t - b) / span * (ir - sl)
        Ck.rect.set(x1, top, max(x2, x1 + 1.5f * Ck.d), base)
        val rad = min(2.5f * Ck.d, (x2 - x1) / 2f)
        c.drawRoundRect(Ck.rect, rad, rad, Ck.fill)
    }
}

/** Digital triggers: a light squeeze of R2 past the dead zone reaches the game as is, or as a full press. */
internal val digitalTriggerDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val dead = 0.15f
    val travel = 0.3f + 0.27f * sin(t * 1.4f)
    Xi.trigger(c, w * 0.17f, h * 0.24f, h * 0.5f, travel, "R2")
    Xi.gauge(c, w * 0.37f, h * 0.14f, h * 0.8f, h * 0.075f, travel, dead, Ck.TEAL)
    Ck.arrow(c, w * 0.44f, h * 0.47f, w * 0.56f, h * 0.47f, 0x66FFFFFF, 2f * Ck.d)
    val out = when {
        travel <= dead -> 0f
        after -> 1f
        else -> (travel - dead) / (1f - dead)
    }
    val color = if (after) Ck.AMBER else Ck.TEAL
    val gx = w * 0.66f
    val top = h * 0.14f
    val bottom = h * 0.8f
    Xi.gauge(c, gx, top, bottom, h * 0.1f, out, 0f, color)
    Ck.stroke.pathEffect = Ck.dashed()
    Ck.stroke.color = 0x88FFFFFF.toInt()
    Ck.stroke.strokeWidth = 1.4f * Ck.d
    c.drawLine(gx - h * 0.09f, top + h * 0.02f, gx + h * 0.09f, top + h * 0.02f, Ck.stroke)
    Ck.stroke.pathEffect = null
    val level = bottom - (bottom - top) * out
    Ck.tag(c, Xi.PCT[(out * 100f).roundToInt().coerceIn(0, 100)], gx + h * 0.25f, level.coerceIn(top + h * 0.05f, bottom - h * 0.05f), h * 0.06f, color)
}
