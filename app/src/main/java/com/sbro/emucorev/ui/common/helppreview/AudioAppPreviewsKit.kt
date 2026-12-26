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
 * Shared drawing kit for the audio / app-options previews: a dark studio backdrop, icons, a stylised
 * phone mock-up with a punch-hole camera, abstract cover tiles and a miniature library home screen.
 * Every paint, path and rect is reused; nothing is allocated per frame.
 */
internal object AudioAppKit {
    const val TEAL = 0xFF5FD0C5.toInt()
    const val ORANGE = 0xFFFF7A59.toInt()
    const val AMBER = 0xFFF2C86B.toInt()
    const val BLUE = 0xFF4C8DFF.toInt()
    const val GREEN = 0xFF6BD68A.toInt()
    const val RED = 0xFFFF5A5A.toInt()
    const val INK = 0xFFE9EEF5.toInt()
    const val MUTED = 0xFF8794A6.toInt()
    const val FAINT = 0xFF3A4656.toInt()
    const val PANEL = 0xFF17202C.toInt()
    const val PANEL_HI = 0xFF243040.toInt()
    const val APP_BG = 0xFF0E141C.toInt()
    const val BEZEL = 0xFF05070A.toInt()
    const val RIM = 0xFF4A5668.toInt()
    const val WHITE = 0xFFFFFFFF.toInt()
    const val BLACK = 0xFF000000.toInt()

    val fill = TonedPaint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    val stroke = TonedPaint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    val text = TonedPaint(Paint.ANTI_ALIAS_FLAG).apply {
        textAlign = Paint.Align.CENTER
        typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
    }
    val path = Path()
    val path2 = Path()
    val clip = Path()
    val rect = RectF()
    val rect2 = RectF()
    private val artRect = RectF()
    /** The display area of the last [phone] drawn. */
    val screen = RectF()
    /** Set by each drawer from its `density` argument. */
    var dp = 1f

    private const val TAU = (2.0 * PI).toFloat()

    fun frac(v: Float) = v - floor(v)
    fun smooth(a: Float, b: Float, x: Float) = MiniScene.smooth(a, b, x)
    fun mix(a: Int, b: Int, f: Float) = MiniScene.mix(a, b, f)
    fun lerp(a: Float, b: Float, f: Float) = a + (b - a) * f

    /** Eases 0..1 in and out. */
    fun ease(x: Float): Float {
        val k = x.coerceIn(0f, 1f)
        return k * k * (3f - 2f * k)
    }

    /** 0 → 1 over [a, b], holds, then 1 → 0 over [c, d]: a pulse inside a looping timeline. */
    fun window(p: Float, a: Float, b: Float, c: Float, d: Float): Float = smooth(a, b, p) * (1f - smooth(c, d, p))

    fun alpha(color: Int, a: Float): Int =
        (((color ushr 24) * a.coerceIn(0f, 1f)).toInt() shl 24) or (color and 0xFFFFFF)

    // ---- Backdrop -------------------------------------------------------------------------------

    private var bgShader: Shader? = null
    private var spotShader: Shader? = null
    private var bgKey = 0L

    /** A dark studio backdrop with a soft teal spotlight. */
    fun backdrop(c: Canvas, w: Float, h: Float, density: Float) {
        dp = density
        // The tone is part of the key: the stage is built from different colours in a light theme.
        val key = ((w.toLong() shl 32) or h.toLong()) xor (if (PreviewTone.light) Long.MIN_VALUE else 0L)
        if (key != bgKey || bgShader == null) {
            bgKey = key
            bgShader = if (PreviewTone.light) {
                LinearGradient(0f, 0f, 0f, h, PreviewTone.STAGE_TOP, PreviewTone.STAGE_BOTTOM, Shader.TileMode.CLAMP)
            } else {
                LinearGradient(0f, 0f, 0f, h, 0xFF15202D.toInt(), 0xFF080C12.toInt(), Shader.TileMode.CLAMP)
            }
            spotShader = RadialGradient(
                w * 0.5f, h * 0.42f, max(w, h) * 0.62f,
                intArrayOf(0x245FD0C5, 0x0B5FD0C5, 0x00000000), floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP
            )
        }
        // A shader still takes the paint's alpha, so start from an opaque colour.
        fill.color = BLACK
        fill.shader = bgShader
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = spotShader
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = null
        // A faint floor line gives the objects something to stand on.
        fill.color = 0x0FFFFFFF
        c.drawRect(0f, h * 0.9f, w, h * 0.9f + dp, fill)
    }

    // ---- Primitives -----------------------------------------------------------------------------

    fun rr(c: Canvas, l: Float, t: Float, r: Float, b: Float, rad: Float, color: Int) {
        fill.color = color
        rect.set(l, t, r, b)
        c.drawRoundRect(rect, rad, rad, fill)
    }

    fun rrStroke(c: Canvas, l: Float, t: Float, r: Float, b: Float, rad: Float, color: Int, width: Float) {
        stroke.color = color
        stroke.strokeWidth = width
        rect.set(l, t, r, b)
        c.drawRoundRect(rect, rad, rad, stroke)
    }

