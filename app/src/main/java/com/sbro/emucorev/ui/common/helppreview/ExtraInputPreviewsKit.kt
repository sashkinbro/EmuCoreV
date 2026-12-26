// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.Path
import kotlin.math.max

/**
 * Drawing kit of the extra input previews: the output field, game markers, a mouse, a keyboard, a phone seen
 * edge-on, the menu handle on either screen edge, a lock, a pointer, a globe, a game disc and the links of
 * the swap diagrams. Builds on [Ck] and reuses its paints, so drawing a frame allocates nothing.
 */
internal object Xi {
    val opts = SceneOptions()
    val look = OverlayLook()
    private val linkPath = Path()
    private val bodyPath = Path()
    private val shapePath = Path()

    /** "0%" … "100%", so value tags need no string building per frame. */
    val PCT = Array(101) { "$it%" }

    const val KEY_UP = 0
    const val KEY_RIGHT = 1
    const val KEY_DOWN = 2
    const val KEY_LEFT = 3
    const val KEY_SPACE = 4

    /** Centres of the last mouse's buttons. */
    var btnLX = 0f
    var btnRX = 0f
    var btnY = 0f

    // Layout of the last keyboard, for [keyX] / [keyY].
    private var kbCX = 0f
    private var kbCY = 0f
    private var kbU = 0f

