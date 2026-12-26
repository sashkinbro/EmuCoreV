// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.RectF
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.BLACK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.INK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.PANEL
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.RED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.RIM
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.alpha
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.dot
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.fill
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.frac
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.line
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.mix
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rr
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rrStroke
import kotlin.math.abs
import kotlin.math.min
import kotlin.math.sin

/**
 * Small drawing helpers shared by the Vita-only previews (VitaPreviewsGraphics / VitaPreviewsSystem). They build
 * on [AudioAppKit], so the pictures match the other app-option drawings.
 */
internal object VitaKit {
    private val box = RectF()

    /** The backdrop and a landscape phone; the game area is [AudioAppKit.screen]. */
    fun landscape(c: Canvas, w: Float, h: Float, d: Float, scale: Float = 1f) {
        AudioAppKit.backdrop(c, w, h, d)
        AudioAppKit.phone(c, w / 2f, h * 0.5f, min(w * 0.86f, h * 1.86f) * scale, true)
    }

    /** The backdrop and a portrait phone; the display is [AudioAppKit.screen]. */
    fun portrait(c: Canvas, w: Float, h: Float, d: Float) {
        AudioAppKit.backdrop(c, w, h, d)
        AudioAppKit.phone(c, w / 2f, h * 0.5f, min(h * 0.9f, w * 1.9f), false)
    }

    /** A dark card with a thin outline; returns nothing, the card is also left in [AudioAppKit.rect]. */
    fun card(c: Canvas, l: Float, t: Float, r: Float, b: Float, d: Float) {
        rr(c, l, t, r, b, 8f * d, PANEL)
        rrStroke(c, l, t, r, b, 8f * d, 0xFF2B3748.toInt(), d)
        AudioAppKit.rect.set(l, t, r, b)
    }

    /**
     * A rolling frame-time graph inside the box. [heightOf] gives the bar height (0..1) for the frame with the
     * given running index; tall bars are drawn red, short ones green. A dashed line marks the frame budget.
     */
    inline fun frameGraph(
        c: Canvas, l: Float, t: Float, r: Float, b: Float, time: Float, d: Float, crossinline heightOf: (Int) -> Float
    ) {
        val n = 22
        val speed = 7f
        val step = (r - l) / n
        val shift = frac(time * speed)
        val first = (time * speed).toInt()
        val bw = step * 0.62f
        for (i in 0..n) {
            val idx = first - n + i
            val hh = (heightOf(idx).coerceIn(0.04f, 1f)) * (b - t)
            val x = l + (i - shift) * step
            if (x < l - bw || x + bw > r + bw) continue
            val col = if (hh > (b - t) * 0.55f) RED else if (hh > (b - t) * 0.3f) AMBER else GREEN
            rr(c, x, b - hh, x + bw, b, bw * 0.3f, col)
        }
        val yBudget = b - (b - t) * 0.3f
        var x = l
        while (x < r) {
            line(c, x, yBudget, minOf(x + 4f * d, r), yBudget, 0x77FFFFFF, d)
            x += 8f * d
        }
    }

    /** A deterministic 0..1 value for index [n], used for natural-looking jitter. */
    fun noise(n: Int): Float = frac(abs(sin(n * 12.9898f) * 43758.5453f))

