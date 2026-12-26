// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.Paint
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.common.helppreview.EmuKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.EmuKit.BLUE
import com.sbro.emucorev.ui.common.helppreview.EmuKit.CORAL
import com.sbro.emucorev.ui.common.helppreview.EmuKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.EmuKit.INK
import com.sbro.emucorev.ui.common.helppreview.EmuKit.MUTED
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
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

/** One of the four PS2 processors a recompiler can be switched for, and how slow its interpreter feels. */
internal enum class RecUnit(val tag: String, val slow: Float, val color: Int) {
    /** The PSP's main processor. */
    CPU("CPU", 0.24f, TEAL),
    EE("EE", 0.22f, TEAL),
    IOP("IOP", 0.6f, GREEN),
    VU0("VU0", 0.5f, AMBER),
    VU1("VU1", 0.34f, BLUE)
}

/**
 * Recompiler off/on: with the interpreter the game crawls in slow motion and the speed dial sits low;
 * with the recompiler it runs at full speed. A chip tagged with the processor sits beside the dial.
 */
internal fun recompilerPreview(unit: RecUnit, centered: Boolean = false) = CustomPreview(
    drawer = { c, w, h, t, after, scene, _ ->
        val u = h / 100f
        // Interpreted code is slow and a little uneven; recompiled code runs at the game's own pace.
        val st = if (after) t else t * unit.slow + 0.05f * sin(t * 5.3f)
        scene.draw(c, w, h, st, SceneOptions())
        val speed = if (after) 1f else unit.slow + 0.03f * sin(t * 7.1f)
        val cx = if (centered) w / 2f else sideX(w, after)
        val cy = if (centered) h * 0.2f else h * 0.32f
        EmuKit.card(c, cx - u * 29f, cy - u * 11f, cx + u * 29f, cy + u * 11f, u)
        EmuKit.chip(c, cx - u * 18f, cy, u * 11f, unit.color, unit.tag, u)
        val gx = cx + u * 4f
        EmuKit.gauge(c, gx, cy + u * 4f, u * 9f, speed, if (after) GREEN else AMBER, u)
        val pct = (speed * 100f).roundToInt()
        EmuKit.label(c, EmuKit.num(pct), cx + u * 20f, cy - u * 1.5f, u * 8f, if (after) GREEN else AMBER)
        EmuKit.label(c, "%", cx + u * 20f, cy + u * 6f, u * 5f, alpha(INK, 0.7f))
    },
    usesScene = true,
    layout = if (centered) PreviewLayout.SideBySide else PreviewLayout.Split,
    labels = R.string.help_preview_off to R.string.help_preview_on
)

// ---------------------------------------------------------------------------------------------------
// Rounding: a small number line shows the mode (chop toward zero vs nearest), the picture shows the cost.
// ---------------------------------------------------------------------------------------------------

private val ROUND_VALUES = floatArrayOf(2.7f, 1.6f, 0.8f)
private val ROUND_TEXT = arrayOf("2.7", "1.6", "0.8")