    /** The output square: a dark card with a centre cross and the full-tilt circle. */
    fun field(c: Canvas, fx: Float, fy: Float, half: Float) {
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
    fun marker(c: Canvas, x: Float, y: Float, s: Float, aim: Boolean, color: Int, a: Float = 1f) {
        if (aim) {
            Ck.reticle(c, x, y, s, color, a)
        } else {
            Ck.glow(c, x, y, s * 0.6f, color, a)
            Ck.fill.color = Ck.alpha(color, a)
            c.drawCircle(x, y, s * 0.45f, Ck.fill)
            Ck.fill.color = Ck.alpha(0xCCFFFFFF.toInt(), a)
            c.drawCircle(x - s * 0.12f, y - s * 0.12f, s * 0.16f, Ck.fill)
        }
    }

    private fun bez(a: Float, b: Float, c: Float, d: Float, u: Float): Float {
        val v = 1f - u
        return v * v * v * a + 3f * v * v * u * b + 3f * v * u * u * c + u * u * u * d
    }

    /**
     * A soft S-curve from (x1, y1) to (x2, y2) ending in an arrow head; [lit] 0..1 colours it in [color] and
     * sends a dot along it.
     */
    fun link(c: Canvas, x1: Float, y1: Float, x2: Float, y2: Float, color: Int, lit: Float, t: Float) {
        val mx = (x1 + x2) / 2f
        linkPath.reset()
        linkPath.moveTo(x1, y1)
        linkPath.cubicTo(mx, y1, mx, y2, x2, y2)
        Ck.stroke.color = 0x2EFFFFFF
        Ck.stroke.strokeWidth = 2f * Ck.d
        c.drawPath(linkPath, Ck.stroke)
        if (lit > 0.01f) {
            Ck.stroke.color = Ck.alpha(color, 0.22f * lit)
            Ck.stroke.strokeWidth = 7f * Ck.d
            c.drawPath(linkPath, Ck.stroke)
            Ck.stroke.color = Ck.alpha(color, lit)
            Ck.stroke.strokeWidth = 2.6f * Ck.d
            c.drawPath(linkPath, Ck.stroke)
            val u = Ck.frac(t * 1.3f)
            val px = bez(x1, mx, mx, x2, u)
            val py = bez(y1, y1, y2, y2, u)
            Ck.glow(c, px, py, 3.5f * Ck.d, color, lit)
            Ck.fill.color = Ck.alpha(Ck.WHITE, lit)
            c.drawCircle(px, py, 2.6f * Ck.d, Ck.fill)
        }
        Ck.arrowHead(c, x2, y2, 5f * Ck.d, 0f, if (lit > 0.01f) Ck.alpha(color, max(0.45f, lit)) else 0x55FFFFFF)
    }

    /** ⇅ in a small disc: two things trade places. */
    fun swapBadge(c: Canvas, x: Float, y: Float, r: Float, color: Int = Ck.AMBER) {
        Ck.glow(c, x, y, r, color, 0.6f)
        Ck.fill.color = 0xF00E151F.toInt()
        c.drawCircle(x, y, r, Ck.fill)
        Ck.stroke.color = Ck.alpha(color, 0.9f)
        Ck.stroke.strokeWidth = 1.6f * Ck.d
        c.drawCircle(x, y, r, Ck.stroke)
        Ck.stroke.strokeWidth = max(1.4f * Ck.d, r * 0.13f)
        val dx = r * 0.28f
        c.drawLine(x - dx, y + r * 0.42f, x - dx, y - r * 0.2f, Ck.stroke)
        Ck.arrowHead(c, x - dx, y - r * 0.32f, r * 0.24f, -90f, color)
        c.drawLine(x + dx, y - r * 0.42f, x + dx, y + r * 0.2f, Ck.stroke)
        Ck.arrowHead(c, x + dx, y + r * 0.32f, r * 0.24f, 90f, color)
    }

    /**
     * A mouse seen from above, centred on (cx, cy); [s] is half its height. [left] / [right] light the buttons in
     * [leftColor] / [rightColor], [wheel] lights the wheel and [roll] scrolls its ridges. Leaves the button
     * centres in [btnLX], [btnRX] and [btnY].
     */
    fun mouse(
        c: Canvas, cx: Float, cy: Float, s: Float,
        left: Float = 0f, right: Float = 0f, wheel: Float = 0f, roll: Float = 0f,
        leftColor: Int = Ck.TEAL, rightColor: Int = Ck.TEAL, a: Float = 1f
    ) {
        val hw = s * 0.64f
        Ck.rect.set(cx - hw, cy - s, cx + hw, cy + s)
        bodyPath.reset()
        bodyPath.addRoundRect(Ck.rect, hw, hw * 1.1f, Path.Direction.CW)
        c.save()
        c.translate(0f, s * 0.07f)
        Ck.fill.color = Ck.alpha(Ck.BLACK, 0.35f * a)
        c.drawPath(bodyPath, Ck.fill)
        c.restore()
        Ck.fill.color = Ck.alpha(0xFF3B4454.toInt(), a)
        c.drawPath(bodyPath, Ck.fill)
        val split = cy - s * 0.12f
        c.save()
        c.clipPath(bodyPath)
        if (left > 0.01f) {
            Ck.fill.color = Ck.alpha(leftColor, 0.5f * left * a)
            c.drawRect(cx - hw, cy - s, cx, split, Ck.fill)
        }
        if (right > 0.01f) {
            Ck.fill.color = Ck.alpha(rightColor, 0.5f * right * a)
            c.drawRect(cx, cy - s, cx + hw, split, Ck.fill)
        }
        Ck.fill.color = Ck.alpha(Ck.WHITE, 0.05f * a)
        c.drawRect(cx - hw, split, cx + hw, cy + s, Ck.fill)
        c.restore()
        Ck.stroke.color = Ck.alpha(Ck.WHITE, 0.45f * a)
        Ck.stroke.strokeWidth = 1.3f * Ck.d
        c.drawPath(bodyPath, Ck.stroke)
        c.drawLine(cx, cy - s, cx, split, Ck.stroke)
        c.drawLine(cx - hw, split, cx + hw, split, Ck.stroke)
        // The wheel, with ridges that roll.
        val ww = s * 0.12f
        val wt = cy - s * 0.8f
        val wb = cy - s * 0.34f
        Ck.rect.set(cx - ww, wt, cx + ww, wb)
        if (wheel > 0.01f) Ck.glow(c, cx, (wt + wb) / 2f, s * 0.2f, Ck.TEAL, wheel * a)
        Ck.fill.color = Ck.alpha(Ck.mixColor(0xFF1A1F27.toInt(), 0xFF2E6E69.toInt(), wheel), a)
        c.drawRoundRect(Ck.rect, ww, ww, Ck.fill)
        Ck.stroke.color = Ck.alpha(if (wheel > 0.01f) Ck.TEAL else Ck.WHITE, a * (0.45f + 0.5f * wheel))
        c.drawRoundRect(Ck.rect, ww, ww, Ck.stroke)
        c.save()
        c.clipRect(Ck.rect)
        Ck.stroke.color = Ck.alpha(Ck.WHITE, 0.35f * a)
        Ck.stroke.strokeWidth = 1f * Ck.d
        val step = (wb - wt) / 3f
        val off = Ck.frac(roll)
        for (i in -1..3) {
            val y = wt + (i + off) * step
            c.drawLine(cx - ww * 0.6f, y, cx + ww * 0.6f, y, Ck.stroke)
        }
        c.restore()
        btnLX = cx - hw * 0.52f
        btnRX = cx + hw * 0.52f
        btnY = cy - s * 0.52f
    }

    /** A mouse pad: a dark card. */
    fun pad(c: Canvas, cx: Float, cy: Float, r: Float) {
        Ck.card(c, cx - r, cy - r, cx + r, cy + r, r * 0.16f)
    }

    /**
     * A small keyboard centred on (cx, cy), [kw] wide: three rows of keys, a space bar and an arrow cluster.
     * [lit] (a KEY_ code, or -1) is pressed by [press].
     */
    fun keyboard(c: Canvas, cx: Float, cy: Float, kw: Float, lit: Int, press: Float, a: Float = 1f, litColor: Int = Ck.TEAL) {
        val u = kw / 11.4f
        kbCX = cx; kbCY = cy; kbU = u
        Ck.rect.set(cx - kw / 2f, cy - 2.45f * u, cx + kw / 2f, cy + 2.45f * u)
        Ck.fill.color = Ck.alpha(Ck.BLACK, 0.3f * a)
        Ck.rect.offset(0f, u * 0.25f)
        c.drawRoundRect(Ck.rect, u * 0.5f, u * 0.5f, Ck.fill)
        Ck.rect.offset(0f, -u * 0.25f)
        Ck.fill.color = Ck.alpha(Ck.BODY, a)
        c.drawRoundRect(Ck.rect, u * 0.5f, u * 0.5f, Ck.fill)
        Ck.stroke.color = Ck.alpha(Ck.BODY_RIM, a)
        Ck.stroke.strokeWidth = 1.4f * Ck.d
        c.drawRoundRect(Ck.rect, u * 0.5f, u * 0.5f, Ck.stroke)
        val ks = u * 0.42f
        for (row in 0 until 4) {
            for (col in 0 until 10) {
                val code = keyAt(row, col)
                if (code == SKIP) continue
                val x = cx - 5f * u + (col + 0.5f) * u
                val y = cy + (row - 1.5f) * 1.1f * u
                if (code == KEY_SPACE) {
                    Ck.rect.set(x - ks, y - ks, cx - 5f * u + 5.5f * u + ks, y + ks)
                } else {
                    Ck.rect.set(x - ks, y - ks, x + ks, y + ks)
                }
                val on = if (code == lit) press else 0f
                if (on > 0.01f) Ck.glow(c, Ck.rect.centerX(), y, ks * 1.2f, litColor, on * a)
                Ck.fill.color = Ck.alpha(Ck.mixColor(0xFF161B23.toInt(), litColor, on * 0.6f), a)
                c.drawRoundRect(Ck.rect, ks * 0.3f, ks * 0.3f, Ck.fill)
                Ck.stroke.color = Ck.alpha(if (on > 0.01f) litColor else Ck.WHITE, a * (0.18f + 0.6f * on))
                Ck.stroke.strokeWidth = 1f * Ck.d
                c.drawRoundRect(Ck.rect, ks * 0.3f, ks * 0.3f, Ck.stroke)
                if (code in KEY_UP..KEY_LEFT) {
                    Ck.arrowHead(c, x, y, ks * 0.5f, code * 90f - 90f, Ck.alpha(if (on > 0.01f) Ck.WHITE else Ck.INK, a * 0.85f))
                }
            }
        }
    }

    private const val SKIP = -2
    private const val PLAIN = -1

    private fun keyAt(row: Int, col: Int): Int = when (row) {
        2 -> when (col) { 8 -> KEY_UP; 7, 9 -> SKIP; else -> PLAIN }
        3 -> when (col) { 2 -> KEY_SPACE; 3, 4, 5 -> SKIP; 7 -> KEY_LEFT; 8 -> KEY_DOWN; 9 -> KEY_RIGHT; else -> PLAIN }
        else -> PLAIN
    }

    /** Centre of a key of the last [keyboard]. */
    fun keyX(code: Int): Float {
        val col = when (code) { KEY_UP, KEY_DOWN -> 8f; KEY_LEFT -> 7f; KEY_RIGHT -> 9f; else -> 3.5f }
        return kbCX - 5f * kbU + (col + 0.5f) * kbU
    }

    fun keyY(code: Int): Float = kbCY + ((if (code == KEY_UP) 2 else 3) - 1.5f) * 1.1f * kbU

    /** A phone seen edge-on, from its side, tilted by [deg]; the teal line is its screen glass, facing up. */
    fun phoneEdge(c: Canvas, cx: Float, cy: Float, len: Float, deg: Float, a: Float = 1f) {
        c.save()
        c.rotate(deg, cx, cy)
        val th = len * 0.1f
        Ck.rect.set(cx - len / 2f, cy - th / 2f, cx + len / 2f, cy + th / 2f)
        Ck.fill.color = Ck.alpha(Ck.BODY, a)
        c.drawRoundRect(Ck.rect, th / 2f, th / 2f, Ck.fill)
        Ck.stroke.color = Ck.alpha(Ck.BODY_RIM, a)
        Ck.stroke.strokeWidth = 1.4f * Ck.d
        c.drawRoundRect(Ck.rect, th / 2f, th / 2f, Ck.stroke)
        Ck.stroke.color = Ck.alpha(Ck.TEAL, 0.85f * a)
        Ck.stroke.strokeWidth = 2.2f * Ck.d
        c.drawLine(cx - len * 0.42f, cy - th / 2f, cx + len * 0.42f, cy - th / 2f, Ck.stroke)
        // Side buttons.
        Ck.fill.color = Ck.alpha(Ck.BODY_RIM, a)
        Ck.rect.set(cx + len * 0.12f, cy + th / 2f - 1f, cx + len * 0.26f, cy + th / 2f + th * 0.3f)
        c.drawRoundRect(Ck.rect, th * 0.15f, th * 0.15f, Ck.fill)
        c.restore()
    }

    /** The menu handle on the right screen edge at x, or mirrored onto the left one; [k] scales it, [a] is its opacity. */
    fun handle(c: Canvas, x: Float, cy: Float, h: Float, a: Float, left: Boolean, k: Float = 1f) {
        val hw = h * 0.035f * k
        val hh = h * 0.16f * k
        if (left) Ck.rect.set(x - hw * 0.6f, cy - hh, x + hw, cy + hh) else Ck.rect.set(x - hw, cy - hh, x + hw * 0.6f, cy + hh)
        Ck.fill.color = Ck.alpha(Ck.WHITE, 0.5f * a)
        c.drawRoundRect(Ck.rect, hw, hw, Ck.fill)
        Ck.stroke.color = Ck.alpha(Ck.WHITE, 0.85f * a)
        Ck.stroke.strokeWidth = 1.2f * Ck.d
        c.drawRoundRect(Ck.rect, hw, hw, Ck.stroke)
        Ck.stroke.color = Ck.alpha(0xFF0E151F.toInt(), 0.7f * a)
        Ck.stroke.strokeWidth = 1.8f * Ck.d
        val gx = if (left) x + hw * 0.2f else x - hw * 0.2f
        c.drawLine(gx, cy - hh * 0.35f, gx, cy + hh * 0.35f, Ck.stroke)
    }

    /** The quick-actions column sliding in from the right edge, or from the left one. */
    fun quickPanel(c: Canvas, w: Float, h: Float, open: Float, left: Boolean) {
        if (open <= 0.01f) return
        val pw = h * 0.16f
        val ph = h * 0.74f
        val x = if (left) h * 0.07f + pw * open - pw else w - h * 0.07f - pw * open
        val top = (h - ph) / 2f
        Ck.card(c, x, top, x + pw, top + ph, pw * 0.4f, open, Ck.TEAL)
        for (i in QUICK_ICONS.indices) {
            val iy = top + ph * (0.12f + i * 0.19f)
            Ck.icon(c, QUICK_ICONS[i], x + pw / 2f, iy, pw * 0.26f, if (i == 2) Ck.TEAL else Ck.INK, open)
        }
    }

    private val QUICK_ICONS = intArrayOf(Ck.ICON_SAVE, Ck.ICON_LOAD, Ck.ICON_FF, Ck.ICON_SHOT, Ck.ICON_MENU)

    /** A padlock. */
    fun lock(c: Canvas, cx: Float, cy: Float, s: Float, color: Int, a: Float = 1f) {
        Ck.stroke.color = Ck.alpha(color, a)
        Ck.stroke.strokeWidth = max(1.4f * Ck.d, s * 0.18f)
        Ck.rect.set(cx - s * 0.42f, cy - s * 0.85f, cx + s * 0.42f, cy + s * 0.05f)
        c.drawArc(Ck.rect, 180f, 180f, false, Ck.stroke)
        c.drawLine(cx - s * 0.42f, cy - s * 0.4f, cx - s * 0.42f, cy - s * 0.05f, Ck.stroke)
        c.drawLine(cx + s * 0.42f, cy - s * 0.4f, cx + s * 0.42f, cy - s * 0.05f, Ck.stroke)
        Ck.fill.color = Ck.alpha(color, a)
        Ck.rect.set(cx - s * 0.65f, cy - s * 0.1f, cx + s * 0.65f, cy + s * 0.8f)
        c.drawRoundRect(Ck.rect, s * 0.15f, s * 0.15f, Ck.fill)
        Ck.fill.color = Ck.alpha(0xFF0E151F.toInt(), a)
        c.drawCircle(cx, cy + s * 0.3f, s * 0.13f, Ck.fill)
    }

    /** The system mouse pointer with its tip at (x, y). */
    fun pointer(c: Canvas, x: Float, y: Float, s: Float, a: Float = 1f) {
        val p = shapePath
        p.reset()
        p.moveTo(x, y)
        p.lineTo(x, y + s)
        p.lineTo(x + s * 0.27f, y + s * 0.76f)
        p.lineTo(x + s * 0.46f, y + s * 1.16f)
        p.lineTo(x + s * 0.61f, y + s * 1.09f)
        p.lineTo(x + s * 0.42f, y + s * 0.7f)
        p.lineTo(x + s * 0.74f, y + s * 0.7f)
        p.close()
        Ck.fill.color = Ck.alpha(Ck.WHITE, a)
        c.drawPath(p, Ck.fill)
        Ck.stroke.color = Ck.alpha(Ck.BLACK, a)
        Ck.stroke.strokeWidth = max(1.2f * Ck.d, s * 0.06f)
        c.drawPath(p, Ck.stroke)
    }

    /** A wire globe: settings that apply to every game. */
    fun globe(c: Canvas, cx: Float, cy: Float, r: Float, color: Int, a: Float = 1f) {
        Ck.stroke.color = Ck.alpha(color, a)
        Ck.stroke.strokeWidth = max(1.3f * Ck.d, r * 0.12f)
        c.drawCircle(cx, cy, r, Ck.stroke)
        Ck.rect.set(cx - r * 0.45f, cy - r, cx + r * 0.45f, cy + r)
        c.drawOval(Ck.rect, Ck.stroke)
        c.drawLine(cx - r, cy, cx + r, cy, Ck.stroke)
        c.drawLine(cx - r * 0.86f, cy - r * 0.5f, cx + r * 0.86f, cy - r * 0.5f, Ck.stroke)
        c.drawLine(cx - r * 0.86f, cy + r * 0.5f, cx + r * 0.86f, cy + r * 0.5f, Ck.stroke)
    }

    /** A game disc; [glowK] rings it in [accent]. */
    fun disc(c: Canvas, cx: Float, cy: Float, r: Float, accent: Int, glowK: Float, a: Float = 1f) {
        Ck.glow(c, cx, cy, r, accent, glowK * a)
        Ck.fill.color = Ck.alpha(0xFF2A313D.toInt(), a)
        c.drawCircle(cx, cy, r, Ck.fill)
        Ck.stroke.strokeWidth = r * 0.08f
        Ck.stroke.color = Ck.alpha(0xFF8FB8D8.toInt(), 0.35f * a)
        Ck.rect.set(cx - r * 0.72f, cy - r * 0.72f, cx + r * 0.72f, cy + r * 0.72f)
        c.drawArc(Ck.rect, 200f, 70f, false, Ck.stroke)
        Ck.stroke.color = Ck.alpha(0xFFF2B27A.toInt(), 0.3f * a)
        c.drawArc(Ck.rect, 20f, 70f, false, Ck.stroke)
        Ck.fill.color = Ck.alpha(0xFF0B121B.toInt(), a)
        c.drawCircle(cx, cy, r * 0.22f, Ck.fill)
        Ck.stroke.strokeWidth = 1.4f * Ck.d
        Ck.stroke.color = Ck.alpha(if (glowK > 0.01f) accent else Ck.BODY_RIM, a * (0.6f + 0.4f * glowK))
        c.drawCircle(cx, cy, r, Ck.stroke)
        Ck.stroke.color = Ck.alpha(Ck.BODY_RIM, a)
        c.drawCircle(cx, cy, r * 0.36f, Ck.stroke)
    }

    /** A trigger seen from the side, pulled back by [travel] around its pivot at (x, y); [name] like "R2". */
    fun trigger(c: Canvas, x: Float, y: Float, s: Float, travel: Float, name: String) {
        Ck.rect.set(x - s * 0.55f, y - s * 0.32f, x + s * 0.5f, y + s * 0.04f)
        Ck.fill.color = Ck.BODY
        c.drawRoundRect(Ck.rect, s * 0.14f, s * 0.14f, Ck.fill)
        Ck.stroke.color = Ck.BODY_RIM
        Ck.stroke.strokeWidth = 1.4f * Ck.d
        c.drawRoundRect(Ck.rect, s * 0.14f, s * 0.14f, Ck.stroke)
        Ck.label(c, name, x - s * 0.02f, y - s * 0.14f, s * 0.17f, Ck.INK)
        c.save()
        c.rotate(-travel * 18f, x, y)
        val p = shapePath
        p.reset()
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
        Ck.stroke.color = Ck.alpha(Ck.BODY_RIM, 0.7f)
        for (i in 0 until 3) {
            val ry = y + s * (0.42f + i * 0.12f)
            c.drawLine(x - s * 0.26f, ry, x - s * 0.1f, ry + s * 0.03f, Ck.stroke)
        }
        c.restore()
    }

    /** A vertical travel gauge with an optional dead band at the bottom. */
    fun gauge(c: Canvas, cx: Float, top: Float, bottom: Float, width: Float, value: Float, dead: Float, color: Int) {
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

    /** A thumb's stick with its name on the cap (physical) or a fingertip on it (touch). */
    fun thumbStick(c: Canvas, x: Float, y: Float, r: Float, kx: Float, ky: Float, physical: Boolean, name: String?, active: Float = 1f) {
        Ck.stick(c, x, y, r, kx, ky, 1f, active = active, physical = physical)
        val kxp = Ck.knobX(x, r, kx)
        val kyp = Ck.knobY(y, r, ky)
        if (name != null) Ck.label(c, name, kxp, kyp, r * 0.3f, Ck.alpha(Ck.INK, 0.85f))
        if (!physical) Ck.finger(c, kxp, kyp, r * 0.42f, 1f)
    }
}
