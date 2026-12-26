// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RadialGradient
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.sin

/** A response curve for [Ck.graph]: output (0..1) for a stick or trigger travel (0..1). */
internal fun interface Curve {
    fun y(x: Float): Float
}

/**
 * Shared drawing kit of the controls family: PS2 controller glyphs, sticks, a D-pad, a phone, a gamepad and a
 * handheld, vibration waves, player badges, icons and response graphs. Everything reuses the paints and paths
 * below, so drawing a frame allocates nothing.
 */
internal object Ck {
    const val TRI = 0
    const val CIR = 1
    const val CROSS = 2
    const val SQ = 3
    val GLYPH = intArrayOf(0xFF63D59A.toInt(), 0xFFFF6C82.toInt(), 0xFF78A6FF.toInt(), 0xFFF28AC0.toInt())

    const val TEAL = 0xFF5FD0C5.toInt()
    const val AMBER = 0xFFFFB45E.toInt()
    const val RED = 0xFFFF6464.toInt()
    const val GREEN = 0xFF63D59A.toInt()
    const val BLUE = 0xFF78A6FF.toInt()
    const val GOLD = 0xFFFFD166.toInt()
    const val INK = 0xFFEAF0F7.toInt()
    const val MUTED = 0xFF7F8C9E.toInt()
    const val WHITE = 0xFFFFFFFF.toInt()
    const val BLACK = 0xFF000000.toInt()
    const val BODY = 0xFF2A313D.toInt()
    const val BODY_RIM = 0xFF56627A.toInt()
    const val SCREEN = 0xFF0B121B.toInt()

    const val ICON_SAVE = 0
    const val ICON_LOAD = 1
    const val ICON_FF = 2
    const val ICON_SHOT = 3
    const val ICON_MENU = 4
    const val ICON_PLAY = 5
    const val ICON_TOUCH = 6
    const val ICON_KEYS = 7
    const val ICON_USB = 8
    const val ICON_STEPS = 9
    const val ICON_RETICLE = 10
    const val ICON_GAUGE = 11

    val NUM = arrayOf("0", "1", "2", "3", "4")

    val fill = TonedPaint(Paint.ANTI_ALIAS_FLAG)
    val stroke = TonedPaint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    val text = TonedPaint(Paint.ANTI_ALIAS_FLAG).apply {
        typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
        textAlign = Paint.Align.CENTER
    }
    val path = Path()
    private val padPath = Path()
    val rect = RectF()

    /** The inner screen of the last phone, handheld or TV drawn. */
    val screen = RectF()
    var d = 1f

    /** Draws overlay controls in the gold-and-red arcade skin instead of the classic dark one. */
    var arcade = false

    // Gamepad highlights, set before [gamepad] and cleared by it.
    var padFace = -1
    var padFacePress = 0f
    var padSelect = 0f
    var padR1 = 0f
    var padAccent = TEAL

    private var dash: DashPathEffect? = null
    private var dashDensity = 0f
    private var bgShader: Shader? = null
    private var bgKey = 0L

    fun begin(c: Canvas, w: Float, h: Float, density: Float, panel: Boolean) {
        d = density
        fill.style = Paint.Style.FILL
        fill.shader = null
        stroke.pathEffect = null
        arcade = false
        if (panel) backdrop(c, w, h)
    }

    fun alpha(color: Int, a: Float): Int {
        val base = (color ushr 24) and 0xFF
        return ((base * a.coerceIn(0f, 1f)).toInt() shl 24) or (color and 0x00FFFFFF)
    }

    fun ease(x: Float): Float {
        val k = x.coerceIn(0f, 1f)
        return k * k * (3f - 2f * k)
    }

    fun frac(v: Float) = v - floor(v)
    fun lerp(a: Float, b: Float, k: Float) = a + (b - a) * k

    /** 0 → 1 over [a, a+fade], 1 until [b-fade], back to 0 at [b]. */
    fun window(p: Float, a: Float, b: Float, fade: Float): Float =
        ease((p - a) / fade) * (1f - ease((p - (b - fade)) / fade))

    fun dashed(): DashPathEffect {
        if (dash == null || dashDensity != d) {
            dash = DashPathEffect(floatArrayOf(5f * d, 4f * d), 0f)
            dashDensity = d
        }
        return dash!!
    }

    /** The dark panel the diagrams sit on: a soft navy vignette with a faint dot grid. */
    fun backdrop(c: Canvas, w: Float, h: Float) {
        // The tone is part of the key: the stage is built from different colours in a light theme.
        val key = ((w.toLong() shl 32) or h.toLong()) xor (if (PreviewTone.light) Long.MIN_VALUE else 0L)
        if (bgShader == null || key != bgKey) {
            bgKey = key
            bgShader = RadialGradient(
                w * 0.5f, h * 0.32f, max(w, h) * 0.85f,
                if (PreviewTone.light) intArrayOf(0xFFF6F8FB.toInt(), PreviewTone.STAGE_TOP, PreviewTone.STAGE_BOTTOM)
                else intArrayOf(0xFF1D2939.toInt(), 0xFF121A26.toInt(), 0xFF080C13.toInt()),
                floatArrayOf(0f, 0.55f, 1f),
                Shader.TileMode.CLAMP
            )
        }
        fill.color = BLACK
        fill.shader = bgShader
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = null
        fill.color = 0x14FFFFFF
        val step = h / 8f
        var y = step / 2f
        while (y < h) {
            var x = step / 2f
            while (x < w) {
                c.drawCircle(x, y, 0.9f * d, fill)
                x += step
            }
            y += step
        }
    }

