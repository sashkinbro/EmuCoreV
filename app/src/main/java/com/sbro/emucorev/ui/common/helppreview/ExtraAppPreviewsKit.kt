// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.BLACK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.INK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.MUTED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.WHITE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.alpha
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.bar
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.dot
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ease
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.fill
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.glow
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.label
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.lerp
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.line
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.mix
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.path
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ring
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rr
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rrStroke
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.text
import kotlin.math.max
import kotlin.math.min

/**
 * Shared pieces of the extra app-side previews (theme, language, RetroAchievements, network, frame
 * generation, auto save): app colour palettes and a themed mini home screen, a trophy, an achievement
 * popup, a PS2 console and small timeline helpers. Built on [AudioAppKit]'s paints; allocates nothing per frame.
 */
internal class XaPalette(
    var bg: Int,
    var surface: Int,
    var surfaceHi: Int,
    var primary: Int,
    var secondary: Int,
    var text: Int,
    var muted: Int,
    /** Corner rounding: 1 = the usual soft corners, near 0 = the sharp Neon cut. */
    var round: Float,
    /** 0..1: Neon's glowing outlines. */
    var neon: Float
) {
    fun set(a: XaPalette, b: XaPalette, k: Float): XaPalette {
        bg = mix(a.bg, b.bg, k)
        surface = mix(a.surface, b.surface, k)
        surfaceHi = mix(a.surfaceHi, b.surfaceHi, k)
        primary = mix(a.primary, b.primary, k)
        secondary = mix(a.secondary, b.secondary, k)
        text = mix(a.text, b.text, k)
        muted = mix(a.muted, b.muted, k)
        round = lerp(a.round, b.round, k)
        neon = lerp(a.neon, b.neon, k)
        return this
    }

    fun copyOf() = XaPalette(bg, surface, surfaceHi, primary, secondary, text, muted, round, neon)
}

/** The built-in themes, in the colours the app really uses (see ui/theme). */
internal val XA_LIGHT = XaPalette(
    0xFFF4F5FA.toInt(), 0xFFFFFFFF.toInt(), 0xFFE2E5EE.toInt(), 0xFF1F4E99.toInt(), 0xFF2F66BE.toInt(),
    0xFF1A1D24.toInt(), 0xFF9AA0AE.toInt(), 1f, 0f
)
internal val XA_DARK = XaPalette(
    0xFF0A0A0D.toInt(), 0xFF17171C.toInt(), 0xFF25252C.toInt(), 0xFF4A7FD4.toInt(), 0xFF2F66BE.toInt(),
    0xFFE9EEF5.toInt(), 0xFF6F7684.toInt(), 1f, 0f
)
internal val XA_NEON = XaPalette(
    0xFF050505.toInt(), 0xFF101010.toInt(), 0xFF202020.toInt(), 0xFFFCEE0A.toInt(), 0xFF00F0FF.toInt(),
    0xFFE8E8E4.toInt(), 0xFF77776F.toInt(), 0.12f, 1f
)
internal val XA_CRIMSON = XaPalette(
    0xFF050506.toInt(), 0xFF131317.toInt(), 0xFF202027.toInt(), 0xFFC4203A.toInt(), 0xFFE0566B.toInt(),
    0xFFEDE6E8.toInt(), 0xFF7A6E72.toInt(), 1f, 0f
)

internal object XaKit {
    private val box = RectF()

    /** Black or white, whichever reads on [color]. */
    fun onColor(color: Int): Int {
        val r = (color shr 16) and 0xFF
        val g = (color shr 8) and 0xFF
        val b = color and 0xFF
        return if (r * 0.299f + g * 0.587f + b * 0.114f > 150f) 0xFF0B0B0D.toInt() else WHITE
    }

    /** A card in the palette's surface colour; Neon adds its glowing outline and sharp corners. */
    private fun card(c: Canvas, l: Float, t: Float, r: Float, b: Float, rad: Float, p: XaPalette, color: Int = p.surface) {
        val rr = rad * p.round
        rr(c, l, t, r, b, rr, color)
        if (p.neon > 0.01f) {
            rrStroke(c, l, t, r, b, rr, alpha(p.secondary, 0.75f * p.neon), AudioAppKit.dp * 1.2f)
        }
    }

