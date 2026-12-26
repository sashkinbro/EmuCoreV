// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RadialGradient
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * Shared paints, colours and small drawing pieces for the emulation-core previews. Everything is reused
 * between frames; sizes are given in `u`, a hundredth of the picture height.
 */
internal object EmuKit {
    const val TEAL = 0xFF3FD4C2.toInt()
    const val BLUE = 0xFF4E9DFF.toInt()
    const val AMBER = 0xFFFFB648.toInt()
    const val CORAL = 0xFFFF5F57.toInt()
    const val GREEN = 0xFF5FE08E.toInt()
    const val GOLD = 0xFFFFD36B.toInt()
    const val INK = 0xFFEAF0F7.toInt()
    const val MUTED = 0xFF7D8B9D.toInt()
    const val SURFACE = 0xFF152131.toInt()
    const val SURFACE_HI = 0xFF22334A.toInt()
    private const val BG_TOP = 0xFF121D2B.toInt()
    private const val BG_BOTTOM = 0xFF070B11.toInt()

    val fill = TonedPaint(Paint.ANTI_ALIAS_FLAG)
    val stroke = TonedPaint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    val text = TonedPaint(Paint.ANTI_ALIAS_FLAG).apply {
        typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
        fontFeatureSettings = "tnum"
    }
    val path = Path()
    val rect = RectF()
    private var bgShader: Shader? = null
    private var spotShader: Shader? = null
    private var bgKey = 0L

    /** The dark technical backdrop: a deep slate gradient, a soft cool spotlight and a faint dot grid. */
    fun backdrop(c: Canvas, w: Float, h: Float) {
        // The tone is part of the key: the stage is built from different colours in a light theme.
        val key = ((w.toLong() shl 32) or h.toLong()) xor (if (PreviewTone.light) Long.MIN_VALUE else 0L)
        if (bgShader == null || key != bgKey) {
            bgKey = key
            bgShader = if (PreviewTone.light) {
                LinearGradient(0f, 0f, 0f, h, PreviewTone.STAGE_TOP, PreviewTone.STAGE_BOTTOM, Shader.TileMode.CLAMP)
            } else {
                LinearGradient(0f, 0f, 0f, h, BG_TOP, BG_BOTTOM, Shader.TileMode.CLAMP)
            }
            spotShader = RadialGradient(
                w * 0.5f, h * 0.4f, max(w, h) * 0.62f,
                intArrayOf(0x2E3A8FD0, 0x103A8FD0, 0x003A8FD0), floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP
            )
        }
        fill.style = Paint.Style.FILL
        // A shader is drawn with the paint's alpha, so make it opaque first.
        fill.color = 0xFF000000.toInt()
        fill.shader = bgShader
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = spotShader
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = null
        val step = h / 9f
        fill.color = 0x12FFFFFF
        var y = step * 0.5f
        while (y < h) {
            var x = step * 0.5f
            while (x < w) {
                c.drawCircle(x, y, h * 0.004f, fill)
                x += step
            }
            y += step
        }
    }

    fun alpha(color: Int, a: Float): Int =
        ((((color ushr 24) and 0xFF) * a.coerceIn(0f, 1f)).toInt() shl 24) or (color and 0xFFFFFF)

    fun mix(a: Int, b: Int, f: Float): Int = MiniScene.mix(a, b, f)

    fun hash(i: Int): Float = frac(sin(i * 12.9898f + 1.7f) * 43758.547f)

    fun frac(v: Float) = v - floor(v)

    fun ease(x: Float): Float {
        val k = x.coerceIn(0f, 1f)
        return k * k * (3f - 2f * k)
    }

    /** Where per-side readouts go in a split preview, so each side shows its own in its own half. */
    fun sideX(w: Float, after: Boolean) = if (after) w * 0.75f else w * 0.25f

    /** A glowing dot: two soft halos and a solid core. */
    fun glow(c: Canvas, x: Float, y: Float, r: Float, color: Int, strength: Float = 1f) {
        fill.style = Paint.Style.FILL
        fill.color = alpha(color, 0.10f * strength)
        c.drawCircle(x, y, r * 3.2f, fill)
        fill.color = alpha(color, 0.22f * strength)
        c.drawCircle(x, y, r * 1.9f, fill)
        fill.color = color
        c.drawCircle(x, y, r, fill)
    }