    fun line(c: Canvas, x0: Float, y0: Float, x1: Float, y1: Float, color: Int, width: Float) {
        stroke.color = color
        stroke.strokeWidth = width
        c.drawLine(x0, y0, x1, y1, stroke)
    }

    fun dot(c: Canvas, x: Float, y: Float, r: Float, color: Int) {
        fill.color = color
        c.drawCircle(x, y, r, fill)
    }

    fun ring(c: Canvas, x: Float, y: Float, r: Float, color: Int, width: Float) {
        stroke.color = color
        stroke.strokeWidth = width
        c.drawCircle(x, y, r, stroke)
    }

    /** A soft glow: a few stacked translucent discs. */
    fun glow(c: Canvas, x: Float, y: Float, r: Float, color: Int, strength: Float = 1f) {
        if (strength <= 0.01f) return
        for (i in 0 until 4) {
            fill.color = alpha(color, 0.07f * strength)
            c.drawCircle(x, y, r * (1f - i * 0.2f), fill)
        }
    }

    /** A rounded bar standing in for a line of text (no words in the drawings). */
    fun bar(c: Canvas, l: Float, cy: Float, width: Float, thick: Float, color: Int) {
        if (width <= 0f) return
        rr(c, l, cy - thick / 2f, l + width, cy + thick / 2f, thick / 2f, color)
    }

    /** Draws [s] centred vertically on [y]. Only numbers, units and symbols are ever passed here. */
    fun label(c: Canvas, s: String, x: Float, y: Float, size: Float, color: Int, align: Paint.Align = Paint.Align.CENTER) {
        text.textSize = size
        text.color = color
        text.textAlign = align
        c.drawText(s, x, y + size * 0.36f, text)
    }

    /** A rounded chip with a number or unit inside. */
    fun chip(c: Canvas, s: String, x: Float, y: Float, size: Float, fg: Int, bg: Int) {
        text.textSize = size
        val tw = text.measureText(s)
        val pw = size * 0.55f
        rr(c, x - tw / 2f - pw, y - size * 0.72f, x + tw / 2f + pw, y + size * 0.72f, size * 0.72f, bg)
        label(c, s, x, y, size, fg)
    }

    // ---- Icons ----------------------------------------------------------------------------------

    fun check(c: Canvas, x: Float, y: Float, s: Float, color: Int, width: Float = s * 0.18f) {
        stroke.color = color
        stroke.strokeWidth = width
        path.reset()
        path.moveTo(x - s * 0.42f, y + s * 0.02f)
        path.lineTo(x - s * 0.12f, y + s * 0.32f)
        path.lineTo(x + s * 0.45f, y - s * 0.30f)
        c.drawPath(path, stroke)
    }

    fun cross(c: Canvas, x: Float, y: Float, s: Float, color: Int, width: Float = s * 0.18f) {
        line(c, x - s * 0.32f, y - s * 0.32f, x + s * 0.32f, y + s * 0.32f, color, width)
        line(c, x + s * 0.32f, y - s * 0.32f, x - s * 0.32f, y + s * 0.32f, color, width)
    }

    fun badge(c: Canvas, x: Float, y: Float, r: Float, ok: Boolean) {
        val col = if (ok) GREEN else RED
        glow(c, x, y, r * 2.2f, col, 0.8f)
        dot(c, x, y, r, col)
        if (ok) check(c, x, y, r * 1.1f, 0xFF0B1A10.toInt()) else cross(c, x, y, r * 1.1f, 0xFF2A0B0B.toInt())
    }

    /** A loudspeaker facing right. */
    fun speaker(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        rr(c, x - s * 0.5f, y - s * 0.2f, x - s * 0.18f, y + s * 0.2f, s * 0.06f, color)
        path.reset()
        path.moveTo(x - s * 0.22f, y - s * 0.2f)
        path.lineTo(x + s * 0.12f, y - s * 0.48f)
        path.lineTo(x + s * 0.12f, y + s * 0.48f)
        path.lineTo(x - s * 0.22f, y + s * 0.2f)
        path.close()
        fill.color = color
        c.drawPath(path, fill)
    }

    /** Sound arcs to the right of a speaker; [phase] 0..1 makes them pulse outwards. */
    fun soundArcs(c: Canvas, x: Float, y: Float, s: Float, color: Int, count: Int, phase: Float, level: Float = 1f) {
        stroke.strokeWidth = s * 0.08f
        for (i in 0 until count) {
            val k = frac(i / count.toFloat() + phase)
            val r = s * (0.3f + 0.55f * k)
            stroke.color = alpha(color, (1f - k) * level)
            rect.set(x - r, y - r, x + r, y + r)
            c.drawArc(rect, -42f, 84f, false, stroke)
        }
    }

    fun folder(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        val dark = mix(color, BLACK, 0.3f)
        rr(c, x - s * 0.5f, y - s * 0.38f, x - s * 0.05f, y - s * 0.18f, s * 0.06f, dark)
        rr(c, x - s * 0.5f, y - s * 0.28f, x + s * 0.5f, y + s * 0.36f, s * 0.08f, dark)
        rr(c, x - s * 0.5f, y - s * 0.16f, x + s * 0.5f, y + s * 0.36f, s * 0.08f, color)
    }