    /** A soft halo from three stacked translucent discs (no blur filters, so it works on any canvas). */
    fun glow(c: Canvas, x: Float, y: Float, r: Float, color: Int, k: Float) {
        if (k <= 0.01f) return
        fill.color = alpha(color, 0.07f * k); c.drawCircle(x, y, r * 1.9f, fill)
        fill.color = alpha(color, 0.12f * k); c.drawCircle(x, y, r * 1.45f, fill)
        fill.color = alpha(color, 0.18f * k); c.drawCircle(x, y, r * 1.15f, fill)
    }

    fun label(c: Canvas, s: String, x: Float, y: Float, size: Float, color: Int, align: Paint.Align = Paint.Align.CENTER) {
        text.textAlign = align
        text.textSize = size
        text.color = color
        c.drawText(s, x, y + size * 0.36f, text)
        text.textAlign = Paint.Align.CENTER
    }

    /** A value tag in a dark pill, centred on (x, y). */
    fun tag(c: Canvas, s: String, x: Float, y: Float, size: Float, color: Int) {
        text.textSize = size
        val tw = text.measureText(s)
        rect.set(x - tw / 2f - size * 0.55f, y - size * 0.75f, x + tw / 2f + size * 0.55f, y + size * 0.75f)
        fill.color = 0xCC0E151F.toInt()
        c.drawRoundRect(rect, size * 0.75f, size * 0.75f, fill)
        stroke.color = alpha(color, 0.55f)
        stroke.strokeWidth = 1.2f * d
        c.drawRoundRect(rect, size * 0.75f, size * 0.75f, stroke)
        label(c, s, x, y, size, color)
    }

    /** △ ○ ✕ □ drawn as strokes. */
    fun glyph(c: Canvas, kind: Int, cx: Float, cy: Float, s: Float, color: Int, a: Float) {
        stroke.color = alpha(color, a)
        stroke.strokeWidth = max(1.2f * d, s * 0.24f)
        when (kind) {
            TRI -> {
                path.reset()
                path.moveTo(cx, cy - s * 0.8f)
                path.lineTo(cx + s * 0.76f, cy + s * 0.52f)
                path.lineTo(cx - s * 0.76f, cy + s * 0.52f)
                path.close()
                c.drawPath(path, stroke)
            }
            CIR -> c.drawCircle(cx, cy, s * 0.68f, stroke)
            CROSS -> {
                val k = s * 0.62f
                c.drawLine(cx - k, cy - k, cx + k, cy + k, stroke)
                c.drawLine(cx - k, cy + k, cx + k, cy - k, stroke)
            }
            else -> {
                val k = s * 0.6f
                c.drawRect(cx - k, cy - k, cx + k, cy + k, stroke)
            }
        }
    }

    /** One round face button of the on-screen overlay; [press] 0..1 lights it in its glyph colour. */
    fun faceButton(c: Canvas, cx: Float, cy: Float, r: Float, kind: Int, a: Float, press: Float = 0f) {
        val col = GLYPH[kind]
        glow(c, cx, cy, r, col, press * a)
        fill.color = alpha(if (arcade) 0xFF5C1825.toInt() else 0xFF151A22.toInt(), a * 0.84f)
        c.drawCircle(cx, cy, r, fill)
        if (press > 0f) {
            fill.color = alpha(col, a * 0.3f * press)
            c.drawCircle(cx, cy, r, fill)
        }
        fill.color = alpha(WHITE, a * 0.06f)
        c.drawCircle(cx, cy - r * 0.18f, r * 0.72f, fill)
        stroke.color = alpha(if (arcade) GOLD else WHITE, a * (if (arcade) 0.9f else 0.3f + 0.45f * press))
        stroke.strokeWidth = (if (arcade) 2f else 1.3f) * d
        c.drawCircle(cx, cy, r, stroke)
        glyph(c, kind, cx, cy, r * 0.5f, if (arcade) GOLD else col, a * (0.85f + 0.15f * press))
    }

    /** The diamond of four face buttons; [press] holds one amount per button (△ ○ ✕ □). */
    fun faceCluster(c: Canvas, cx: Float, cy: Float, r: Float, gap: Float, a: Float, press: FloatArray) {
        faceButton(c, cx, cy - gap, r, TRI, a, press[TRI])
        faceButton(c, cx + gap, cy, r, CIR, a, press[CIR])
        faceButton(c, cx, cy + gap, r, CROSS, a, press[CROSS])
        faceButton(c, cx - gap, cy, r, SQ, a, press[SQ])
    }

    fun faceX(kind: Int, cx: Float, gap: Float) = when (kind) { CIR -> cx + gap; SQ -> cx - gap; else -> cx }
    fun faceY(kind: Int, cy: Float, gap: Float) = when (kind) { TRI -> cy - gap; CROSS -> cy + gap; else -> cy }

    /** A small filled triangle pointing at [angleDeg] (0 = right, 90 = down). */
    fun arrowHead(c: Canvas, cx: Float, cy: Float, s: Float, angleDeg: Float, color: Int) {
        val a = Math.toRadians(angleDeg.toDouble()).toFloat()
        val ca = cos(a)
        val sa = sin(a)
        path.reset()
        path.moveTo(cx + ca * s, cy + sa * s)
        path.lineTo(cx - ca * s * 0.6f - sa * s * 0.75f, cy - sa * s * 0.6f + ca * s * 0.75f)
        path.lineTo(cx - ca * s * 0.6f + sa * s * 0.75f, cy - sa * s * 0.6f - ca * s * 0.75f)
        path.close()
        fill.color = color
        c.drawPath(path, fill)
    }