    /** A rounded block of work with a soft halo and a lighter top edge. */
    fun block(c: Canvas, l: Float, t: Float, r: Float, b: Float, color: Int, u: Float) {
        if (r - l < 0.5f) return
        val rad = min(min(u * 1.8f, (b - t) * 0.3f), (r - l) / 2f)
        fill.style = Paint.Style.FILL
        val halo = u * 0.9f
        rect.set(l - halo, t - halo, r + halo, b + halo)
        fill.color = alpha(color, 0.16f)
        c.drawRoundRect(rect, rad + halo, rad + halo, fill)
        rect.set(l, t, r, b)
        fill.color = color
        c.drawRoundRect(rect, rad, rad, fill)
        val inset = max(rad * 0.7f, u * 0.6f)
        if (r - l > inset * 2f + u) {
            rect.set(l + inset, t + (b - t) * 0.14f, r - inset, t + (b - t) * 0.26f)
            fill.color = 0x45FFFFFF
            c.drawRoundRect(rect, rad, rad, fill)
        }
    }

    /** A glassy dark card. */
    fun card(c: Canvas, l: Float, t: Float, r: Float, b: Float, u: Float, edge: Int = 0x2AFFFFFF) {
        rect.set(l, t, r, b)
        fill.style = Paint.Style.FILL
        fill.color = 0xD90B121B.toInt()
        c.drawRoundRect(rect, u * 3f, u * 3f, fill)
        stroke.color = edge
        stroke.strokeWidth = u * 0.45f
        c.drawRoundRect(rect, u * 3f, u * 3f, stroke)
    }

    /** Text centred vertically on [cy]. */
    fun label(c: Canvas, s: String, x: Float, cy: Float, size: Float, color: Int, align: Paint.Align = Paint.Align.CENTER) {
        text.textSize = size
        text.color = color
        text.textAlign = align
        c.drawText(s, x, cy - (text.ascent() + text.descent()) / 2f, text)
    }

    /** A value with a smaller unit after it, in a dark rounded pill centred on (cx, cy). */
    fun readout(c: Canvas, cx: Float, cy: Float, value: String, unit: String?, color: Int, u: Float, size: Float = 9f) {
        text.textAlign = Paint.Align.LEFT
        text.textSize = u * size
        val vw = text.measureText(value)
        val unitSize = u * size * 0.58f
        text.textSize = unitSize
        val uw = if (unit != null) text.measureText(unit) + u * 1.4f else 0f
        val tw = vw + uw
        val ph = u * size * 1.45f
        val pw = tw + ph * 0.9f
        rect.set(cx - pw / 2f, cy - ph / 2f, cx + pw / 2f, cy + ph / 2f)
        fill.style = Paint.Style.FILL
        fill.color = 0xD90B121B.toInt()
        c.drawRoundRect(rect, ph / 2f, ph / 2f, fill)
        stroke.color = alpha(color, 0.6f)
        stroke.strokeWidth = u * 0.5f
        c.drawRoundRect(rect, ph / 2f, ph / 2f, stroke)
        text.textSize = u * size
        text.color = color
        val base = cy - (text.ascent() + text.descent()) / 2f
        val x0 = cx - tw / 2f
        c.drawText(value, x0, base, text)
        if (unit != null) {
            text.textSize = unitSize
            text.color = alpha(INK, 0.72f)
            c.drawText(unit, x0 + vw + u * 1.4f, base, text)
        }
        text.textAlign = Paint.Align.CENTER
    }

    /** A processor glyph: a rounded die with pins on every side and a short tag (EE, VU1, 1, 2…). */
    fun chip(c: Canvas, cx: Float, cy: Float, s: Float, color: Int, tag: String?, u: Float, lit: Float = 1f) {
        val half = s / 2f
        stroke.strokeWidth = max(u * 0.5f, s * 0.06f)
        stroke.color = alpha(color, 0.35f + 0.4f * lit)
        for (i in 0 until 3) {
            val o = -half * 0.5f + i * half * 0.5f
            c.drawLine(cx + o, cy - half - s * 0.16f, cx + o, cy - half, stroke)
            c.drawLine(cx + o, cy + half, cx + o, cy + half + s * 0.16f, stroke)
            c.drawLine(cx - half - s * 0.16f, cy + o, cx - half, cy + o, stroke)
            c.drawLine(cx + half, cy + o, cx + half + s * 0.16f, cy + o, stroke)
        }
        rect.set(cx - half, cy - half, cx + half, cy + half)
        fill.style = Paint.Style.FILL
        fill.color = SURFACE_HI
        c.drawRoundRect(rect, s * 0.18f, s * 0.18f, fill)
        stroke.color = alpha(color, 0.45f + 0.55f * lit)
        c.drawRoundRect(rect, s * 0.18f, s * 0.18f, stroke)
        if (tag != null) {
            val size = if (tag.length > 2) s * 0.3f else s * 0.4f
            label(c, tag, cx, cy, size, alpha(color, 0.5f + 0.5f * lit))
        }
    }