    /** A document with a folded corner. */
    fun file(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        val w = s * 0.38f
        val h = s * 0.5f
        val f = s * 0.16f
        path.reset()
        path.moveTo(x - w, y - h)
        path.lineTo(x + w - f, y - h)
        path.lineTo(x + w, y - h + f)
        path.lineTo(x + w, y + h)
        path.lineTo(x - w, y + h)
        path.close()
        fill.color = color
        c.drawPath(path, fill)
        path.reset()
        path.moveTo(x + w - f, y - h)
        path.lineTo(x + w - f, y - h + f)
        path.lineTo(x + w, y - h + f)
        path.close()
        fill.color = mix(color, BLACK, 0.3f)
        c.drawPath(path, fill)
    }

    /** A BIOS / processor chip with pins on both sides. */
    fun chipIcon(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        val pin = s * 0.06f
        for (i in 0 until 4) {
            val py = y - s * 0.27f + i * s * 0.18f
            rr(c, x - s * 0.48f, py - pin, x + s * 0.48f, py + pin, pin, mix(color, WHITE, 0.35f))
        }
        rr(c, x - s * 0.36f, y - s * 0.42f, x + s * 0.36f, y + s * 0.42f, s * 0.08f, mix(color, BLACK, 0.55f))
        rrStroke(c, x - s * 0.36f, y - s * 0.42f, x + s * 0.36f, y + s * 0.42f, s * 0.08f, color, s * 0.05f)
        dot(c, x - s * 0.2f, y - s * 0.26f, s * 0.05f, color)
        rr(c, x - s * 0.16f, y - s * 0.12f, x + s * 0.16f, y + s * 0.2f, s * 0.04f, alpha(color, 0.5f))
    }

    fun lock(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        stroke.color = color
        stroke.strokeWidth = s * 0.12f
        rect.set(x - s * 0.22f, y - s * 0.48f, x + s * 0.22f, y - s * 0.02f)
        c.drawArc(rect, 180f, 180f, false, stroke)
        line(c, x - s * 0.22f, y - s * 0.25f, x - s * 0.22f, y - s * 0.05f, color, s * 0.12f)
        line(c, x + s * 0.22f, y - s * 0.25f, x + s * 0.22f, y - s * 0.05f, color, s * 0.12f)
        rr(c, x - s * 0.36f, y - s * 0.1f, x + s * 0.36f, y + s * 0.42f, s * 0.08f, color)
        dot(c, x, y + s * 0.14f, s * 0.06f, BLACK)
    }

    /** A memory card: a small rounded slab with a label window and contacts. */
    fun memoryCard(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        rr(c, x - s * 0.3f, y - s * 0.45f, x + s * 0.3f, y + s * 0.45f, s * 0.07f, color)
        rr(c, x - s * 0.2f, y - s * 0.3f, x + s * 0.2f, y + s * 0.05f, s * 0.04f, mix(color, WHITE, 0.45f))
        for (i in 0 until 4) {
            val px = x - s * 0.18f + i * s * 0.12f
            rr(c, px - s * 0.035f, y + s * 0.22f, px + s * 0.035f, y + s * 0.38f, s * 0.02f, mix(color, BLACK, 0.4f))
        }
    }

    fun cloud(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        fill.color = color
        c.drawCircle(x - s * 0.22f, y + s * 0.05f, s * 0.22f, fill)
        c.drawCircle(x + s * 0.05f, y - s * 0.1f, s * 0.3f, fill)
        c.drawCircle(x + s * 0.3f, y + s * 0.06f, s * 0.2f, fill)
        rr(c, x - s * 0.44f, y + s * 0.02f, x + s * 0.5f, y + s * 0.27f, s * 0.12f, color)
    }

    /** A server rack: three stacked units with status lights. */
    fun server(c: Canvas, x: Float, y: Float, s: Float, color: Int, t: Float) {
        for (i in 0 until 3) {
            val top = y - s * 0.45f + i * s * 0.31f
            rr(c, x - s * 0.36f, top, x + s * 0.36f, top + s * 0.25f, s * 0.05f, color)
            val on = sin(t * 7f + i * 2.1f) > 0f
            dot(c, x + s * 0.24f, top + s * 0.125f, s * 0.035f, if (on) GREEN else mix(color, BLACK, 0.4f))
            bar(c, x - s * 0.26f, top + s * 0.125f, s * 0.28f, s * 0.04f, mix(color, BLACK, 0.35f))
        }
    }