    /** The D-pad cross; [dir] 0 up, 1 right, 2 down, 3 left is lit by [press]. */
    fun dpad(c: Canvas, cx: Float, cy: Float, s: Float, a: Float, dir: Int = -1, press: Float = 0f) {
        val arm = s * 0.36f
        path.reset()
        path.moveTo(cx - arm, cy - s); path.lineTo(cx + arm, cy - s); path.lineTo(cx + arm, cy - arm)
        path.lineTo(cx + s, cy - arm); path.lineTo(cx + s, cy + arm); path.lineTo(cx + arm, cy + arm)
        path.lineTo(cx + arm, cy + s); path.lineTo(cx - arm, cy + s); path.lineTo(cx - arm, cy + arm)
        path.lineTo(cx - s, cy + arm); path.lineTo(cx - s, cy - arm); path.lineTo(cx - arm, cy - arm)
        path.close()
        fill.color = alpha(if (arcade) 0xFF5C1825.toInt() else 0xFF151A22.toInt(), a * 0.84f)
        c.drawPath(path, fill)
        stroke.color = alpha(if (arcade) GOLD else WHITE, a * (if (arcade) 0.9f else 0.3f))
        stroke.strokeWidth = (if (arcade) 2f else 1.3f) * d
        c.drawPath(path, stroke)
        for (k in 0 until 4) {
            val lit = if (k == dir) press else 0f
            val ang = k * 90f - 90f
            val rad = Math.toRadians(ang.toDouble()).toFloat()
            val ax = cx + cos(rad) * s * 0.64f
            val ay = cy + sin(rad) * s * 0.64f
            if (lit > 0f) glow(c, ax, ay, arm * 0.9f, TEAL, lit * a)
            arrowHead(c, ax, ay, arm * 0.42f, ang, alpha(if (lit > 0f) TEAL else if (arcade) GOLD else INK, a * (0.6f + 0.4f * lit)))
        }
    }

    /** An analog stick seen from above: ring, travel guide and a thumb cap pushed by ([kx], [ky]) in -1..1. */
    fun stick(c: Canvas, cx: Float, cy: Float, r: Float, kx: Float, ky: Float, a: Float, active: Float = 0f, physical: Boolean = false) {
        glow(c, cx, cy, r, TEAL, active * a * 0.8f)
        fill.color = alpha(if (arcade) 0xFF3A0F18.toInt() else 0xFF0F141B.toInt(), a * 0.74f)
        c.drawCircle(cx, cy, r, fill)
        stroke.strokeWidth = (if (arcade) 2f else 1.3f) * d
        stroke.color = alpha(if (arcade) GOLD else WHITE, a * (if (arcade) 0.85f else 0.26f + 0.3f * active))
        c.drawCircle(cx, cy, r, stroke)
        stroke.strokeWidth = 1f * d
        stroke.color = alpha(WHITE, a * 0.08f)
        c.drawCircle(cx, cy, r * 0.58f, stroke)
        val kr = r * 0.47f
        val travel = r - kr * 0.55f
        val x = cx + kx * travel
        val y = cy + ky * travel
        fill.color = alpha(BLACK, a * 0.35f)
        c.drawCircle(x, y + kr * 0.12f, kr * 1.04f, fill)
        fill.color = alpha(if (arcade) 0xFFB33A4F.toInt() else if (physical) 0xFF2B313B.toInt() else 0xFF3B4454.toInt(), a)
        c.drawCircle(x, y, kr, fill)
        if (physical) {
            // A concave rubber cap with a grip ring.
            stroke.strokeWidth = kr * 0.16f
            stroke.color = alpha(0xFF1A1F27.toInt(), a)
            c.drawCircle(x, y, kr * 0.78f, stroke)
            fill.color = alpha(WHITE, a * 0.07f)
            c.drawCircle(x, y - kr * 0.1f, kr * 0.52f, fill)
        } else {
            fill.color = alpha(WHITE, a * 0.1f)
            c.drawCircle(x, y - kr * 0.18f, kr * 0.72f, fill)
        }
        stroke.strokeWidth = (if (arcade) 2f else 1.3f) * d
        stroke.color = alpha(if (arcade) GOLD else WHITE, a * (0.35f + 0.4f * active))
        c.drawCircle(x, y, kr, stroke)
    }

    /** Where [stick] puts the centre of the thumb cap. */
    fun knobX(cx: Float, r: Float, kx: Float) = cx + kx * (r - r * 0.47f * 0.55f)
    fun knobY(cy: Float, r: Float, ky: Float) = cy + ky * (r - r * 0.47f * 0.55f)

    /** A shoulder button such as L1 or R2 (the controller's own glyph text). */
    fun shoulder(c: Canvas, l: Float, t: Float, r: Float, b: Float, name: String, a: Float, press: Float = 0f) {
        val rad = (b - t) * 0.42f
        rect.set(l, t, r, b)
        if (press > 0f) {
            fill.color = alpha(TEAL, 0.16f * press * a)
            rect.inset(-(b - t) * 0.22f, -(b - t) * 0.22f)
            c.drawRoundRect(rect, rad * 1.4f, rad * 1.4f, fill)
            rect.set(l, t, r, b)
        }
        fill.color = alpha(if (arcade) 0xFF5C1825.toInt() else 0xFF151A22.toInt(), a * 0.84f)
        c.drawRoundRect(rect, rad, rad, fill)
        if (press > 0f) {
            fill.color = alpha(TEAL, a * 0.32f * press)
            c.drawRoundRect(rect, rad, rad, fill)
        }
        stroke.strokeWidth = (if (arcade) 2f else 1.3f) * d
        stroke.color = alpha(if (arcade) GOLD else WHITE, a * (if (arcade) 0.9f else 0.3f + 0.5f * press))
        c.drawRoundRect(rect, rad, rad, stroke)
        label(c, name, (l + r) / 2f, (t + b) / 2f, (b - t) * 0.5f, alpha(if (arcade) GOLD else INK, a * (0.8f + 0.2f * press)))
    }