    /**
     * The library home screen of the app drawn in palette [p] inside the phone display [s]: top bar, filter
     * chips, a "continue playing" card and the cover grid. Text is drawn as bars, never words.
     */
    fun themedHome(c: Canvas, s: RectF, t: Float, p: XaPalette) {
        val u = s.width() / 20f
        fill.color = p.bg
        c.drawRect(s, fill)
        AudioAppKit.statusBar(c, s, p.text)
        // Top bar: logo, title, avatar.
        var y = s.top + u * 3.2f
        dot(c, s.left + u * 2f, y, u * 0.9f, p.primary)
        dot(c, s.left + u * 2f, y, u * 0.38f, p.bg)
        bar(c, s.left + u * 3.5f, y, u * 6f, u * 0.75f, p.text)
        dot(c, s.right - u * 2f, y, u * 0.95f, p.surfaceHi)
        dot(c, s.right - u * 2f, y - u * 0.2f, u * 0.34f, p.muted)
        // Filter chips: the first one selected.
        y = s.top + u * 6.1f
        var x = s.left + u
        for (i in 0 until 3) {
            val cw = u * (if (i == 0) 5.2f else 4.4f)
            val on = i == 0
            card(c, x, y - u * 0.95f, x + cw, y + u * 0.95f, u * 0.95f, p, if (on) p.primary else p.surfaceHi)
            bar(c, x + u * 0.9f, y, cw - u * 1.8f, u * 0.5f, if (on) onColor(p.primary) else p.muted)
            x += cw + u * 0.6f
        }
        // "Continue playing" card with a play button in the accent colour.
        val top = s.top + u * 8.2f
        val l = s.left + u
        val r = s.right - u
        card(c, l, top, r, top + u * 7f, u * 1.2f, p)
        AudioAppKit.cover(c, l + u * 0.8f, top + u * 0.8f, l + u * 4.9f, top + u * 6.2f, 3, u * 0.5f * p.round)
        bar(c, l + u * 6f, top + u * 1.9f, u * 7.5f, u * 0.7f, p.text)
        bar(c, l + u * 6f, top + u * 3.1f, u * 5f, u * 0.5f, p.muted)
        rr(c, l + u * 6f, top + u * 4.3f, l + u * 11.6f, top + u * 6.1f, u * 0.9f * p.round, p.primary)
        AudioAppKit.play(c, l + u * 7.2f, top + u * 5.2f, u * 1.1f, onColor(p.primary))
        bar(c, l + u * 8.1f, top + u * 5.2f, u * 2.6f, u * 0.45f, onColor(p.primary))
        // Progress line along the bottom of the card.
        rr(c, l + u * 6f, top + u * 6.45f, r - u * 1.2f, top + u * 6.65f, u * 0.1f, p.surfaceHi)
        rr(c, l + u * 6f, top + u * 6.45f, l + u * 6f + (r - l - u * 7.2f) * 0.62f, top + u * 6.65f, u * 0.1f, p.secondary)
        // Section title, then the cover grid.
        val sy = top + u * 8.6f
        bar(c, l, sy, u * 5f, u * 0.65f, p.text)
        dot(c, r - u * 0.6f, sy, u * 0.4f, p.primary)
        val gap = u * 0.9f
        val tw = (s.width() - gap * 4f) / 3f
        val th = tw * 1.38f
        val gt = sy + u * 1.4f
        for (row in 0 until 2) {
            val rt = gt + row * (th + u * 1.9f)
            if (rt > s.bottom) break
            for (k in 0 until 3) {
                val cl = s.left + gap + k * (tw + gap)
                if (p.neon > 0.01f) rrStroke(c, cl - u * 0.15f, rt - u * 0.15f, cl + tw + u * 0.15f, rt + th + u * 0.15f, u * 0.3f * p.round, alpha(p.primary, 0.55f * p.neon), AudioAppKit.dp)
                AudioAppKit.cover(c, cl, rt, cl + tw, rt + th, row * 3 + k + 5, u * 0.55f * p.round)
                bar(c, cl + u * 0.1f, rt + th + u * 0.8f, tw * (0.55f + 0.3f * ((row * 3 + k) * 37 % 10) / 10f), u * 0.5f, alpha(p.text, 0.75f))
            }
        }
    }

    /** A phone close-up whose lower part runs off the panel, centred at [cx]. Sets [AudioAppKit.screen]. */
    fun closePhone(c: Canvas, h: Float, cx: Float) {
        val long = h * 1.5f
        AudioAppKit.phone(c, cx, h * 0.07f + long / 2f, long, false)
    }

    /** Half-width of [closePhone]'s body. */
    fun closePhoneHalf(h: Float) = h * 1.5f / 2.08f / 2f