/** A number line card: a value slides to the integer it rounds to, toward zero ([nearest] false) or to the closest. */
private fun numberLine(c: Canvas, cx: Float, cy: Float, width: Float, u: Float, t: Float, nearest: Boolean) {
    val hgt = u * 17f
    EmuKit.card(c, cx - width / 2f, cy - hgt / 2f, cx + width / 2f, cy + hgt / 2f, u)
    val l = cx - width * 0.38f
    val r = cx + width * 0.38f
    val ly = cy + u * 3.5f
    fun xOf(v: Float) = l + (r - l) * v / 3f
    stroke.color = 0x55FFFFFF
    stroke.strokeWidth = u * 0.5f
    c.drawLine(l - u * 2f, ly, r + u * 2f, ly, stroke)
    val period = 2.4f
    val idx = floor(t / period).toInt().mod(ROUND_VALUES.size)
    val p = frac(t / period)
    val v = ROUND_VALUES[idx]
    val target = if (nearest) floor(v + 0.5f) else floor(v)
    val color = if (nearest) GREEN else AMBER
    val arrive = ease((p - 0.3f) / 0.35f)
    for (i in 0..3) {
        val x = xOf(i.toFloat())
        val hit = i.toFloat() == target && arrive > 0.95f
        stroke.color = if (hit) color else 0x88FFFFFF.toInt()
        stroke.strokeWidth = u * (if (hit) 0.9f else 0.5f)
        c.drawLine(x, ly - u * 1.6f, x, ly + u * 1.6f, stroke)
        EmuKit.label(c, EmuKit.num(i), x, ly + u * 5f, u * 4.6f, if (hit) color else MUTED)
    }
    val fade = min(1f, min(p / 0.08f, (1f - p) / 0.08f))
    val x = xOf(v) + (xOf(target) - xOf(v)) * arrive
    // The value's label, and an arrow toward where it lands.
    EmuKit.label(c, ROUND_TEXT[idx], xOf(v), cy - u * 4.5f, u * 4.6f, alpha(INK, fade))
    if (arrive in 0.01f..0.99f) {
        stroke.color = alpha(color, 0.6f * fade)
        stroke.strokeWidth = u * 0.6f
        c.drawLine(xOf(v), ly, x, ly, stroke)
    }
    EmuKit.glow(c, x, ly, u * 1.5f, alpha(color, fade))
}

/**
 * EE/FPU rounding: a row of pendulums swinging as one smooth travelling wave, the physics the FPU computes.
 * With the wrong rounding each swing moves in chopped steps and the pendulums drift out of the wave; with
 * the right mode the wave is clean.
 */
internal val eeRoundPreview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    val u = h / 100f
    EmuKit.backdrop(c, w, h)
    val n = 13
    val barY = h * 0.2f
    val l = w * 0.07f
    val r = w * 0.93f
    val len = h * 0.42f
    stroke.color = 0x66FFFFFF
    stroke.strokeWidth = u * 0.9f
    c.drawLine(l - u * 2f, barY, r + u * 2f, barY, stroke)
    val tau = 2f * PI.toFloat()
    for (i in 0 until n) {
        val px = l + (r - l) * i / (n - 1)
        var phase = tau * 0.45f * t - i * 0.42f
        if (!after) {
            // Accumulated error pushes each pendulum off the wave by its own amount, slowly coming and going.
            phase += (hash(i) - 0.5f) * 2.6f * (0.6f + 0.4f * sin(t * 0.7f + i))
        }
        var a = 0.5f * cos(phase)
        if (!after) {
            // Chopping toward zero: the angle only takes coarse steps.
            val step = 0.14f
            a = (if (a >= 0f) floor(a / step) else -floor(-a / step)) * step
        }
        val bx = px + sin(a) * len
        val by = barY + cos(a) * len
        stroke.color = 0x55FFFFFF
        stroke.strokeWidth = u * 0.4f
        c.drawLine(px, barY, bx, by, stroke)
        fill.color = 0xFFFFFFFF.toInt()
        c.drawCircle(px, barY, u * 0.8f, fill)
        val color = EmuKit.mix(TEAL, BLUE, i / (n - 1f))
        EmuKit.glow(c, bx, by, u * 2.3f, if (after) color else EmuKit.mix(color, AMBER, 0.55f))
    }
    numberLine(c, sideX(w, after), h * 0.86f, w * 0.4f, u, t, nearest = after)
})

/**
 * VU0 rounding: three thrown shots, the kind of gameplay vector math VU0 does. With the wrong rounding they
 * miss their rings; with the right mode each lands dead centre and the ring lights up.
 */