    /** Select (0), Start (1) or the stick-toggle button between them (2). */
    fun smallButton(c: Canvas, cx: Float, cy: Float, s: Float, kind: Int, a: Float, press: Float = 0f) {
        if (kind == 2) {
            glow(c, cx, cy, s * 0.5f, AMBER, press * a)
            fill.color = alpha(0xFF151A22.toInt(), a * 0.84f)
            c.drawCircle(cx, cy, s * 0.5f, fill)
            stroke.color = alpha(if (press > 0f) AMBER else WHITE, a * (0.3f + 0.6f * press))
            stroke.strokeWidth = 1.3f * d
            c.drawCircle(cx, cy, s * 0.5f, stroke)
            // A tiny D-pad ⇄ stick mark.
            stroke.strokeWidth = 1.4f * d
            stroke.color = alpha(INK, a * 0.85f)
            c.drawLine(cx - s * 0.2f, cy, cx + s * 0.2f, cy, stroke)
            c.drawLine(cx, cy - s * 0.2f, cx, cy + s * 0.2f, stroke)
            return
        }
        rect.set(cx - s, cy - s * 0.36f, cx + s, cy + s * 0.36f)
        glow(c, cx, cy, s * 0.6f, TEAL, press * a)
        fill.color = alpha(if (arcade) 0xFF5C1825.toInt() else 0xFF151A22.toInt(), a * 0.84f)
        c.drawRoundRect(rect, s * 0.36f, s * 0.36f, fill)
        stroke.color = alpha(if (arcade) GOLD else WHITE, a * (0.3f + 0.5f * press))
        stroke.strokeWidth = 1.3f * d
        c.drawRoundRect(rect, s * 0.36f, s * 0.36f, stroke)
        if (kind == 0) {
            fill.color = alpha(INK, a * 0.8f)
            rect.set(cx - s * 0.3f, cy - s * 0.1f, cx + s * 0.3f, cy + s * 0.1f)
            c.drawRoundRect(rect, s * 0.05f, s * 0.05f, fill)
        } else {
            arrowHead(c, cx + s * 0.05f, cy, s * 0.24f, 0f, alpha(INK, a * 0.8f))
        }
    }

    /** A fingertip touch point; [contact] 0..1 presses it down, [ripple] 0..1 is an expanding ring (or < 0). */
    fun finger(c: Canvas, x: Float, y: Float, r: Float, contact: Float, ripple: Float = -1f) {
        if (ripple in 0f..1f) {
            stroke.color = alpha(WHITE, 0.6f * (1f - ripple))
            stroke.strokeWidth = 2f * d
            c.drawCircle(x, y, r * (1f + ripple * 1.4f), stroke)
        }
        fill.color = alpha(BLACK, 0.25f * (1f - contact))
        c.drawCircle(x + r * 0.18f, y + r * 0.28f, r, fill)
        fill.color = alpha(WHITE, 0.16f + 0.2f * contact)
        c.drawCircle(x, y, r * (1f - 0.1f * contact), fill)
        stroke.color = alpha(WHITE, 0.6f + 0.35f * contact)
        stroke.strokeWidth = 1.8f * d
        c.drawCircle(x, y, r * (1f - 0.1f * contact), stroke)
        fill.color = alpha(WHITE, 0.3f + 0.6f * contact)
        c.drawCircle(x, y, r * 0.2f, fill)
    }

    /** A landscape phone; leaves the canvas rotated so the caller can draw into [screen], then restoreToCount. */
    fun phoneBegin(c: Canvas, cx: Float, cy: Float, pw: Float, ph: Float, rotDeg: Float, a: Float = 1f): Int {
        val save = c.save()
        c.rotate(rotDeg, cx, cy)
        rect.set(cx - pw / 2f, cy - ph / 2f, cx + pw / 2f, cy + ph / 2f)
        fill.color = alpha(BLACK, 0.35f * a)
        rect.offset(0f, ph * 0.05f)
        c.drawRoundRect(rect, ph * 0.16f, ph * 0.16f, fill)
        rect.offset(0f, -ph * 0.05f)
        fill.color = alpha(BODY, a)
        c.drawRoundRect(rect, ph * 0.16f, ph * 0.16f, fill)
        stroke.color = alpha(BODY_RIM, a)
        stroke.strokeWidth = 1.4f * d
        c.drawRoundRect(rect, ph * 0.16f, ph * 0.16f, stroke)
        screen.set(rect.left + ph * 0.09f, rect.top + ph * 0.07f, rect.right - ph * 0.09f, rect.bottom - ph * 0.07f)
        fill.color = alpha(SCREEN, a)
        c.drawRoundRect(screen, ph * 0.06f, ph * 0.06f, fill)
        fill.color = alpha(0xFF151C26.toInt(), a)
        c.drawCircle(rect.left + ph * 0.045f, cy, ph * 0.02f, fill)
        return save
    }