    /** A gold trophy cup. */
    fun trophy(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        fill.color = color
        box.set(x - s * 0.32f, y - s * 0.62f, x + s * 0.32f, y + s * 0.14f)
        c.drawArc(box, 0f, 180f, true, fill)
        rr(c, x - s * 0.32f, y - s * 0.42f, x + s * 0.32f, y - s * 0.22f, s * 0.04f, color)
        ring(c, x - s * 0.33f, y - s * 0.2f, s * 0.12f, color, s * 0.07f)
        ring(c, x + s * 0.33f, y - s * 0.2f, s * 0.12f, color, s * 0.07f)
        rr(c, x - s * 0.06f, y + s * 0.08f, x + s * 0.06f, y + s * 0.28f, s * 0.02f, color)
        rr(c, x - s * 0.22f, y + s * 0.26f, x + s * 0.22f, y + s * 0.4f, s * 0.04f, color)
        // A highlight on the bowl.
        rr(c, x - s * 0.2f, y - s * 0.16f, x - s * 0.12f, y + s * 0.0f, s * 0.04f, alpha(WHITE, 0.35f))
    }

    /** A three-step podium: the leaderboard symbol. */
    fun podium(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        val w = s * 0.24f
        rr(c, x - w * 1.5f, y - s * 0.05f, x - w * 0.5f, y + s * 0.38f, s * 0.03f, alpha(color, 0.75f))
        rr(c, x - w * 0.5f, y - s * 0.28f, x + w * 0.5f, y + s * 0.38f, s * 0.03f, color)
        rr(c, x + w * 0.5f, y + s * 0.06f, x + w * 1.5f, y + s * 0.38f, s * 0.03f, alpha(color, 0.6f))
        AudioAppKit.star(c, x, y - s * 0.42f, s * 0.26f, color)
    }

    /** A flag on a pole: an attempt has started. */
    fun flag(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        line(c, x - s * 0.25f, y - s * 0.42f, x - s * 0.25f, y + s * 0.42f, color, s * 0.08f)
        path.reset()
        path.moveTo(x - s * 0.22f, y - s * 0.4f)
        path.lineTo(x + s * 0.34f, y - s * 0.24f)
        path.lineTo(x - s * 0.22f, y - s * 0.06f)
        path.close()
        fill.color = color
        c.drawPath(path, fill)
    }

    const val TOAST_ACHIEVEMENT = 0
    const val TOAST_LB_START = 1
    const val TOAST_LB_SUBMIT = 2
    const val TOAST_LB_FAIL = 3

    /**
     * The RetroAchievements popup sliding in from the top of a w×h game picture while [k] goes 0..1: a badge,
     * two lines of text as bars and a token on the right ("+10" points or a time).
     */
    fun toast(c: Canvas, w: Float, h: Float, k: Float, kind: Int, token: String) {
        if (k <= 0.01f) return
        val e = ease(k)
        val tw = min(w * 0.56f, h * 1.1f)
        val th = h * 0.2f
        val l = w / 2f - tw / 2f
        val top = lerp(-th - h * 0.04f, h * 0.05f, e)
        val accent = when (kind) {
            TOAST_ACHIEVEMENT -> 0xFFFFC94D.toInt()
            TOAST_LB_FAIL -> 0xFFFF6464.toInt()
            else -> AudioAppKit.TEAL
        }
        rr(c, l, top + h * 0.015f, l + tw, top + th + h * 0.015f, th * 0.24f, alpha(BLACK, 0.4f * e))
        rr(c, l, top, l + tw, top + th, th * 0.24f, alpha(0xFF161E29.toInt(), 0.96f * e))
        rrStroke(c, l, top, l + tw, top + th, th * 0.24f, alpha(accent, 0.6f * e), AudioAppKit.dp * 1.2f)
        // Badge.
        val bs = th * 0.72f
        val bx = l + th * 0.14f
        val by = top + (th - bs) / 2f
        rr(c, bx, by, bx + bs, by + bs, bs * 0.2f, alpha(mix(accent, BLACK, 0.55f), e))
        rrStroke(c, bx, by, bx + bs, by + bs, bs * 0.2f, alpha(accent, e), AudioAppKit.dp)
        val cx = bx + bs / 2f
        val cy = by + bs / 2f
        when (kind) {
            TOAST_ACHIEVEMENT -> trophy(c, cx, cy + bs * 0.06f, bs * 0.78f, alpha(accent, e))
            TOAST_LB_START -> flag(c, cx, cy, bs * 0.7f, alpha(accent, e))
            TOAST_LB_SUBMIT -> podium(c, cx, cy + bs * 0.1f, bs * 1.05f, alpha(accent, e))
            else -> AudioAppKit.cross(c, cx, cy, bs * 0.6f, alpha(accent, e))
        }
        // Text as bars, then the token.
        val tx = bx + bs + th * 0.16f
        bar(c, tx, top + th * 0.36f, tw * 0.34f, th * 0.13f, alpha(INK, e))
        bar(c, tx, top + th * 0.64f, tw * 0.26f, th * 0.1f, alpha(MUTED, e))
        text.textSize = th * 0.26f
        val tokW = text.measureText(token)
        val tokX = l + tw - th * 0.18f - tokW / 2f
        label(c, token, tokX, top + th / 2f, th * 0.26f, alpha(accent, e))
        if (kind == TOAST_ACHIEVEMENT && k < 0.98f) {
            glow(c, cx, cy, bs * 1.2f, accent, (1f - k) * 1.5f)
        }
    }