    fun star(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        path.reset()
        for (i in 0 until 10) {
            val r = if (i % 2 == 0) s * 0.5f else s * 0.21f
            val a = -PI.toFloat() / 2f + i * PI.toFloat() / 5f
            val px = x + r * cos(a)
            val py = y + r * sin(a)
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        path.close()
        fill.color = color
        c.drawPath(path, fill)
    }

    /** A beamed pair of music notes. */
    fun note(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        fill.color = color
        rect.set(x - s * 0.42f, y + s * 0.18f, x - s * 0.08f, y + s * 0.42f)
        c.drawOval(rect, fill)
        rect.set(x + s * 0.12f, y + s * 0.08f, x + s * 0.46f, y + s * 0.32f)
        c.drawOval(rect, fill)
        line(c, x - s * 0.1f, y + s * 0.3f, x - s * 0.1f, y - s * 0.36f, color, s * 0.08f)
        line(c, x + s * 0.44f, y + s * 0.2f, x + s * 0.44f, y - s * 0.46f, color, s * 0.08f)
        path.reset()
        path.moveTo(x - s * 0.14f, y - s * 0.4f)
        path.lineTo(x + s * 0.48f, y - s * 0.52f)
        path.lineTo(x + s * 0.48f, y - s * 0.36f)
        path.lineTo(x - s * 0.14f, y - s * 0.24f)
        path.close()
        c.drawPath(path, fill)
    }

    fun magnifier(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        ring(c, x - s * 0.08f, y - s * 0.08f, s * 0.28f, color, s * 0.11f)
        line(c, x + s * 0.13f, y + s * 0.13f, x + s * 0.38f, y + s * 0.38f, color, s * 0.13f)
    }

    fun clock(c: Canvas, x: Float, y: Float, s: Float, color: Int, t: Float) {
        ring(c, x, y, s * 0.4f, color, s * 0.1f)
        val a = t * 1.5f
        line(c, x, y, x + s * 0.24f * sin(a), y - s * 0.24f * cos(a), color, s * 0.09f)
        line(c, x, y, x, y - s * 0.17f, color, s * 0.09f)
    }

    fun play(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        path.reset()
        path.moveTo(x - s * 0.28f, y - s * 0.36f)
        path.lineTo(x + s * 0.36f, y)
        path.lineTo(x - s * 0.28f, y + s * 0.36f)
        path.close()
        fill.color = color
        c.drawPath(path, fill)
    }

    fun fastForward(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        fill.color = color
        for (k in 0 until 2) {
            val ox = x - s * 0.36f + k * s * 0.36f
            path.reset()
            path.moveTo(ox, y - s * 0.3f)
            path.lineTo(ox + s * 0.36f, y)
            path.lineTo(ox, y + s * 0.3f)
            path.close()
            c.drawPath(path, fill)
        }
    }

    /** A tray with an arrow: down into it for save, up out of it for load. */
    fun saveLoad(c: Canvas, x: Float, y: Float, s: Float, color: Int, save: Boolean) {
        val w = s * 0.09f
        stroke.color = color
        stroke.strokeWidth = w
        path.reset()
        path.moveTo(x - s * 0.36f, y + s * 0.08f)
        path.lineTo(x - s * 0.36f, y + s * 0.34f)
        path.lineTo(x + s * 0.36f, y + s * 0.34f)
        path.lineTo(x + s * 0.36f, y + s * 0.08f)
        c.drawPath(path, stroke)
        val tip = if (save) y + s * 0.14f else y - s * 0.38f
        val tail = if (save) y - s * 0.38f else y + s * 0.14f
        line(c, x, tail, x, tip, color, w)
        val dir = if (save) -1f else 1f
        line(c, x, tip, x - s * 0.18f, tip + dir * s * 0.18f, color, w)
        line(c, x, tip, x + s * 0.18f, tip + dir * s * 0.18f, color, w)
    }

    /** A fingertip touch: a translucent disc with a ripple while [press] goes 0..1. */
    fun finger(c: Canvas, x: Float, y: Float, r: Float, press: Float) {
        if (press > 0f) {
            ring(c, x, y, r * (1f + press * 1.6f), alpha(WHITE, 0.55f * (1f - press)), dp * 1.5f)
        }
        dot(c, x, y + r * 0.12f, r, 0x33000000)
        dot(c, x, y, r, 0x8CFFFFFF.toInt())
        ring(c, x, y, r, 0xCCFFFFFF.toInt(), dp)
    }

    /** PlayStation-style face-button glyphs: 0 triangle, 1 circle, 2 cross, 3 square. */
    fun faceGlyph(c: Canvas, kind: Int, x: Float, y: Float, s: Float, color: Int, width: Float) {
        stroke.color = color
        stroke.strokeWidth = width
        when (kind) {
            0 -> {
                path.reset()
                path.moveTo(x, y - s * 0.34f)
                path.lineTo(x + s * 0.32f, y + s * 0.22f)
                path.lineTo(x - s * 0.32f, y + s * 0.22f)
                path.close()
                c.drawPath(path, stroke)
            }
            1 -> c.drawCircle(x, y, s * 0.3f, stroke)
            2 -> {
                c.drawLine(x - s * 0.27f, y - s * 0.27f, x + s * 0.27f, y + s * 0.27f, stroke)
                c.drawLine(x + s * 0.27f, y - s * 0.27f, x - s * 0.27f, y + s * 0.27f, stroke)
            }
            else -> {
                rect.set(x - s * 0.26f, y - s * 0.26f, x + s * 0.26f, y + s * 0.26f)
                c.drawRect(rect, stroke)
            }
        }
    }

    val GLYPH_COLORS = intArrayOf(0xFF4FD1A5.toInt(), 0xFFFF6B6B.toInt(), 0xFF7FB2FF.toInt(), 0xFFF29BC8.toInt())

    // ---- Device mock-up -------------------------------------------------------------------------

    /**
     * A phone centred at ([cx], [cy]) with its long side [long]. Sets [screen] to its display area; draw
     * the screen content between [beginScreen] and [endScreen].
     */
    fun phone(c: Canvas, cx: Float, cy: Float, long: Float, landscape: Boolean) {
        val short = long / 2.08f
        val bw = if (landscape) long else short
        val bh = if (landscape) short else long
        val corner = short * 0.15f
        // Soft contact shadow, then the body with a thin metal rim.
        rr(c, cx - bw / 2f + dp * 2f, cy - bh / 2f + dp * 5f, cx + bw / 2f + dp * 2f, cy + bh / 2f + dp * 5f, corner, 0x55000000)
        rr(c, cx - bw / 2f, cy - bh / 2f, cx + bw / 2f, cy + bh / 2f, corner, BEZEL)
        rrStroke(c, cx - bw / 2f, cy - bh / 2f, cx + bw / 2f, cy + bh / 2f, corner, RIM, 1.3f * dp)
        // Side keys on the long edge.
        if (landscape) {
            rr(c, cx + bw * 0.18f, cy - bh / 2f - dp * 2f, cx + bw * 0.32f, cy - bh / 2f + dp, dp, RIM)
        } else {
            rr(c, cx + bw / 2f - dp, cy - bh * 0.3f, cx + bw / 2f + dp * 2f, cy - bh * 0.16f, dp, RIM)
        }
        val inset = short * 0.034f
        screen.set(cx - bw / 2f + inset, cy - bh / 2f + inset, cx + bw / 2f - inset, cy + bh / 2f - inset)
    }

    private fun screenRadius() = min(screen.width(), screen.height()) * 0.12f

    /** Clips to the phone display and fills it with [color]. */
    fun beginScreen(c: Canvas, color: Int = APP_BG) {
        c.save()
        clip.reset()
        clip.addRoundRect(screen, screenRadius(), screenRadius(), Path.Direction.CW)
        c.clipPath(clip)
        fill.color = color
        c.drawRect(screen, fill)
    }

    /** Ends the display clip and draws the punch-hole camera and a faint glass sheen on top. */
    fun endScreen(c: Canvas, landscape: Boolean, cameraHighlight: Float = 0f) {
        c.restore()
        val short = min(screen.width(), screen.height())
        val r = short * 0.024f
        val x = if (landscape) screen.left + short * 0.05f else screen.centerX()
        val y = if (landscape) screen.centerY() else screen.top + short * 0.05f
        if (cameraHighlight > 0f) {
            glow(c, x, y, r * 7f, ORANGE, cameraHighlight)
            ring(c, x, y, r * (2.2f + cameraHighlight), alpha(ORANGE, cameraHighlight), dp * 1.5f)
        }
        dot(c, x, y, r, BLACK)
        dot(c, x - r * 0.3f, y - r * 0.3f, r * 0.3f, 0x553B5B8F)
    }

    /** A tiny status bar: time digits on the left, signal and battery on the right. */
    fun statusBar(c: Canvas, s: RectF, color: Int = INK) {
        val u = min(s.width(), s.height()) / 20f
        val y = s.top + u * 0.95f
        label(c, "9:41", s.left + u * 1.2f, y, u * 0.75f, color, Paint.Align.LEFT)
        for (i in 0 until 4) {
            val bx = s.right - u * 4.2f + i * u * 0.42f
            rr(c, bx, y + u * 0.3f - u * (0.18f + i * 0.13f), bx + u * 0.26f, y + u * 0.3f, u * 0.06f, color)
        }
        rrStroke(c, s.right - u * 2.3f, y - u * 0.28f, s.right - u * 1.1f, y + u * 0.3f, u * 0.12f, color, u * 0.09f)
        rr(c, s.right - u * 2.15f, y - u * 0.14f, s.right - u * 1.5f, y + u * 0.16f, u * 0.06f, color)
    }

    // ---- Library pieces -------------------------------------------------------------------------

    private val COVERS = intArrayOf(
        0xFF2F6FDE.toInt(), 0xFFE0673A.toInt(), 0xFF2BA58F.toInt(), 0xFFD9A93A.toInt(), 0xFFC2425A.toInt(),
        0xFF3C9BD6.toInt(), 0xFF6E8B3D.toInt(), 0xFFD5713F.toInt(), 0xFF2D7E78.toInt(), 0xFF4A6FA8.toInt()
    )

    fun coverColor(i: Int) = COVERS[((i % COVERS.size) + COVERS.size) % COVERS.size]

    /** An abstract cover tile: two-tone art with a simple emblem, no title or real artwork. */
    fun cover(c: Canvas, l: Float, t: Float, r: Float, b: Float, i: Int, rad: Float, dim: Float = 0f) {
        val base = coverColor(i)
        val w = r - l
        val h = b - t
        c.save()
        clip.reset()
        rect2.set(l, t, r, b)
        clip.addRoundRect(rect2, rad, rad, Path.Direction.CW)
        c.clipPath(clip)
        fill.color = base
        c.drawRect(rect2, fill)
        fill.color = 0x2EFFFFFF
        c.drawCircle(r - w * 0.15f, t + h * 0.18f, w * 0.62f, fill)
        fill.color = mix(base, BLACK, 0.45f)
        c.drawRect(l, b - h * 0.24f, r, b, fill)
        val ex = l + w * 0.5f
        val ey = t + h * 0.42f
        val es = w * 0.42f
        fill.color = 0xD9FFFFFF.toInt()
        when (((i % 3) + 3) % 3) {
            0 -> c.drawCircle(ex, ey, es * 0.42f, fill)
            1 -> {
                path.reset()
                path.moveTo(ex, ey - es * 0.5f)
                path.lineTo(ex + es * 0.48f, ey + es * 0.36f)
                path.lineTo(ex - es * 0.48f, ey + es * 0.36f)
                path.close()
                c.drawPath(path, fill)
            }
            else -> {
                path.reset()
                path.moveTo(ex, ey - es * 0.5f)
                path.lineTo(ex + es * 0.42f, ey)
                path.lineTo(ex, ey + es * 0.5f)
                path.lineTo(ex - es * 0.42f, ey)
                path.close()
                c.drawPath(path, fill)
            }
        }
        bar(c, l + w * 0.14f, b - h * 0.12f, w * 0.5f, h * 0.045f, 0x99FFFFFF.toInt())
        if (dim > 0f) {
            fill.color = alpha(0xFF0A0E14.toInt(), dim)
            c.drawRect(rect2, fill)
        }
        c.restore()
    }

    private var artShader: Shader? = null
    private var artKey = 0L

    /** A custom background image behind the library: dusk sky with layered hills; [moving] animates it. */
    fun artBackground(c: Canvas, s: RectF, t: Float, moving: Boolean) {
        val key = (s.width().toLong() shl 40) or (s.height().toLong() shl 20) or s.top.toLong()
        if (key != artKey || artShader == null) {
            artKey = key
            artShader = LinearGradient(
                0f, s.top, 0f, s.bottom,
                intArrayOf(0xFF1C3F66.toInt(), 0xFF5B7FA6.toInt(), 0xFFF2A65A.toInt(), 0xFFE07A4A.toInt()),
                floatArrayOf(0f, 0.42f, 0.72f, 1f),
                Shader.TileMode.CLAMP
            )
        }
        fill.color = BLACK
        fill.shader = artShader
        c.drawRect(s, fill)
        fill.shader = null
        val tt = if (moving) t else 0f
        val sunY = s.top + s.height() * (0.62f - 0.04f * sin(tt * 0.5f))
        glow(c, s.centerX() + s.width() * 0.18f, sunY, s.width() * 0.32f, 0xFFFFC47A.toInt(), 1.4f)
        dot(c, s.centerX() + s.width() * 0.18f, sunY, s.width() * 0.09f, 0xFFFFE0A8.toInt())
        hills(c, s, tt * s.width() * 0.04f, 0.70f, 0.07f, 0xFF3B5878.toInt())
        hills(c, s, tt * s.width() * 0.09f + s.width() * 0.4f, 0.80f, 0.06f, 0xFF243A57.toInt())
        hills(c, s, tt * s.width() * 0.16f + s.width() * 0.9f, 0.90f, 0.05f, 0xFF15233A.toInt())
        if (moving) {
            // Drifting light motes make the motion obvious even at a glance.
            for (i in 0 until 14) {
                val fx = frac(i * 0.618f)
                val px = s.left + frac(fx + t * (0.03f + 0.02f * (i % 3))) * s.width()
                val py = s.top + s.height() * (0.15f + 0.6f * frac(i * 0.377f)) + sin(t * 1.3f + i) * s.height() * 0.02f
                dot(c, px, py, s.width() * (0.006f + 0.004f * (i % 3)), 0x99FFE7C2.toInt())
            }
        }
    }

    /** An animated app theme: slow aurora blobs and rising particles; [moving] false freezes it. */
    fun themeBackground(c: Canvas, s: RectF, t: Float, moving: Boolean) {
        fill.color = 0xFF0B1119.toInt()
        c.drawRect(s, fill)
        val tt = if (moving) t else 1.3f
        val sw = s.width()
        val sh = s.height()
        glow(c, s.left + sw * (0.3f + 0.25f * sin(tt * 0.5f)), s.top + sh * (0.3f + 0.1f * cos(tt * 0.4f)), sw * 0.7f, TEAL, 1.5f)
        glow(c, s.left + sw * (0.75f + 0.2f * cos(tt * 0.37f)), s.top + sh * (0.55f + 0.12f * sin(tt * 0.45f)), sw * 0.65f, BLUE, 1.5f)
        glow(c, s.left + sw * (0.45f + 0.3f * sin(tt * 0.29f + 2f)), s.top + sh * (0.85f + 0.06f * sin(tt * 0.6f)), sw * 0.55f, AMBER, 1.0f)
        for (i in 0 until 16) {
            val fx = frac(i * 0.618f)
            val rise = frac(frac(i * 0.377f) + tt * (0.05f + 0.03f * (i % 3)))
            val px = s.left + sw * fx + sin(tt + i) * sw * 0.02f
            val py = s.bottom - sh * rise
            dot(c, px, py, sw * (0.006f + 0.004f * (i % 3)), alpha(0xFFBFEFFF.toInt(), 0.7f * sin(rise * PI.toFloat())))
        }
    }

    private fun hills(c: Canvas, s: RectF, shift: Float, base: Float, amp: Float, color: Int) {
        path.reset()
        path.moveTo(s.left, s.bottom)
        val steps = 24
        for (i in 0..steps) {
            val x = s.left + s.width() * i / steps
            val p = (x - s.left + shift) / s.width()
            val y = s.top + s.height() * (base - amp * (sin(p * 6.2f) * 0.6f + sin(p * 13f + 1f) * 0.4f))
            path.lineTo(x, y)
        }
        path.lineTo(s.right, s.bottom)
        path.close()
        fill.color = color
        c.drawPath(path, fill)
    }

    /**
     * The library home screen in a portrait display [s]: status bar, top bar, an optional search bar
     * ([search] 0..1), an optional recent-games row ([recent] 0..1), then the cover grid.
     * [background]: 0 plain, 1 still custom image, 2 moving custom image, 3 still theme, 4 live theme. [match] fades out the covers a
     * search does not match. [textScale] scales the text bars. Returns the grid's top edge.
     */
    fun home(
        c: Canvas, s: RectF, t: Float,
        cols: Int = 3,
        search: Float = 0f,
        typed: Float = 0f,
        recent: Float = 0f,
        scroll: Float = 0f,
        background: Int = 0,
        match: Float = 0f,
        textScale: Float = 1f,
        accent: Int = TEAL,
        covers: Boolean = true
    ): Float {
        val u = min(s.width(), s.height()) / 20f
        // Backgrounds are composed for the part of a tall portrait screen that is actually in view.
        artRect.set(s.left, s.top, s.right, min(s.bottom, s.top + s.width() * 1.35f))
        if (background != 0 && artRect.bottom < s.bottom) {
            fill.color = 0xFF0F1B2B.toInt()
            c.drawRect(s.left, artRect.bottom - 1f, s.right, s.bottom, fill)
        }
        when (background) {
            0 -> { fill.color = APP_BG; c.drawRect(s, fill) }
            3, 4 -> themeBackground(c, artRect, t, background == 4)
            else -> {
                artBackground(c, artRect, t, background == 2)
                fill.color = 0x400A0F16
                c.drawRect(s, fill)
            }
        }
        statusBar(c, s)
        var y = s.top + u * 2.1f
        // Top bar: app mark, title, avatar.
        dot(c, s.left + u * 2f, y + u * 1.1f, u * 0.85f, accent)
        dot(c, s.left + u * 2f, y + u * 1.1f, u * 0.35f, APP_BG)
        bar(c, s.left + u * 3.4f, y + u * 1.1f, u * 6f * textScale, u * 0.75f * textScale, INK)
        dot(c, s.right - u * 2f, y + u * 1.1f, u * 0.9f, PANEL_HI)
        dot(c, s.right - u * 2f, y + u * 0.9f, u * 0.32f, MUTED)
        y += u * 2.8f
        if (search > 0f) {
            val sh = u * 2.6f * search
            rr(c, s.left + u, y, s.right - u, y + sh - u * 0.4f * search, u * 1.1f, alpha(PANEL_HI, search))
            if (search > 0.6f) {
                val cy = y + (sh - u * 0.4f) / 2f
                magnifier(c, s.left + u * 2.3f, cy, u * 1.2f, alpha(MUTED, search))
                val tw = u * 9f * typed
                bar(c, s.left + u * 3.6f, cy, tw, u * 0.6f, INK)
                if (frac(t * 1.6f) < 0.55f) line(c, s.left + u * 3.8f + tw, cy - u * 0.6f, s.left + u * 3.8f + tw, cy + u * 0.6f, accent, u * 0.18f)
            }
            y += sh
        }
        if (recent > 0f) {
            val rh = u * 7.6f * recent
            c.save()
            c.clipRect(s.left, y, s.right, y + rh)
            clock(c, s.left + u * 1.7f, y + u * 1f, u * 1.2f, accent, t)
            bar(c, s.left + u * 2.8f, y + u * 1f, u * 5f * textScale, u * 0.6f * textScale, MUTED)
            val tw = u * 7.4f
            val shift = (sin(t * 0.6f) * 0.5f + 0.5f) * u * 3f
            for (i in 0 until 4) {
                val l = s.left + u + i * (tw + u * 0.7f) - shift
                cover(c, l, y + u * 2.2f, l + tw, y + u * 7f, i + 5, u * 0.7f)
                // A thin progress line under each recent game.
                rr(c, l + u * 0.5f, y + u * 6.3f, l + tw - u * 0.5f, y + u * 6.55f, u * 0.12f, 0x55FFFFFF)
                rr(c, l + u * 0.5f, y + u * 6.3f, l + u * 0.5f + (tw - u) * (0.3f + 0.2f * i), y + u * 6.55f, u * 0.12f, accent)
            }
            c.restore()
            y += rh
        }
        val gridTop = y
        if (covers) {
            c.save()
            c.clipRect(s.left, gridTop, s.right, s.bottom)
            val gap = u * (if (cols > 3) 0.6f else 0.9f)
            val tw = (s.width() - gap * (cols + 1)) / cols
            val th = tw * 1.38f
            val rowH = th + u * (1.1f + 0.6f * textScale)
            var row = 0
            while (gridTop + u * 0.4f + row * rowH - scroll < s.bottom) {
                val top = gridTop + u * 0.4f + row * rowH - scroll
                if (top + rowH > gridTop) {
                    for (k in 0 until cols) {
                        val idx = row * cols + k
                        val l = s.left + gap + k * (tw + gap)
                        val hit = idx % 4 == 1
                        val dim = if (hit) 0f else match * 0.8f
                        cover(c, l, top, l + tw, top + th, idx, u * 0.55f, dim)
                        bar(c, l + u * 0.1f, top + th + u * 0.75f * textScale, tw * (0.55f + 0.3f * frac(idx * 0.37f)), u * 0.5f * textScale, alpha(INK, 0.75f * (1f - dim)))
                    }
                }
                row++
            }
            c.restore()
        }
        return gridTop
    }

    /** Draws the game [scene] into [area], clipped to it. */
    fun game(c: Canvas, scene: MiniScene, area: RectF, t: Float, o: SceneOptions = SceneOptions()) {
        c.save()
        c.clipRect(area)
        c.translate(area.left, area.top)
        scene.draw(c, area.width(), area.height(), t, o)
        c.restore()
    }

    /** A dimming scrim plus a centred dialog card of [dw]×[dh] that pops in with [appear] 0..1. Sets [rect2] to the card. */
    fun dialog(c: Canvas, s: RectF, cx: Float, cy: Float, dw: Float, dh: Float, appear: Float) {
        if (appear <= 0f) return
        fill.color = alpha(0xFF000000.toInt(), 0.55f * appear)
        c.drawRect(s, fill)
        val k = 0.85f + 0.15f * ease(appear)
        val hw = dw * k / 2f
        val hh = dh * k / 2f
        val rad = min(dw, dh) * 0.12f
        rr(c, cx - hw, cy - hh + dp * 3f, cx + hw, cy + hh + dp * 3f, rad, alpha(0xFF000000.toInt(), 0.4f * appear))
        rr(c, cx - hw, cy - hh, cx + hw, cy + hh, rad, alpha(0xFF1D2733.toInt(), appear))
        rrStroke(c, cx - hw, cy - hh, cx + hw, cy + hh, rad, alpha(0xFF3A4758.toInt(), appear), dp)
        rect2.set(cx - hw, cy - hh, cx + hw, cy + hh)
    }

    /** Two dialog buttons along the bottom of the card in [rect2]: cancel (cross) and confirm (check). */
    fun dialogButtons(c: Canvas, appear: Float, confirmPress: Float = 0f) {
        val card = rect2
        val bh = card.height() * 0.24f
        val by = card.bottom - bh * 0.5f - card.height() * 0.1f
        val bw = card.width() * 0.36f
        val lx = card.centerX() - bw * 0.58f
        val rx = card.centerX() + bw * 0.58f
        rr(c, lx - bw / 2f, by - bh / 2f, lx + bw / 2f, by + bh / 2f, bh / 2f, alpha(PANEL_HI, appear))
        cross(c, lx, by, bh * 0.6f, alpha(MUTED, appear))
        val glowK = 1f + confirmPress * 0.08f
        rr(c, rx - bw / 2f * glowK, by - bh / 2f * glowK, rx + bw / 2f * glowK, by + bh / 2f * glowK, bh / 2f, alpha(TEAL, appear))
        check(c, rx, by, bh * 0.6f, alpha(0xFF08201D.toInt(), appear))
        buttonY = by
        confirmX = rx
        cancelX = lx
    }

    var buttonY = 0f
    var confirmX = 0f
    var cancelX = 0f

    /** Draws a TV set on a stand centred at (cx, cy); sets [screen] to its picture area. */
    fun tv(c: Canvas, cx: Float, cy: Float, width: Float) {
        val h = width * 9f / 16f
        rr(c, cx - width * 0.08f, cy + h / 2f, cx + width * 0.08f, cy + h / 2f + width * 0.06f, dp * 2f, 0xFF1A2029.toInt())
        rr(c, cx - width * 0.2f, cy + h / 2f + width * 0.05f, cx + width * 0.2f, cy + h / 2f + width * 0.07f, dp * 3f, 0xFF262E3A.toInt())
        rr(c, cx - width / 2f, cy - h / 2f, cx + width / 2f, cy + h / 2f, width * 0.02f, BEZEL)
        rrStroke(c, cx - width / 2f, cy - h / 2f, cx + width / 2f, cy + h / 2f, width * 0.02f, RIM, dp)
        val inset = width * 0.018f
        screen.set(cx - width / 2f + inset, cy - h / 2f + inset, cx + width / 2f - inset, cy + h / 2f - inset)
    }

    /** Draws a smoothed sine wave from [x0] to [x1] with tapered ends; [amp] in px, [cycles] across the span. */
    fun wave(c: Canvas, x0: Float, x1: Float, cy: Float, amp: Float, cycles: Float, phase: Float, color: Int, width: Float) {
        path.reset()
        val steps = 72
        for (i in 0..steps) {
            val f = i / steps.toFloat()
            val env = sin(f * PI.toFloat())
            val y = cy + amp * env * (sin(f * cycles * TAU + phase) * 0.75f + sin(f * cycles * 2.3f * TAU + phase * 1.7f) * 0.25f)
            val x = x0 + (x1 - x0) * f
            if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
        }
        stroke.color = color
        stroke.strokeWidth = width
        c.drawPath(path, stroke)
    }
}