    /** Tiny touch controls on a device screen (D-pad left, face buttons right). */
    fun miniOverlay(c: Canvas, r: RectF, a: Float, press: Int = -1, pressAmt: Float = 0f) {
        val s = r.height()
        dpad(c, r.left + s * 0.3f, r.top + s * 0.55f, s * 0.17f, a * 0.9f)
        val g = s * 0.16f
        val cx = r.right - s * 0.3f
        val cy = r.top + s * 0.55f
        for (k in 0 until 4) {
            faceButton(c, faceX(k, cx, g), faceY(k, cy, g), s * 0.085f, k, a * 0.9f, if (k == press) pressAmt else 0f)
        }
    }

    /** A dark-blue game picture inside a device screen: dusk sky over a ground line. */
    fun miniGame(c: Canvas, r: RectF, a: Float) {
        fill.color = alpha(0xFF1E2E44.toInt(), a)
        c.drawRect(r.left, r.top, r.right, r.top + r.height() * 0.62f, fill)
        fill.color = alpha(0xFFF2A65A.toInt(), a * 0.85f)
        c.drawCircle(r.left + r.width() * 0.3f, r.top + r.height() * 0.5f, r.height() * 0.12f, fill)
        fill.color = alpha(0xFF2B3A2C.toInt(), a)
        c.drawRect(r.left, r.top + r.height() * 0.62f, r.right, r.bottom, fill)
    }

    private fun buildPad() {
        val p = padPath
        p.reset()
        p.moveTo(-0.62f, -0.42f)
        p.lineTo(0.62f, -0.42f)
        p.cubicTo(0.95f, -0.42f, 1.08f, -0.3f, 1.1f, -0.05f)
        p.cubicTo(1.14f, 0.3f, 1.12f, 0.64f, 0.92f, 0.73f)
        p.cubicTo(0.77f, 0.8f, 0.62f, 0.72f, 0.55f, 0.5f)
        p.cubicTo(0.48f, 0.3f, 0.35f, 0.22f, 0f, 0.22f)
        p.cubicTo(-0.35f, 0.22f, -0.48f, 0.3f, -0.55f, 0.5f)
        p.cubicTo(-0.62f, 0.72f, -0.77f, 0.8f, -0.92f, 0.73f)
        p.cubicTo(-1.12f, 0.64f, -1.14f, 0.3f, -1.1f, -0.05f)
        p.cubicTo(-1.08f, -0.3f, -0.95f, -0.42f, -0.62f, -0.42f)
        p.close()
    }

    /**
     * A DualShock-style gamepad centred on (cx, cy), [s] = half its width / 1.1. Highlights come from
     * [padFace], [padSelect], [padR1] and the light bar from [padAccent]; they are reset afterwards.
     */
    fun gamepad(c: Canvas, cx: Float, cy: Float, s: Float, a: Float = 1f) {
        if (padPath.isEmpty) buildPad()
        // Shoulders peeking out on top.
        fill.color = alpha(0xFF20262F.toInt(), a)
        rect.set(cx - 0.86f * s, cy - 0.52f * s, cx - 0.4f * s, cy - 0.36f * s)
        c.drawRoundRect(rect, 0.06f * s, 0.06f * s, fill)
        rect.set(cx + 0.4f * s, cy - 0.52f * s, cx + 0.86f * s, cy - 0.36f * s)
        if (padR1 > 0f) {
            fill.color = alpha(TEAL, a * (0.4f + 0.6f * padR1))
            glow(c, rect.centerX(), rect.centerY(), 0.2f * s, TEAL, padR1 * a)
            fill.color = alpha(mixColor(0xFF20262F.toInt(), TEAL, padR1), a)
        }
        c.drawRoundRect(rect, 0.06f * s, 0.06f * s, fill)

        c.save()
        c.translate(cx, cy)
        c.scale(s, s)
        fill.color = alpha(BLACK, 0.3f * a)
        c.translate(0f, 0.05f)
        c.drawPath(padPath, fill)
        c.translate(0f, -0.05f)
        fill.color = alpha(BODY, a)
        c.drawPath(padPath, fill)
        stroke.color = alpha(BODY_RIM, a)
        stroke.strokeWidth = 1.4f * d / s
        c.drawPath(padPath, stroke)
        c.restore()

        // Light bar.
        rect.set(cx - 0.22f * s, cy - 0.36f * s, cx + 0.22f * s, cy - 0.3f * s)
        fill.color = alpha(padAccent, a * 0.9f)
        c.drawRoundRect(rect, 0.03f * s, 0.03f * s, fill)
        // D-pad, face buttons, sticks, select / start.
        dpad(c, cx - 0.64f * s, cy - 0.06f * s, 0.17f * s, a)
        val g = 0.15f * s
        for (k in 0 until 4) {
            faceButton(c, faceX(k, cx + 0.64f * s, g), faceY(k, cy - 0.06f * s, g), 0.075f * s, k, a, if (k == padFace) padFacePress else 0f)
        }
        stick(c, cx - 0.3f * s, cy + 0.2f * s, 0.15f * s, 0f, 0f, a, physical = true)
        stick(c, cx + 0.3f * s, cy + 0.2f * s, 0.15f * s, 0f, 0f, a, physical = true)
        rect.set(cx - 0.24f * s, cy - 0.17f * s, cx - 0.1f * s, cy - 0.12f * s)
        if (padSelect > 0f) glow(c, rect.centerX(), rect.centerY(), 0.08f * s, TEAL, padSelect * a)
        fill.color = alpha(mixColor(0xFF161A21.toInt(), TEAL, padSelect), a)
        c.drawRoundRect(rect, 0.025f * s, 0.025f * s, fill)
        rect.set(cx + 0.1f * s, cy - 0.17f * s, cx + 0.24f * s, cy - 0.12f * s)
        fill.color = alpha(0xFF161A21.toInt(), a)
        c.drawRoundRect(rect, 0.025f * s, 0.025f * s, fill)
        padFace = -1; padFacePress = 0f; padSelect = 0f; padR1 = 0f; padAccent = TEAL
    }