internal val vu0RoundPreview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    val u = h / 100f
    EmuKit.backdrop(c, w, h)
    val ground = h * 0.7f
    stroke.color = 0x33FFFFFF
    stroke.strokeWidth = u * 0.5f
    c.drawLine(0f, ground, w, ground, stroke)
    val period = 1.9f
    for (k in 0 until 3) {
        val cx = w * (0.18f + 0.32f * k)
        val sx = cx - w * 0.11f
        val tx = cx + w * 0.11f
        val apex = h * (0.3f + 0.06f * k)
        val tt = t + k * 0.55f
        val shot = floor(tt / period).toInt()
        val p = frac(tt / period)
        val miss = if (after) 0f else (if (hash(shot * 3 + k) > 0.5f) 1f else -1f) * w * (0.03f + 0.035f * hash(shot + k * 7))
        val ex = tx + miss
        // Ideal path, faint and dashed.
        stroke.color = 0x40FFFFFF
        stroke.strokeWidth = u * 0.6f
        var s = 0f
        while (s < 1f) {
            val x = sx + (tx - sx) * s
            val y = ground - 4f * apex * s * (1f - s)
            c.drawPoint(x, y, stroke)
            s += 0.06f
        }
        // Target ring on the ground.
        val landed = p > 0.62f
        val hit = landed && abs(miss) < u
        val ringColor = if (hit) GREEN else 0x99FFFFFF.toInt()
        stroke.color = ringColor
        stroke.strokeWidth = u * 0.7f
        rect.set(tx - w * 0.028f, ground - u * 1.6f, tx + w * 0.028f, ground + u * 1.6f)
        c.drawOval(rect, stroke)
        if (hit) {
            val burst = (p - 0.62f) / 0.38f
            stroke.color = alpha(GREEN, 1f - burst)
            rect.set(tx - w * (0.028f + 0.05f * burst), ground - u * (1.6f + 3f * burst), tx + w * (0.028f + 0.05f * burst), ground + u * (1.6f + 3f * burst))
            c.drawOval(rect, stroke)
        }
        // The shot, with a short trail.
        val q = min(p / 0.62f, 1f)
        for (j in 5 downTo 0) {
            val qq = q - j * 0.035f
            if (qq < 0f) continue
            val x = sx + (ex - sx) * qq
            val y = ground - 4f * apex * qq * (1f - qq)
            val a = 1f - j / 6f
            if (j == 0) EmuKit.glow(c, x, y - u * 1.2f, u * 1.8f, if (after) TEAL else AMBER)
            else {
                fill.color = alpha(if (after) TEAL else AMBER, a * 0.4f)
                c.drawCircle(x, y - u * 1.2f, u * 1.8f * a, fill)
            }
        }
        if (landed && !hit) {
            val burst = (p - 0.62f) / 0.38f
            fill.color = alpha(CORAL, 0.8f * (1f - burst))
            c.drawCircle(ex, ground - u * 0.5f, u * (1.5f + 3f * burst), fill)
        }
        // Launcher pad.
        rect.set(sx - u * 2.5f, ground - u * 0.8f, sx + u * 2.5f, ground + u * 0.8f)
        fill.color = 0xFF2A3A52.toInt()
        c.drawRoundRect(rect, u, u, fill)
    }
    numberLine(c, sideX(w, after), h * 0.86f, w * 0.4f, u, t, nearest = after)
})

/** VU1 rounding: the low-poly model's vertices snap to a coarse grid and its faces part at the seams, or stay true. */
internal val vu1RoundPreview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    val u = h / 100f
    EmuKit.backdrop(c, w, h)
    Rock.draw(c, w * 0.5f, h * 0.42f, h * 0.26f, t, spikes = false, snap = !after, u = u)
    numberLine(c, sideX(w, after), h * 0.86f, w * 0.4f, u, t, nearest = after)
})

// ---------------------------------------------------------------------------------------------------
// Clamping: values that overflow fly off to infinity unless they are clamped to the largest real number.
// ---------------------------------------------------------------------------------------------------

/**
 * EE/FPU clamping: a row of live values under a ceiling. Without a strong enough clamp a value overflows
 * and shoots through the ceiling to ∞; with it the bar stops at the ceiling with a green flash.
 */