    /** A half-circle dial from 0 to 1 with a needle. */
    fun gauge(c: Canvas, cx: Float, cy: Float, r: Float, v: Float, color: Int, u: Float) {
        rect.set(cx - r, cy - r, cx + r, cy + r)
        stroke.strokeWidth = r * 0.2f
        stroke.color = 0x30FFFFFF
        c.drawArc(rect, 180f, 180f, false, stroke)
        stroke.color = color
        c.drawArc(rect, 180f, 180f * v.coerceIn(0.01f, 1f), false, stroke)
        val a = (180f + 180f * v.coerceIn(0f, 1f)) * (PI.toFloat() / 180f)
        stroke.color = INK
        stroke.strokeWidth = max(u * 0.6f, r * 0.08f)
        c.drawLine(cx, cy, cx + cos(a) * r * 0.78f, cy + sin(a) * r * 0.78f, stroke)
        fill.style = Paint.Style.FILL
        fill.color = INK
        c.drawCircle(cx, cy, r * 0.12f, fill)
    }

    /** A round badge with a check mark (or a cross when [ok] is false). */
    fun badge(c: Canvas, cx: Float, cy: Float, r: Float, ok: Boolean, u: Float) {
        val color = if (ok) GREEN else CORAL
        glow(c, cx, cy, r, alpha(color, 0.25f), 0.8f)
        fill.color = 0xE60B121B.toInt()
        c.drawCircle(cx, cy, r, fill)
        stroke.color = color
        stroke.strokeWidth = max(u * 0.6f, r * 0.14f)
        c.drawCircle(cx, cy, r, stroke)
        stroke.strokeWidth = max(u * 0.7f, r * 0.2f)
        if (ok) {
            path.reset()
            path.moveTo(cx - r * 0.42f, cy + r * 0.02f)
            path.lineTo(cx - r * 0.1f, cy + r * 0.34f)
            path.lineTo(cx + r * 0.46f, cy - r * 0.3f)
            c.drawPath(path, stroke)
        } else {
            val k = r * 0.36f
            c.drawLine(cx - k, cy - k, cx + k, cy + k, stroke)
            c.drawLine(cx - k, cy + k, cx + k, cy - k, stroke)
        }
    }

    /** Two right-pointing triangles: fast-forward. */
    fun fastForward(c: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
        fill.style = Paint.Style.FILL
        fill.color = color
        for (k in 0..1) {
            val x0 = cx - s + k * s
            path.reset()
            path.moveTo(x0, cy - s * 0.6f)
            path.lineTo(x0 + s, cy)
            path.lineTo(x0, cy + s * 0.6f)
            path.close()
            c.drawPath(path, fill)
        }
    }

    /** A circular arrow, the "spinning in a loop" sign; [turn] rotates it. */
    fun loopArrow(c: Canvas, cx: Float, cy: Float, r: Float, color: Int, turn: Float, u: Float) {
        rect.set(cx - r, cy - r, cx + r, cy + r)
        stroke.color = color
        stroke.strokeWidth = max(u * 0.5f, r * 0.24f)
        val start = turn * 360f
        c.drawArc(rect, start, 290f, false, stroke)
        val a = (start + 290f) * (PI.toFloat() / 180f)
        val ex = cx + cos(a) * r
        val ey = cy + sin(a) * r
        val tx = -sin(a)
        val ty = cos(a)
        fill.style = Paint.Style.FILL
        fill.color = color
        path.reset()
        path.moveTo(ex + tx * r * 0.55f, ey + ty * r * 0.55f)
        path.lineTo(ex + cos(a) * r * 0.42f, ey + sin(a) * r * 0.42f)
        path.lineTo(ex - cos(a) * r * 0.42f, ey - sin(a) * r * 0.42f)
        path.close()
        c.drawPath(path, fill)
    }

    /** A gear, for "compiling" or "handled in software". */
    fun gear(c: Canvas, cx: Float, cy: Float, r: Float, color: Int, turn: Float) {
        fill.style = Paint.Style.FILL
        fill.color = color
        path.reset()
        val teeth = 8
        for (i in 0 until teeth * 2) {
            val a = (turn + i / (teeth * 2f)) * 2f * PI.toFloat()
            val a2 = (turn + (i + 1) / (teeth * 2f)) * 2f * PI.toFloat()
            val rr = if (i % 2 == 0) r else r * 0.78f
            if (i == 0) path.moveTo(cx + cos(a) * rr, cy + sin(a) * rr) else path.lineTo(cx + cos(a) * rr, cy + sin(a) * rr)
            path.lineTo(cx + cos(a2) * rr, cy + sin(a2) * rr)
        }
        path.close()
        c.drawPath(path, fill)
        fill.color = 0xFF0B121B.toInt()
        c.drawCircle(cx, cy, r * 0.34f, fill)
    }

    private val nums = arrayOfNulls<String>(1000)

    /** A cached decimal string, so readouts don't build strings every frame. */
    fun num(i: Int): String {
        val k = i.coerceIn(0, 999)
        return nums[k] ?: k.toString().also { nums[k] = it }
    }
}