    /** A handheld with built-in controls either side of its screen; [s] is half its height. */
    fun handheld(c: Canvas, cx: Float, cy: Float, s: Float, a: Float = 1f, game: Boolean = true) {
        rect.set(cx - 2.3f * s, cy - s, cx + 2.3f * s, cy + s)
        fill.color = alpha(BLACK, 0.3f * a)
        rect.offset(0f, 0.1f * s)
        c.drawRoundRect(rect, 0.6f * s, 0.6f * s, fill)
        rect.offset(0f, -0.1f * s)
        fill.color = alpha(BODY, a)
        c.drawRoundRect(rect, 0.6f * s, 0.6f * s, fill)
        stroke.color = alpha(BODY_RIM, a)
        stroke.strokeWidth = 1.4f * d
        c.drawRoundRect(rect, 0.6f * s, 0.6f * s, stroke)
        screen.set(cx - 1.3f * s, cy - 0.78f * s, cx + 1.3f * s, cy + 0.78f * s)
        fill.color = alpha(SCREEN, a)
        c.drawRoundRect(screen, 0.08f * s, 0.08f * s, fill)
        if (game) {
            c.save()
            c.clipRect(screen)
            miniGame(c, screen, a * 0.9f)
            c.restore()
        }
        dpad(c, cx - 1.8f * s, cy - 0.3f * s, 0.27f * s, a)
        stick(c, cx - 1.8f * s, cy + 0.45f * s, 0.26f * s, 0f, 0f, a, physical = true)
        val g = 0.24f * s
        for (k in 0 until 4) faceButton(c, faceX(k, cx + 1.8f * s, g), faceY(k, cy - 0.3f * s, g), 0.12f * s, k, a)
        stick(c, cx + 1.8f * s, cy + 0.45f * s, 0.26f * s, 0f, 0f, a, physical = true)
    }

    /** A TV with a game on it; leaves its picture rectangle in [screen]. */
    fun tv(c: Canvas, cx: Float, cy: Float, tw: Float, th: Float, a: Float = 1f) {
        stroke.color = alpha(BODY_RIM, a)
        stroke.strokeWidth = 2f * d
        c.drawLine(cx, cy + th / 2f, cx, cy + th / 2f + th * 0.12f, stroke)
        c.drawLine(cx - tw * 0.16f, cy + th / 2f + th * 0.12f, cx + tw * 0.16f, cy + th / 2f + th * 0.12f, stroke)
        rect.set(cx - tw / 2f, cy - th / 2f, cx + tw / 2f, cy + th / 2f)
        fill.color = alpha(0xFF1A1F27.toInt(), a)
        c.drawRoundRect(rect, th * 0.06f, th * 0.06f, fill)
        stroke.strokeWidth = 1.4f * d
        c.drawRoundRect(rect, th * 0.06f, th * 0.06f, stroke)
        screen.set(rect.left + th * 0.05f, rect.top + th * 0.05f, rect.right - th * 0.05f, rect.bottom - th * 0.05f)
        c.save()
        c.clipRect(screen)
        miniGame(c, screen, a)
        c.restore()
    }

    /** Vibration arcs either side of a device centred on (cx, cy); [halfW] is half its width. */
    fun buzz(c: Canvas, cx: Float, cy: Float, halfW: Float, size: Float, amt: Float, t: Float, color: Int = AMBER) {
        if (amt <= 0.02f) return
        stroke.strokeWidth = 2.2f * d
        for (i in 0 until 3) {
            val p = frac(t * 2.4f + i / 3f)
            val off = halfW + size * (0.15f + p * 0.9f)
            val ry = size * (0.45f + 0.35f * amt) * (0.7f + 0.3f * p)
            stroke.color = alpha(color, amt.coerceAtMost(1f) * (1f - p) * 0.95f)
            rect.set(cx - off - ry * 0.5f, cy - ry, cx - off + ry * 0.5f, cy + ry)
            c.drawArc(rect, 130f, 100f, false, stroke)
            rect.set(cx + off - ry * 0.5f, cy - ry, cx + off + ry * 0.5f, cy + ry)
            c.drawArc(rect, -50f, 100f, false, stroke)
        }
    }

    /** A player number in a glowing disc. */
    fun badge(c: Canvas, cx: Float, cy: Float, r: Float, n: Int, color: Int, a: Float = 1f) {
        glow(c, cx, cy, r, color, 0.7f * a)
        fill.color = alpha(color, a)
        c.drawCircle(cx, cy, r, fill)
        label(c, NUM[n], cx, cy, r * 1.25f, alpha(0xFF0B1118.toInt(), a))
    }

    /** ⊘: something is ignored or switched off. */
    fun ban(c: Canvas, cx: Float, cy: Float, r: Float, color: Int = RED, a: Float = 1f) {
        fill.color = alpha(0xFF0E151F.toInt(), 0.85f * a)
        c.drawCircle(cx, cy, r, fill)
        stroke.color = alpha(color, a)
        stroke.strokeWidth = max(1.6f * d, r * 0.16f)
        c.drawCircle(cx, cy, r * 0.8f, stroke)
        c.drawLine(cx - r * 0.56f, cy + r * 0.56f, cx + r * 0.56f, cy - r * 0.56f, stroke)
    }