internal val eeClampPreview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    val u = h / 100f
    EmuKit.backdrop(c, w, h)
    val base = h * 0.88f
    val ceil = h * 0.32f
    val n = 11
    val l = w * 0.06f
    val r = w * 0.94f
    val bw = (r - l) / n * 0.62f
    // The ceiling: the largest value a float can hold.
    stroke.color = 0x88FFFFFF.toInt()
    stroke.strokeWidth = u * 0.6f
    var x = l - u * 2f
    while (x < r + u * 2f) {
        c.drawLine(x, ceil, min(x + u * 2.4f, r + u * 2f), ceil, stroke)
        x += u * 4.2f
    }
    for (i in 0 until n) {
        val cx = l + (r - l) * (i + 0.5f) / n
        var v = 0.25f + 0.5f * (0.5f + 0.5f * sin(t * (0.9f + 0.4f * hash(i)) + i * 1.3f))
        // Every third bar has a burst that would overflow.
        val burstPhase = frac(t * 0.42f + hash(i + 20))
        val bursting = i % 3 == 1 && burstPhase < 0.3f
        if (bursting) v += 1.6f * sin(burstPhase / 0.3f * PI.toFloat())
        val top = base - (base - ceil) * v
        if (v > 1f) {
            if (after) {
                EmuKit.block(c, cx - bw / 2f, ceil, cx + bw / 2f, base, TEAL, u)
                val flash = ((v - 1f) / 0.6f).coerceIn(0f, 1f)
                EmuKit.glow(c, cx, ceil, u * 1.8f, alpha(GREEN, flash))
                stroke.color = alpha(GREEN, flash)
                stroke.strokeWidth = u * 1.2f
                c.drawLine(cx - bw * 0.8f, ceil, cx + bw * 0.8f, ceil, stroke)
            } else {
                // Overflowed: the bar goes off the top of the picture and the value reads as infinity.
                val flicker = if (floor(t * 18f).toInt() % 3 == 0) 0.55f else 1f
                EmuKit.block(c, cx - bw / 2f, -u * 4f, cx + bw / 2f, base, alpha(CORAL, flicker), u)
                EmuKit.readout(c, cx, ceil + u * 9f, "∞", null, CORAL, u, 8f)
            }
        } else {
            EmuKit.block(c, cx - bw / 2f, top, cx + bw / 2f, base, if (v > 0.85f) AMBER else TEAL, u)
        }
    }
})

/**
 * VU0 clamping: vectors fanning out inside the limit ring. Unclamped, an overflowing vector shoots far past
 * the ring; clamped, it stops exactly on the ring with a green spark.
 */
internal val vu0ClampPreview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    val u = h / 100f
    EmuKit.backdrop(c, w, h)
    val cx = w * 0.5f
    val cy = h * 0.54f
    val ring = h * 0.3f
    stroke.color = 0x55FFFFFF
    stroke.strokeWidth = u * 0.7f
    c.drawCircle(cx, cy, ring, stroke)
    stroke.color = 0x18FFFFFF
    stroke.strokeWidth = u * 3f
    c.drawCircle(cx, cy, ring, stroke)
    val n = 14
    for (i in 0 until n) {
        val a = i * 2f * PI.toFloat() / n + t * 0.25f
        var len = ring * (0.45f + 0.4f * (0.5f + 0.5f * sin(t * (1.1f + 0.5f * hash(i)) + i)))
        val phase = frac(t * 0.35f + hash(i + 40))
        val bursting = i % 4 == 1 && phase < 0.32f
        if (bursting) len += ring * 2.6f * sin(phase / 0.32f * PI.toFloat())
        val over = len > ring
        val shown = if (after) min(len, ring) else len
        val color = when {
            over && !after -> CORAL
            over -> GREEN
            else -> EmuKit.mix(TEAL, 0xFF4E9DFF.toInt(), hash(i))
        }
        val ex = cx + cos(a) * shown
        val ey = cy + sin(a) * shown
        stroke.color = color
        stroke.strokeWidth = u * 0.9f
        c.drawLine(cx, cy, ex, ey, stroke)
        // Arrow head.
        val hx = cos(a)
        val hy = sin(a)
        path.reset()
        path.moveTo(ex + hx * u * 2.2f, ey + hy * u * 2.2f)
        path.lineTo(ex - hy * u * 1.5f, ey + hx * u * 1.5f)
        path.lineTo(ex + hy * u * 1.5f, ey - hx * u * 1.5f)
        path.close()
        fill.style = Paint.Style.FILL
        fill.color = color
        c.drawPath(path, fill)
        if (over && after) EmuKit.glow(c, ex, ey, u * 1.4f, GREEN)
    }
    EmuKit.glow(c, cx, cy, u * 2.2f, INK)
})