    /** A picture thumbnail (sky, sun, hills). [blocky] shows it as a coarse, compressed grid. */
    fun thumb(c: Canvas, l: Float, t: Float, r: Float, b: Float, blocky: Boolean, d: Float) {
        val w = r - l
        val h = b - t
        box.set(l, t, r, b)
        c.save()
        c.clipRect(box)
        if (blocky) {
            val cols = 9
            val rows = 6
            val cw = w / cols
            val ch = h / rows
            for (j in 0 until rows) {
                for (i in 0 until cols) {
                    val fx = (i + 0.5f) / cols
                    val fy = (j + 0.5f) / rows
                    val hill = 0.62f + 0.14f * sin(fx * 6f)
                    var col = when {
                        (fx - 0.7f) * (fx - 0.7f) + (fy - 0.28f) * (fy - 0.28f) < 0.012f -> AMBER
                        fy > hill -> 0xFF3F7D4E.toInt()
                        else -> mix(0xFF4C8DFF.toInt(), 0xFF9CC4FF.toInt(), fy)
                    }
                    col = mix(col, if (noise(i + j * 17) > 0.5f) 0xFFFFFFFF.toInt() else BLACK, 0.12f * noise(i * 5 + j))
                    fill.color = col
                    c.drawRect(l + i * cw, t + j * ch, l + (i + 1) * cw + 0.5f, t + (j + 1) * ch + 0.5f, fill)
                }
            }
        } else {
            fill.color = mix(0xFF4C8DFF.toInt(), 0xFF9CC4FF.toInt(), 0.5f)
            c.drawRect(box, fill)
            dot(c, l + w * 0.7f, t + h * 0.28f, h * 0.11f, AMBER)
            val p = AudioAppKit.path
            p.reset()
            p.moveTo(l, b)
            p.lineTo(l, t + h * 0.66f)
            p.lineTo(l + w * 0.3f, t + h * 0.46f)
            p.lineTo(l + w * 0.55f, t + h * 0.68f)
            p.lineTo(l + w * 0.78f, t + h * 0.5f)
            p.lineTo(r, t + h * 0.7f)
            p.lineTo(r, b)
            p.close()
            fill.color = 0xFF3F7D4E.toInt()
            c.drawPath(p, fill)
        }
        c.restore()
        rrStroke(c, l, t, r, b, 2f * d, RIM, d)
    }

    /** A condenser microphone standing at ([x], [y]) with size [s]. */
    fun mic(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        rr(c, x - s * 0.16f, y - s * 0.45f, x + s * 0.16f, y + s * 0.05f, s * 0.16f, color)
        val st = AudioAppKit.stroke
        st.color = color
        st.strokeWidth = s * 0.07f
        AudioAppKit.rect.set(x - s * 0.28f, y - s * 0.28f, x + s * 0.28f, y + s * 0.3f)
        c.drawArc(AudioAppKit.rect, 0f, 180f, false, st)
        line(c, x, y + s * 0.3f, x, y + s * 0.46f, color, s * 0.07f)
        line(c, x - s * 0.15f, y + s * 0.46f, x + s * 0.15f, y + s * 0.46f, color, s * 0.07f)
    }

    /** A grid of texture tiles: [lit] of them show a coloured texture, the rest a plain grey checker. */
    fun tiles(c: Canvas, l: Float, t: Float, cell: Float, cols: Int, rows: Int, lit: Float, seed: Int = 0) {
        val gap = cell * 0.1f
        for (j in 0 until rows) {
            for (i in 0 until cols) {
                val k = j * cols + i
                val on = lit - k
                val x = l + i * cell
                val y = t + j * cell
                val base = if ((i + j) % 2 == 0) 0xFF4A5566.toInt() else 0xFF38424F.toInt()
                rr(c, x, y, x + cell - gap, y + cell - gap, cell * 0.12f, base)
                if (on > 0f) {
                    val col = AudioAppKit.coverColor(k + seed)
                    val k2 = on.coerceIn(0f, 1f)
                    rr(c, x, y, x + cell - gap, y + cell - gap, cell * 0.12f, alpha(col, k2))
                    dot(c, x + (cell - gap) * 0.5f, y + (cell - gap) * 0.5f, cell * 0.14f * k2, alpha(INK, 0.5f))
                }
            }
        }
    }

    /** A signal arrow dot gliding from ([x0], [y0]) to ([x1], [y1]) by [p] (0..1), with the line behind it. */
    fun flow(c: Canvas, x0: Float, y0: Float, x1: Float, y1: Float, p: Float, color: Int, d: Float) {
        line(c, x0, y0, x1, y1, alpha(color, 0.35f), 1.6f * d)
        val q = frac(p)
        dot(c, x0 + (x1 - x0) * q, y0 + (y1 - y0) * q, 2.6f * d, color)
    }

    /** A rotating spinner arc. */
    fun spinner(c: Canvas, x: Float, y: Float, r: Float, t: Float, color: Int, d: Float) {
        val st = AudioAppKit.stroke
        st.color = alpha(color, 0.25f)
        st.strokeWidth = 2f * d
        c.drawCircle(x, y, r, st)
        st.color = color
        AudioAppKit.rect.set(x - r, y - r, x + r, y + r)
        c.drawArc(AudioAppKit.rect, t * 300f, 100f, false, st)
    }
}