    /** A check mark in a disc. */
    fun check(c: Canvas, cx: Float, cy: Float, r: Float, color: Int = GREEN, a: Float = 1f) {
        glow(c, cx, cy, r, color, 0.6f * a)
        fill.color = alpha(color, a)
        c.drawCircle(cx, cy, r, fill)
        stroke.color = alpha(0xFF0B1118.toInt(), a)
        stroke.strokeWidth = max(1.6f * d, r * 0.2f)
        c.drawLine(cx - r * 0.45f, cy, cx - r * 0.1f, cy + r * 0.35f, stroke)
        c.drawLine(cx - r * 0.1f, cy + r * 0.35f, cx + r * 0.48f, cy - r * 0.35f, stroke)
    }

    fun arrow(c: Canvas, x1: Float, y1: Float, x2: Float, y2: Float, color: Int, width: Float) {
        val len = hypot(x2 - x1, y2 - y1)
        if (len < 1f) return
        val ux = (x2 - x1) / len
        val uy = (y2 - y1) / len
        val head = width * 2.6f
        stroke.color = color
        stroke.strokeWidth = width
        c.drawLine(x1, y1, x2 - ux * head, y2 - uy * head, stroke)
        arrowHead(c, x2 - ux * head * 0.6f, y2 - uy * head * 0.6f, head, Math.toDegrees(atan2(uy, ux).toDouble()).toFloat(), color)
    }

    /** An aiming reticle. */
    fun reticle(c: Canvas, x: Float, y: Float, r: Float, color: Int, a: Float = 1f) {
        glow(c, x, y, r * 0.5f, color, 0.5f * a)
        stroke.color = alpha(color, a)
        stroke.strokeWidth = max(1.6f * d, r * 0.12f)
        c.drawCircle(x, y, r * 0.62f, stroke)
        c.drawLine(x - r, y, x - r * 0.38f, y, stroke)
        c.drawLine(x + r * 0.38f, y, x + r, y, stroke)
        c.drawLine(x, y - r, x, y - r * 0.38f, stroke)
        c.drawLine(x, y + r * 0.38f, x, y + r, stroke)
        fill.color = alpha(color, a)
        c.drawCircle(x, y, r * 0.1f, fill)
    }

    /** Small line icons for menus, inputs and actions. */
    fun icon(c: Canvas, kind: Int, cx: Float, cy: Float, s: Float, color: Int, a: Float = 1f) {
        val col = alpha(color, a)
        stroke.color = col
        stroke.strokeWidth = max(1.3f * d, s * 0.14f)
        fill.color = col
        when (kind) {
            ICON_SAVE -> {
                rect.set(cx - s * 0.7f, cy - s * 0.7f, cx + s * 0.7f, cy + s * 0.7f)
                c.drawRoundRect(rect, s * 0.14f, s * 0.14f, stroke)
                rect.set(cx - s * 0.36f, cy - s * 0.7f, cx + s * 0.3f, cy - s * 0.25f)
                c.drawRect(rect, stroke)
                rect.set(cx - s * 0.42f, cy + s * 0.1f, cx + s * 0.42f, cy + s * 0.7f)
                c.drawRect(rect, fill)
            }
            ICON_LOAD -> {
                rect.set(cx - s * 0.62f, cy - s * 0.62f, cx + s * 0.62f, cy + s * 0.62f)
                c.drawArc(rect, -60f, 290f, false, stroke)
                arrowHead(c, cx + s * 0.32f, cy - s * 0.56f, s * 0.32f, 20f, col)
            }
            ICON_FF -> {
                arrowHead(c, cx - s * 0.28f, cy, s * 0.55f, 0f, col)
                arrowHead(c, cx + s * 0.38f, cy, s * 0.55f, 0f, col)
            }
            ICON_SHOT -> {
                rect.set(cx - s * 0.75f, cy - s * 0.42f, cx + s * 0.75f, cy + s * 0.6f)
                c.drawRoundRect(rect, s * 0.16f, s * 0.16f, stroke)
                rect.set(cx - s * 0.3f, cy - s * 0.62f, cx + s * 0.3f, cy - s * 0.42f)
                c.drawRect(rect, fill)
                c.drawCircle(cx, cy + s * 0.08f, s * 0.28f, stroke)
            }
            ICON_MENU -> {
                c.drawLine(cx - s * 0.6f, cy - s * 0.45f, cx + s * 0.6f, cy - s * 0.45f, stroke)
                c.drawLine(cx - s * 0.6f, cy, cx + s * 0.6f, cy, stroke)
                c.drawLine(cx - s * 0.6f, cy + s * 0.45f, cx + s * 0.6f, cy + s * 0.45f, stroke)
            }
            ICON_PLAY -> arrowHead(c, cx + s * 0.12f, cy, s * 0.7f, 0f, col)
            ICON_TOUCH -> {
                // A phone held sideways with a tap ripple on its screen.
                rect.set(cx - s * 0.95f, cy - s * 0.55f, cx + s * 0.95f, cy + s * 0.55f)
                c.drawRoundRect(rect, s * 0.2f, s * 0.2f, stroke)
                c.drawCircle(cx + s * 0.25f, cy, s * 0.16f, fill)
                c.drawCircle(cx + s * 0.25f, cy, s * 0.34f, stroke)
            }
            ICON_KEYS -> {
                rect.set(cx - s * 0.85f, cy - s * 0.5f, cx + s * 0.85f, cy + s * 0.5f)
                c.drawRoundRect(rect, s * 0.14f, s * 0.14f, stroke)
                for (row in 0 until 2) for (k in 0 until 4) {
                    c.drawCircle(cx - s * 0.48f + k * s * 0.32f, cy - s * 0.18f + row * s * 0.3f, s * 0.06f, fill)
                }
                c.drawLine(cx - s * 0.35f, cy + s * 0.32f, cx + s * 0.35f, cy + s * 0.32f, stroke)
            }
            ICON_USB -> {
                c.drawLine(cx, cy - s * 0.75f, cx, cy + s * 0.5f, stroke)
                c.drawCircle(cx, cy + s * 0.62f, s * 0.16f, fill)
                c.drawLine(cx, cy + s * 0.1f, cx - s * 0.42f, cy - s * 0.2f, stroke)
                c.drawLine(cx, cy + s * 0.25f, cx + s * 0.42f, cy - s * 0.05f, stroke)
                c.drawCircle(cx - s * 0.42f, cy - s * 0.28f, s * 0.12f, fill)
                rect.set(cx + s * 0.32f, cy - s * 0.25f, cx + s * 0.52f, cy - s * 0.05f)
                c.drawRect(rect, fill)
                arrowHead(c, cx, cy - s * 0.78f, s * 0.24f, -90f, col)
            }
            ICON_STEPS -> {
                rect.set(cx - s * 0.6f, cy - s * 0.1f, cx - s * 0.15f, cy + s * 0.7f)
                c.drawOval(rect, fill)
                rect.set(cx + s * 0.1f, cy - s * 0.75f, cx + s * 0.55f, cy + s * 0.05f)
                c.drawOval(rect, fill)
            }
            ICON_RETICLE -> reticle(c, cx, cy, s * 0.8f, color, a)
            ICON_GAUGE -> {
                rect.set(cx - s * 0.75f, cy - s * 0.6f, cx + s * 0.75f, cy + s * 0.9f)
                c.drawArc(rect, 180f, 180f, false, stroke)
                c.drawLine(cx, cy + s * 0.15f, cx + s * 0.45f, cy - s * 0.3f, stroke)
                c.drawCircle(cx, cy + s * 0.15f, s * 0.12f, fill)
            }
        }
    }