/** VU1 clamping: the classic broken-geometry glitch, triangles spiking off to infinity, or a clean model. */
internal val vu1ClampPreview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    val u = h / 100f
    EmuKit.backdrop(c, w, h)
    Rock.draw(c, w * 0.5f, h * 0.5f, h * 0.28f, t, spikes = !after, snap = false, u = u)
    val x = sideX(w, after)
    if (after) EmuKit.badge(c, x, h * 0.86f, u * 5f, ok = true, u = u)
    else EmuKit.readout(c, x, h * 0.86f, "∞", null, CORAL, u, 9f)
})

/**
 * GameDB fixes: without them a game that needs special clamp and round modes shows spiky, cracked models;
 * with them the database (a stack of discs) supplies the right modes and the model is clean.
 */
internal val gameFixesPreview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    val u = h / 100f
    EmuKit.backdrop(c, w, h)
    Rock.draw(c, w * 0.5f, h * 0.48f, h * 0.27f, t, spikes = !after, snap = !after, u = u)
    val x = sideX(w, after)
    val y = h * 0.86f
    // Database glyph: three stacked cylinders.
    val dw = u * 7f
    val color = if (after) TEAL else MUTED
    for (k in 2 downTo 0) {
        val cy = y - u * 3.2f + k * u * 3.2f
        rect.set(x - u * 9f - dw, cy - u * 1.4f, x - u * 9f + dw, cy + u * 1.4f)
        fill.style = Paint.Style.FILL
        fill.color = EmuKit.SURFACE_HI
        c.drawRoundRect(rect, u * 1.4f, u * 1.4f, fill)
        stroke.color = color
        stroke.strokeWidth = u * 0.5f
        c.drawRoundRect(rect, u * 1.4f, u * 1.4f, stroke)
    }
    EmuKit.badge(c, x + u * 6f, y, u * 4.5f, ok = after, u = u)
})

/**
 * A flat-shaded low-poly rock (a once-subdivided icosahedron with a little radius noise), rotating under a
 * key light. It can show overflow spikes and rounding wobble, the two ways bad vector math breaks models.
 */
private object Rock {
    private val base: FloatArray
    private val faces: IntArray
    private val n: Int