    /** A slim console seen from the front: the PS2 in the network diagrams. */
    fun console(c: Canvas, x: Float, y: Float, s: Float, lit: Float = 0f) {
        val hw = s * 0.62f
        val hh = s * 0.2f
        rr(c, x - hw, y - hh + s * 0.04f, x + hw, y + hh + s * 0.04f, s * 0.05f, 0x55000000)
        rr(c, x - hw, y - hh, x + hw, y + hh, s * 0.05f, 0xFF1C2230.toInt())
        rrStroke(c, x - hw, y - hh, x + hw, y + hh, s * 0.05f, 0xFF4A5668.toInt(), AudioAppKit.dp)
        // Disc tray line and the ports.
        line(c, x - hw * 0.8f, y - hh * 0.25f, x + hw * 0.35f, y - hh * 0.25f, 0xFF39455A.toInt(), max(AudioAppKit.dp, s * 0.03f))
        rr(c, x - hw * 0.8f, y + hh * 0.2f, x - hw * 0.62f, y + hh * 0.55f, s * 0.01f, 0xFF39455A.toInt())
        rr(c, x - hw * 0.55f, y + hh * 0.2f, x - hw * 0.37f, y + hh * 0.55f, s * 0.01f, 0xFF39455A.toInt())
        val led = mix(0xFF2E5E9E.toInt(), 0xFF7FD8FF.toInt(), lit)
        if (lit > 0.01f) glow(c, x + hw * 0.72f, y, s * 0.12f, 0xFF7FD8FF.toInt(), lit)
        dot(c, x + hw * 0.72f, y, s * 0.035f, led)
    }

    /** A small rounded token pill ("DHCP", "?", "IP") travelling along a wire. */
    fun packet(c: Canvas, s: String, x: Float, y: Float, size: Float, color: Int, a: Float = 1f) {
        if (a <= 0.01f) return
        text.textSize = size
        val tw = text.measureText(s)
        val pw = size * 0.5f
        glow(c, x, y, size * 1.6f, color, 0.6f * a)
        rr(c, x - tw / 2f - pw, y - size * 0.75f, x + tw / 2f + pw, y + size * 0.75f, size * 0.75f, alpha(mix(color, BLACK, 0.6f), a))
        rrStroke(c, x - tw / 2f - pw, y - size * 0.75f, x + tw / 2f + pw, y + size * 0.75f, size * 0.75f, alpha(color, a), AudioAppKit.dp)
        label(c, s, x, y, size, alpha(color, a))
    }

    /** A dashed wire between two nodes. */
    fun wire(c: Canvas, x0: Float, y0: Float, x1: Float, y1: Float, color: Int) {
        val s = AudioAppKit.stroke
        s.pathEffect = Ck.dashed()
        s.color = color
        s.strokeWidth = AudioAppKit.dp * 1.4f
        c.drawLine(x0, y0, x1, y1, s)
        s.pathEffect = null
    }

    /** A value tag aligned [align] at (x, y). */
    fun tagAt(c: Canvas, s: String, x: Float, y: Float, size: Float, color: Int, align: Paint.Align) {
        text.textSize = size
        val tw = text.measureText(s)
        val cx = when (align) {
            Paint.Align.LEFT -> x + tw / 2f + size * 0.55f
            Paint.Align.RIGHT -> x - tw / 2f - size * 0.55f
            else -> x
        }
        Ck.tag(c, s, cx, y, size, color)
    }

    /** Ripple-free amber burst lines around (x, y) while [k] goes 0..1. */
    fun burst(c: Canvas, x: Float, y: Float, r: Float, k: Float, color: Int = AMBER) {
        if (k <= 0f || k >= 1f) return
        val a = 1f - k
        for (i in 0 until 8) {
            val ang = i * Math.PI.toFloat() / 4f
            val r0 = r * (1f + 0.8f * k)
            val r1 = r0 + r * 0.5f
            line(c, x + kotlin.math.cos(ang) * r0, y + kotlin.math.sin(ang) * r0, x + kotlin.math.cos(ang) * r1, y + kotlin.math.sin(ang) * r1, alpha(color, a), r * 0.16f)
        }
    }
}