    /** A rounded dark card used for fields, menus and panels. */
    fun card(c: Canvas, l: Float, t: Float, r: Float, b: Float, radius: Float, a: Float = 1f, rim: Int = WHITE) {
        rect.set(l, t, r, b)
        fill.color = alpha(0xFF0E151F.toInt(), 0.86f * a)
        c.drawRoundRect(rect, radius, radius, fill)
        stroke.color = alpha(rim, 0.16f * a)
        stroke.strokeWidth = 1.2f * d
        c.drawRoundRect(rect, radius, radius, stroke)
    }

    /**
     * A response graph in (l, t, r, b): faint grid, the linear reference, [curve] and a dot that rides it at [x].
     * Returns the curve's output at [x].
     */
    fun graph(c: Canvas, l: Float, t: Float, r: Float, b: Float, curve: Curve, x: Float, color: Int): Float {
        card(c, l, t, r, b, (b - t) * 0.06f)
        val pad = (b - t) * 0.08f
        val gl = l + pad
        val gt = t + pad
        val gr = r - pad
        val gb = b - pad
        stroke.strokeWidth = 1f * d
        stroke.color = 0x14FFFFFF
        for (i in 1 until 4) {
            val gx = gl + (gr - gl) * i / 4f
            val gy = gt + (gb - gt) * i / 4f
            c.drawLine(gx, gt, gx, gb, stroke)
            c.drawLine(gl, gy, gr, gy, stroke)
        }
        stroke.color = 0x55FFFFFF
        stroke.strokeWidth = 1.4f * d
        c.drawLine(gl, gb, gr, gb, stroke)
        c.drawLine(gl, gt, gl, gb, stroke)
        stroke.pathEffect = dashed()
        stroke.color = 0x38FFFFFF
        c.drawLine(gl, gb, gr, gt, stroke)
        stroke.pathEffect = null

        path.reset()
        val n = 48
        for (i in 0..n) {
            val xv = i / n.toFloat()
            val px = gl + xv * (gr - gl)
            val py = gb - curve.y(xv).coerceIn(0f, 1f) * (gb - gt)
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        stroke.color = alpha(color, 0.25f)
        stroke.strokeWidth = 6f * d
        c.drawPath(path, stroke)
        stroke.color = color
        stroke.strokeWidth = 2.4f * d
        c.drawPath(path, stroke)

        val y = curve.y(x).coerceIn(0f, 1f)
        val px = gl + x * (gr - gl)
        val py = gb - y * (gb - gt)
        stroke.pathEffect = dashed()
        stroke.color = 0x55FFFFFF
        stroke.strokeWidth = 1.2f * d
        c.drawLine(px, gb, px, py, stroke)
        c.drawLine(gl, py, px, py, stroke)
        stroke.pathEffect = null
        glow(c, px, py, 5f * d, color, 1f)
        fill.color = WHITE
        c.drawCircle(px, py, 3.6f * d, fill)
        graphLeft = gl; graphTop = gt; graphRight = gr; graphBottom = gb
        return y
    }

    /** Inner plot area of the last [graph]. */
    var graphLeft = 0f
    var graphTop = 0f
    var graphRight = 0f
    var graphBottom = 0f

    fun mixColor(a: Int, b: Int, f: Float): Int = MiniScene.mix(a, b, f)
}