    init {
        val phi = (1f + sqrt(5f)) / 2f
        val v = ArrayList<FloatArray>()
        fun add(x: Float, y: Float, z: Float): Int {
            val l = sqrt(x * x + y * y + z * z)
            v.add(floatArrayOf(x / l, y / l, z / l))
            return v.size - 1
        }
        add(-1f, phi, 0f); add(1f, phi, 0f); add(-1f, -phi, 0f); add(1f, -phi, 0f)
        add(0f, -1f, phi); add(0f, 1f, phi); add(0f, -1f, -phi); add(0f, 1f, -phi)
        add(phi, 0f, -1f); add(phi, 0f, 1f); add(-phi, 0f, -1f); add(-phi, 0f, 1f)
        val ico = intArrayOf(
            0, 11, 5, 0, 5, 1, 0, 1, 7, 0, 7, 10, 0, 10, 11,
            1, 5, 9, 5, 11, 4, 11, 10, 2, 10, 7, 6, 7, 1, 8,
            3, 9, 4, 3, 4, 2, 3, 2, 6, 3, 6, 8, 3, 8, 9,
            4, 9, 5, 2, 4, 11, 6, 2, 10, 8, 6, 7, 9, 8, 1
        )
        val mids = HashMap<Int, Int>()
        fun mid(a: Int, b: Int): Int {
            val key = min(a, b) * 1000 + max(a, b)
            return mids.getOrPut(key) {
                val p = v[a]
                val q = v[b]
                add((p[0] + q[0]) / 2f, (p[1] + q[1]) / 2f, (p[2] + q[2]) / 2f)
            }
        }
        val out = ArrayList<Int>()
        var i = 0
        while (i < ico.size) {
            val a = ico[i]
            val b = ico[i + 1]
            val c = ico[i + 2]
            val ab = mid(a, b)
            val bc = mid(b, c)
            val ca = mid(c, a)
            out.addAll(listOf(a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca))
            i += 3
        }
        n = v.size
        base = FloatArray(n * 3)
        for (k in 0 until n) {
            val r = 1f + 0.09f * (hash(k * 5 + 3) - 0.5f)
            base[k * 3] = v[k][0] * r
            base[k * 3 + 1] = v[k][1] * r * 0.92f
            base[k * 3 + 2] = v[k][2] * r
        }
        // Wind every face outward, so back faces can be culled.
        faces = out.toIntArray()
        var f = 0
        while (f < faces.size) {
            val a = faces[f] * 3
            val b = faces[f + 1] * 3
            val c = faces[f + 2] * 3
            val ux = base[b] - base[a]; val uy = base[b + 1] - base[a + 1]; val uz = base[b + 2] - base[a + 2]
            val wx = base[c] - base[a]; val wy = base[c + 1] - base[a + 1]; val wz = base[c + 2] - base[a + 2]
            val nx = uy * wz - uz * wy
            val ny = uz * wx - ux * wz
            val nz = ux * wy - uy * wx
            if (nx * base[a] + ny * base[a + 1] + nz * base[a + 2] < 0f) {
                val tmp = faces[f + 1]; faces[f + 1] = faces[f + 2]; faces[f + 2] = tmp
            }
            f += 3
        }
    }

    private val wx = FloatArray(n)
    private val wy = FloatArray(n)
    private val wz = FloatArray(n)
    private val sx = FloatArray(n)
    private val sy = FloatArray(n)
    private val spiked = BooleanArray(n)
    private const val CAM = 3.6f
    private const val LX = -0.45f
    private const val LY = 0.62f
    private const val LZ = 0.64f
    private const val DARK = 0xFF13293D.toInt()
    private const val LIGHT = 0xFF8FE6DA.toInt()

    fun draw(c: Canvas, cx: Float, cy: Float, r: Float, t: Float, spikes: Boolean, snap: Boolean, u: Float) {
        // Floor shadow and a soft pool of light under the model.
        fill.style = Paint.Style.FILL
        fill.color = 0x223FD4C2
        rect.set(cx - r * 1.3f, cy + r * 1.08f, cx + r * 1.3f, cy + r * 1.38f)
        c.drawOval(rect, fill)
        fill.color = 0x66000000
        rect.set(cx - r * 0.8f, cy + r * 1.14f, cx + r * 0.8f, cy + r * 1.32f)
        c.drawOval(rect, fill)

        val ay = t * 0.55f
        val ax = 0.38f + 0.12f * sin(t * 0.37f)
        val cA = cos(ay); val sA = sin(ay)
        val cB = cos(ax); val sB = sin(ax)
        val grid = r * 0.11f
        for (i in 0 until n) {
            // Overflowed vertices: shoot far out from the model, in screen space so they stay needle-thin.
            var spike = 0f
            spiked[i] = false
            if (spikes && i % 9 == 4) {
                val p = frac(t * 0.45f + hash(i))
                if (p < 0.35f) {
                    spike = sin(p / 0.35f * PI.toFloat())
                    spiked[i] = spike > 0.08f
                }
            }
            val x = base[i * 3]
            val y = base[i * 3 + 1]
            val z = base[i * 3 + 2]
            val x1 = x * cA + z * sA
            val z1 = -x * sA + z * cA
            val y2 = y * cB - z1 * sB
            val z2 = y * sB + z1 * cB
            wx[i] = x1; wy[i] = y2; wz[i] = z2
            val f = CAM / (CAM - z2)
            var px = cx + x1 * f * r
            var py = cy - y2 * f * r
            if (spiked[i]) {
                val dx = px - cx
                val dy = py - cy
                val d = sqrt(dx * dx + dy * dy).coerceAtLeast(1f)
                px += dx / d * spike * r * 2.6f
                py += dy / d * spike * r * 2.6f
                // Push the 3D point out too, so the spike's faces still face the camera.
                wx[i] *= 1f + spike * 2f; wy[i] *= 1f + spike * 2f
            }
            if (snap) {
                // Too coarse a rounding: every vertex lands on a grid, so the model shivers as it turns.
                px = cx + floor((px - cx) / grid) * grid
                py = cy + floor((py - cy) / grid) * grid
            }
            sx[i] = px; sy[i] = py
        }
        stroke.strokeWidth = max(u * 0.3f, 1f)
        for (pass in 0..1) {
            var f = 0
            var faceIndex = 0
            while (f < faces.size) {
                val a = faces[f]; val b = faces[f + 1]; val cc = faces[f + 2]
                f += 3
                faceIndex++
                val isSpiked = spiked[a] || spiked[b] || spiked[cc]
                if (isSpiked != (pass == 1)) continue
                val ux = wx[b] - wx[a]; val uy = wy[b] - wy[a]; val uz = wz[b] - wz[a]
                val vx = wx[cc] - wx[a]; val vy = wy[cc] - wy[a]; val vz = wz[cc] - wz[a]
                var nx = uy * vz - uz * vy
                var ny = uz * vx - ux * vz
                var nz = ux * vy - uy * vx
                val front = nx * wx[a] + ny * wy[a] + nz * (wz[a] - CAM) < 0f
                if (!front && !isSpiked) continue
                val nl = sqrt(nx * nx + ny * ny + nz * nz).coerceAtLeast(1e-5f)
                nx /= nl; ny /= nl; nz /= nl
                val lambert = max(0f, nx * LX + ny * LY + nz * LZ)
                val shade = 0.18f + 0.82f * lambert
                var ax2 = sx[a]; var ay2 = sy[a]
                var bx2 = sx[b]; var by2 = sy[b]
                var cx2 = sx[cc]; var cy2 = sy[cc]
                if (snap) {
                    // Each face rounds its own way: shrink it a touch and nudge it, so seams open up.
                    val mx = (ax2 + bx2 + cx2) / 3f
                    val my = (ay2 + by2 + cy2) / 3f
                    val k = 0.9f
                    val jx = (hash(faceIndex * 7 + floor(t * 3f).toInt()) - 0.5f) * grid * 0.5f
                    val jy = (hash(faceIndex * 13 + floor(t * 3f).toInt()) - 0.5f) * grid * 0.5f
                    ax2 = mx + (ax2 - mx) * k + jx; ay2 = my + (ay2 - my) * k + jy
                    bx2 = mx + (bx2 - mx) * k + jx; by2 = my + (by2 - my) * k + jy
                    cx2 = mx + (cx2 - mx) * k + jx; cy2 = my + (cy2 - my) * k + jy
                }
                path.reset()
                path.moveTo(ax2, ay2)
                path.lineTo(bx2, by2)
                path.lineTo(cx2, cy2)
                path.close()
                fill.color = if (isSpiked) EmuKit.mix(CORAL, 0xFFFFE3D8.toInt(), shade * 0.7f)
                else EmuKit.mix(DARK, LIGHT, shade)
                c.drawPath(path, fill)
                stroke.color = if (isSpiked) 0x66FFFFFF else 0x22FFFFFF
                c.drawPath(path, stroke)
            }
        }
    }
}
