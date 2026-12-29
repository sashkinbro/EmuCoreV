// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.APP_BG
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.BLACK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.BLUE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.FAINT
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.INK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.MUTED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ORANGE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.PANEL
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.PANEL_HI
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.RED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.TEAL
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.WHITE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.alpha
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.bar
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.chip
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.dot
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ease
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.fill
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.frac
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.glow
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.label
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.lerp
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.line
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.mix
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.path
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ring
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rr
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rrStroke
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.screen
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.smooth
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.stroke
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.window
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin

private val aaBox = RectF()

/** Backdrop aaPlus a large portrait phone whose lower part runs off the panel, like a close-up. */
private fun aaPortraitPhone(c: Canvas, w: Float, h: Float, d: Float, cx: Float = w / 2f) {
    AudioAppKit.backdrop(c, w, h, d)
    val long = h * 1.5f
    AudioAppKit.phone(c, cx, h * 0.07f + long / 2f, long, false)
}

private val aaDashPaint = TonedPaint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }
private var aaDashDensity = -1f

/** A aaDashed rounded outline: an empty slot waiting for something. */
private fun aaDashed(c: Canvas, l: Float, t: Float, r: Float, b: Float, rad: Float, color: Int) {
    val dp = AudioAppKit.dp
    if (aaDashDensity != dp) {
        aaDashDensity = dp
        aaDashPaint.pathEffect = DashPathEffect(floatArrayOf(4f * dp, 3f * dp), 0f)
        aaDashPaint.strokeWidth = 1.3f * dp
    }
    aaDashPaint.color = color
    aaBox.set(l, t, r, b)
    c.drawRoundRect(aaBox, rad, rad, aaDashPaint)
}

private fun aaPlus(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
    line(c, x - s * 0.3f, y, x + s * 0.3f, y, color, s * 0.12f)
    line(c, x, y - s * 0.3f, x, y + s * 0.3f, color, s * 0.12f)
}

// ---- Home screen options ------------------------------------------------------------------------

/** Recent games: a quick-access row of the last played games appears above the library grid. */
internal val aaRecentGames = PreviewDrawer { c, w, h, t, after, _, d ->
    aaPortraitPhone(c, w, h, d)
    AudioAppKit.beginScreen(c)
    AudioAppKit.home(c, screen, t, recent = if (after) 1f else 0f)
    AudioAppKit.endScreen(c, false)
}

/** Home search: a search bar on the home screen; typing narrows the covers down. */
private val aaHomeSearch = PreviewDrawer { c, w, h, t, after, _, d ->
    aaPortraitPhone(c, w, h, d)
    val p = frac(t / 4.5f)
    val typed = smooth(0.12f, 0.5f, p) * (1f - smooth(0.86f, 0.95f, p))
    AudioAppKit.beginScreen(c)
    AudioAppKit.home(c, screen, t, search = if (after) 1f else 0f, typed = typed, match = if (after) smooth(0.3f, 0.5f, p) * (1f - smooth(0.86f, 0.95f, p)) else 0f)
    AudioAppKit.endScreen(c, false)
}

/** Cover size: small covers fit more games; large ones show fewer, bigger covers. */
internal val aaGridSize = PreviewDrawer { c, w, h, t, after, _, d ->
    aaPortraitPhone(c, w, h, d)
    AudioAppKit.beginScreen(c)
    val u = screen.width() / 20f
    AudioAppKit.home(c, screen, t, cols = if (after) 2 else 4, scroll = (0.5f - 0.5f * cos(t * 0.5f)) * u * 5f)
    AudioAppKit.endScreen(c, false)
}

/** Custom background: the plain library background, or the user's own image/video looping behind it. */
internal val aaCustomBackground = PreviewDrawer { c, w, h, t, after, _, d ->
    aaPortraitPhone(c, w, h, d)
    AudioAppKit.beginScreen(c)
    AudioAppKit.home(c, screen, t, background = if (after) 2 else 0)
    AudioAppKit.endScreen(c, false)
}

/** Animated theme background: still when off, slowly moving light when on. */
private val aaLiveThemeBackground = PreviewDrawer { c, w, h, t, after, _, d ->
    aaPortraitPhone(c, w, h, d)
    AudioAppKit.beginScreen(c)
    AudioAppKit.home(c, screen, t, background = if (after) 4 else 3)
    AudioAppKit.endScreen(c, false)
    // Beside the phone: a play glyph while it moves, a pause glyph while it is held still.
    val x = w / 2f + screen.width() / 2f + h * 0.22f
    val y = h * 0.42f
    dot(c, x, y, h * 0.09f, 0xFF18212D.toInt())
    if (after) {
        glow(c, x, y, h * 0.16f, TEAL, 0.6f + 0.3f * sin(t * 2.5f))
        AudioAppKit.play(c, x + h * 0.01f, y, h * 0.09f, TEAL)
    } else {
        rr(c, x - h * 0.03f, y - h * 0.035f, x - h * 0.01f, y + h * 0.035f, h * 0.008f, MUTED)
        rr(c, x + h * 0.01f, y - h * 0.035f, x + h * 0.03f, y + h * 0.035f, h * 0.008f, MUTED)
    }
}

/** Menu music: on, a looping track plays while browsing: notes drift up and a mini player pulses. */
private val aaMenuMusic = PreviewDrawer { c, w, h, t, after, _, d ->
    aaPortraitPhone(c, w, h, d)
    AudioAppKit.beginScreen(c)
    AudioAppKit.home(c, screen, t)
    if (after) {
        val u = screen.width() / 20f
        val y = h * 0.86f
        rr(c, screen.left + u, y - u * 1.6f, screen.right - u, y + u * 1.6f, u * 1.6f, 0xF01B2533.toInt())
        dot(c, screen.left + u * 2.8f, y, u * 1.1f, TEAL)
        AudioAppKit.note(c, screen.left + u * 2.8f, y, u * 1.2f, APP_BG)
        for (i in 0 until 6) {
            val v = 0.3f + 0.7f * abs(sin(t * (2.2f + i * 1.31f) + i * 2.3f))
            val x = screen.left + u * (5f + i * 1.1f)
            rr(c, x, y + u * 0.8f - u * 1.6f * v, x + u * 0.6f, y + u * 0.8f, u * 0.3f, TEAL)
        }
        rr(c, screen.left + u * 12.5f, y - u * 0.15f, screen.right - u * 2.5f, y + u * 0.15f, u * 0.15f, FAINT)
        rr(c, screen.left + u * 12.5f, y - u * 0.15f, lerp(screen.left + u * 12.5f, screen.right - u * 2.5f, frac(t / 8f)), y + u * 0.15f, u * 0.15f, TEAL)
    }
    AudioAppKit.endScreen(c, false)
    if (after) {
        for (i in 0 until 6) {
            val side = if (i % 2 == 0) -1f else 1f
            val k = frac(t * 0.22f + i / 6f)
            val x = w / 2f + side * (screen.width() / 2f + h * (0.12f + 0.1f * (i % 3))) + sin(t * 1.5f + i) * h * 0.03f
            val y = h * (0.9f - 0.8f * k)
            val a = sin(k * PI.toFloat())
            glow(c, x, y, h * 0.06f, TEAL, a * 0.8f)
            AudioAppKit.note(c, x, y, h * (0.07f + 0.02f * (i % 2)), alpha(if (i % 3 == 0) AMBER else TEAL, a))
        }
    } else {
        val x = w / 2f + screen.width() / 2f + h * 0.2f
        AudioAppKit.note(c, x, h * 0.4f, h * 0.09f, MUTED)
        AudioAppKit.cross(c, x + h * 0.07f, h * 0.47f, h * 0.06f, RED, d * 2f)
    }
}

/** Click sound: every tap on a cover or button gives a short click, shown as a burst and sound arcs. */
private val aaClickSound = PreviewDrawer { c, w, h, t, after, _, d ->
    aaPortraitPhone(c, w, h, d)
    AudioAppKit.beginScreen(c)
    val gridTop = AudioAppKit.home(c, screen, t)
    val u = screen.width() / 20f
    val gap = u * 0.9f
    val tw = (screen.width() - gap * 4f) / 3f
    val th = tw * 1.38f
    val rowH = th + u * 1.7f
    val step = (t / 1.1f).toInt()
    val p = frac(t / 1.1f)
    val col = aaTAPS[(step % 4) * 2]
    val row = aaTAPS[(step % 4) * 2 + 1]
    val x = screen.left + gap + col * (tw + gap) + tw / 2f
    val y = gridTop + u * 0.4f + row * rowH + th / 2f
    val press = smooth(0.1f, 0.6f, p)
    val vis = window(p, 0f, 0.08f, 0.6f, 0.8f)
    if (vis > 0f) {
        AudioAppKit.finger(c, x, y, u * 1.6f, press)
        if (after) {
            val k = smooth(0.12f, 0.45f, p)
            val a = 1f - smooth(0.3f, 0.6f, p)
            for (i in 0 until 8) {
                val ang = i * PI.toFloat() / 4f
                val r0 = u * (2f + 1.6f * k)
                val r1 = r0 + u * 1f
                line(c, x + cos(ang) * r0, y + sin(ang) * r0, x + cos(ang) * r1, y + sin(ang) * r1, alpha(AMBER, a), u * 0.3f)
            }
        }
    }
    AudioAppKit.endScreen(c, false)
    // A speaker beside the phone answers each tap.
    val sx = w / 2f + screen.width() / 2f + h * 0.22f
    val sy = h * 0.42f
    if (after) {
        val burst = window(p, 0.1f, 0.14f, 0.3f, 0.5f)
        glow(c, sx, sy, h * 0.14f, AMBER, burst)
        AudioAppKit.speaker(c, sx - h * 0.02f, sy, h * 0.12f, INK)
        AudioAppKit.soundArcs(c, sx, sy, h * 0.12f, AMBER, 3, frac(t * 2.5f), burst)
    } else {
        AudioAppKit.speaker(c, sx - h * 0.02f, sy, h * 0.12f, MUTED)
        AudioAppKit.cross(c, sx + h * 0.06f, sy, h * 0.06f, RED, d * 2f)
    }
}

private val aaTAPS = intArrayOf(0, 0, 2, 0, 1, 1, 0, 1)

// ---- Typography -----------------------------------------------------------------------------------

private val aaTypePaint = TonedPaint(Paint.ANTI_ALIAS_FLAG).apply { textAlign = Paint.Align.CENTER }
private val aaFONTS = arrayOf(
    Typeface.create(Typeface.SERIF, Typeface.BOLD),
    Typeface.create("sans-serif-condensed", Typeface.BOLD),
    Typeface.create(Typeface.MONOSPACE, Typeface.BOLD),
    Typeface.create(Typeface.SERIF, Typeface.ITALIC)
)
private val aaSYSTEM_FONT: Typeface = Typeface.create(Typeface.DEFAULT, Typeface.NORMAL)

/** A type aaSpecimen: big "Aa", Cyrillic "Бб" and digits, in [face]. Glyphs only, no words. */
private fun aaSpecimen(c: Canvas, cx: Float, cy: Float, size: Float, face: Typeface, color: Int) {
    aaTypePaint.typeface = face
    aaTypePaint.color = color
    aaTypePaint.textSize = size
    c.drawText("Aa Бб", cx, cy, aaTypePaint)
    aaTypePaint.textSize = size * 0.42f
    aaTypePaint.color = alpha(color, 0.7f)
    c.drawText("0123456789", cx, cy + size * 0.62f, aaTypePaint)
}

/** App font: the same aaSpecimen in the system font, then in the bundled fonts one after another. */
internal val aaAppFont = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    rr(c, w * 0.12f, h * 0.12f, w * 0.88f, h * 0.88f, h * 0.08f, 0xCC131B26.toInt())
    if (after) {
        val k = t / 1.8f
        val i = k.toInt()
        val f = smooth(0.75f, 1f, frac(k))
        aaSpecimen(c, w / 2f, h * 0.5f, h * 0.27f, aaFONTS[i % aaFONTS.size], alpha(INK, 1f - f))
        aaSpecimen(c, w / 2f, h * 0.5f, h * 0.27f, aaFONTS[(i + 1) % aaFONTS.size], alpha(INK, f))
        for (j in aaFONTS.indices) dot(c, w / 2f + (j - 1.5f) * h * 0.06f, h * 0.8f, h * 0.014f, if (j == i % aaFONTS.size) TEAL else FAINT)
    } else {
        aaSpecimen(c, w / 2f, h * 0.5f, h * 0.27f, aaSYSTEM_FONT, INK)
    }
}

/** Import font: the font file is copied into the app's private vault, and the text switches to it. */
private val aaImportFont = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val p = frac(t / 4f)
    val fx = w * 0.14f
    val vx = w * 0.43f
    val y = h * 0.48f
    AudioAppKit.folder(c, fx, y + h * 0.05f, h * 0.32f, AMBER)
    aaFontFile(c, fx, y - h * 0.02f, h * 0.22f, 1f)
    // The private vault: a rounded aaBox with a lock.
    rr(c, vx - h * 0.18f, y - h * 0.18f, vx + h * 0.18f, y + h * 0.18f, h * 0.05f, PANEL_HI)
    rrStroke(c, vx - h * 0.18f, y - h * 0.18f, vx + h * 0.18f, y + h * 0.18f, h * 0.05f, if (after) TEAL else FAINT, d * 1.5f)
    AudioAppKit.lock(c, vx + h * 0.13f, y + h * 0.13f, h * 0.09f, if (after) TEAL else MUTED)
    if (after) {
        val k = ease(smooth(0.1f, 0.45f, p))
        val x = lerp(fx, vx, k)
        val yy = y - h * 0.02f - sin(k * PI.toFloat()) * h * 0.16f
        if (k < 1f) {
            aaFontFile(c, x, yy, h * 0.22f, 1f)
        } else {
            glow(c, vx, y, h * 0.22f, TEAL, 0.5f)
            aaFontFile(c, vx, y - h * 0.02f, h * 0.22f, 1f)
            AudioAppKit.badge(c, vx + h * 0.17f, y - h * 0.17f, h * 0.045f, true)
        }
    } else {
        aaDashed(c, vx - h * 0.1f, y - h * 0.13f, vx + h * 0.1f, y + h * 0.11f, h * 0.02f, FAINT)
    }
    // The app text, in the system font until the imported one is in place.
    val switched = if (after) smooth(0.45f, 0.55f, p) else 0f
    rr(c, w * 0.6f, h * 0.24f, w * 0.95f, h * 0.76f, h * 0.06f, 0xCC131B26.toInt())
    aaSpecimen(c, w * 0.775f, h * 0.5f, h * 0.13f, aaSYSTEM_FONT, alpha(INK, 1f - switched))
    if (switched > 0f) aaSpecimen(c, w * 0.775f, h * 0.5f, h * 0.13f, aaFONTS[0], alpha(INK, switched))
}

/** A font file: a document marked with an "A" stroke shape. */
private fun aaFontFile(c: Canvas, x: Float, y: Float, s: Float, a: Float) {
    AudioAppKit.file(c, x, y, s, alpha(0xFFDDE4EE.toInt(), a))
    aaTypePaint.typeface = aaFONTS[0]
    aaTypePaint.textSize = s * 0.5f
    aaTypePaint.color = alpha(0xFF1D2A3A.toInt(), a)
    c.drawText("Aa", x, y + s * 0.18f, aaTypePaint)
}

private val aaPERSON_SCALE = "×1.2"

/** Interface scale: a page of the app with everything on it, which all grows or shrinks together. */
internal val aaInterfaceScale = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val scale = if (after) 1.3f else 0.78f
    val left = w * 0.1f; val top = h * 0.1f; val right = w * 0.9f; val bottom = h * 0.94f
    rr(c, left, top, right, bottom, h * 0.06f, 0xCC131B26.toInt())
    c.save()
    c.clipRect(left, top, right, bottom)
    val u = h * 0.05f * scale
    val pad = u * 1.1f
    // The header: a back button, the title and a round button.
    val headerY = top + pad + u
    dot(c, left + pad + u * 0.7f, headerY, u * 0.7f, alpha(TEAL, 0.35f))
    bar(c, left + pad + u * 2f, headerY - u * 0.35f, u * 5.5f, u * 0.7f, INK)
    dot(c, right - pad - u * 0.7f, headerY, u * 0.7f, TEAL)
    // Rows of two cards, each with an icon, two lines and a switch; more of them fit when all is small.
    val cardH = u * 3.4f
    val gap = u * 0.7f
    val cardW = (right - left - pad * 2 - gap) / 2
    var y = headerY + u * 1.5f
    var i = 0
    val lit = (t / 1.2f).toInt() % 4
    while (y < bottom) {
        for (column in 0..1) {
            val x = left + pad + column * (cardW + gap)
            rr(c, x, y, x + cardW, y + cardH, u * 0.6f, alpha(if (i == lit) TEAL else MUTED, if (i == lit) 0.3f else 0.16f))
            dot(c, x + u * 1.2f, y + cardH / 2, u * 0.65f, if (i == lit) TEAL else FAINT)
            bar(c, x + u * 2.3f, y + cardH * 0.27f, minOf(u * 3.6f, cardW - u * 3f), u * 0.55f, INK)
            bar(c, x + u * 2.3f, y + cardH * 0.57f, minOf(u * 2.6f, cardW - u * 3f), u * 0.4f, alpha(MUTED, 0.8f))
            i++
        }
        y += cardH + gap
    }
    c.restore()
}

/** What a preview of the animation speed shows; the movement on the right side lasts four times as long. */
private enum class AaMotion { ALL, SCREENS, PAGES, WINDOWS, GAME_MENU, DECORATIONS }

/** Animation speed: the same movement on both sides, quick on the left and slow on the right. */
private fun aaAnimationSpeed(what: AaMotion) = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val left = w * 0.1f; val top = h * 0.12f; val right = w * 0.9f; val bottom = h * 0.92f
    val width = right - left; val height = bottom - top
    val duration = if (after) 1.6f else 0.4f
    // There, a pause, back, a pause: both sides start together.
    val time = t % 4f
    val way = (if (time < 2f) time / duration else 1f - (time - 2f) / duration).coerceIn(0f, 1f)
    val part = way * way * (3f - 2f * way)
    rr(c, left, top, right, bottom, h * 0.06f, 0xCC131B26.toInt())
    c.save()
    c.clipRect(left, top, right, bottom)
    fun rows(x: Float, color: Int, strength: Float) {
        for (i in 0 until 4) {
            val y = top + height * (0.2f + 0.2f * i)
            dot(c, x + width * 0.12f, y, h * 0.03f, alpha(color, strength))
            bar(c, x + width * 0.2f, y, width * (0.55f - 0.08f * (i % 2)), h * 0.03f, alpha(INK, strength * 0.8f))
        }
    }
    when (what) {
        AaMotion.ALL, AaMotion.PAGES -> {
            // Two pages side by side and the mark of the open tab under them.
            rows(left - width * part, TEAL, 1f)
            rows(left + width * (1f - part), MUTED, 1f)
            bar(c, left + width * 0.08f, bottom - h * 0.05f, width * 0.84f, h * 0.012f, FAINT)
            bar(c, left + width * (0.08f + 0.42f * part), bottom - h * 0.05f, width * 0.42f, h * 0.025f, TEAL)
        }
        AaMotion.SCREENS -> {
            rows(left, MUTED, 1f - part)
            c.save()
            val size = 0.8f + 0.2f * part
            c.scale(size, size, w / 2f, h / 2f)
            rr(c, left, top, right, bottom, h * 0.06f, alpha(0xFF1D2A3A.toInt(), part))
            rows(left, TEAL, part)
            c.restore()
        }
        AaMotion.WINDOWS -> {
            rows(left, MUTED, 1f - 0.6f * part)
            val hw = width * 0.32f * (0.8f + 0.2f * part); val hh = height * 0.27f * (0.8f + 0.2f * part)
            val cx = w / 2f; val cy = h * 0.52f
            rr(c, cx - hw, cy - hh, cx + hw, cy + hh, h * 0.05f, alpha(0xFF26364A.toInt(), part))
            bar(c, cx - hw * 0.75f, cy - hh * 0.45f, hw, h * 0.035f, alpha(INK, part))
            bar(c, cx - hw * 0.75f, cy, hw * 1.4f, h * 0.022f, alpha(MUTED, part))
            rr(c, cx + hw * 0.15f, cy + hh * 0.35f, cx + hw * 0.8f, cy + hh * 0.75f, h * 0.03f, alpha(TEAL, part))
        }
        AaMotion.GAME_MENU -> {
            dot(c, left + width * 0.3f, h * 0.45f, h * 0.12f, alpha(TEAL, 0.25f))
            bar(c, left, h * 0.75f, width, h * 0.02f, FAINT)
            val x = right - width * 0.45f * part
            rr(c, x, top, x + width * 0.45f, bottom, h * 0.03f, 0xFF26364A.toInt())
            for (i in 0 until 4) bar(c, x + width * 0.05f, top + height * (0.2f + 0.2f * i), width * 0.33f, h * 0.035f, if (i == 0) TEAL else MUTED)
        }
        AaMotion.DECORATIONS -> {
            // Lights drifting behind a card.
            for (i in 0 until 9) {
                val pace = (if (after) 0.05f else 0.2f) * (0.7f + 0.1f * (i % 4))
                val y = ((i * 0.37f + 1f - (t * pace) % 1f) % 1f)
                dot(c, left + width * ((i * 0.23f + 0.08f) % 1f), top + height * y, h * (0.018f + 0.008f * (i % 3)), alpha(if (i % 2 == 0) TEAL else INK, 0.75f))
            }
            rr(c, left + width * 0.2f, h * 0.36f, right - width * 0.2f, h * 0.68f, h * 0.05f, alpha(0xFF26364A.toInt(), 0.9f))
            bar(c, left + width * 0.27f, h * 0.47f, width * 0.34f, h * 0.035f, INK)
            bar(c, left + width * 0.27f, h * 0.57f, width * 0.24f, h * 0.022f, MUTED)
        }
    }
    c.restore()
}

/** Text size: the app scale multiplies Android's own font scale; the text grows or shrinks everywhere. */
internal val aaFontSize = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val scale = if (after) 1.35f else 0.8f
    // Android accessibility scale × app scale.
    val hy = h * 0.14f
    aaAccessibilityIcon(c, w * 0.3f, hy, h * 0.09f)
    label(c, aaPERSON_SCALE, w * 0.36f, hy, h * 0.065f, MUTED, Paint.Align.LEFT)
    label(c, "·", w * 0.5f, hy, h * 0.08f, MUTED)
    aaTypePaint.typeface = aaSYSTEM_FONT
    aaTypePaint.textSize = h * 0.085f
    aaTypePaint.color = TEAL
    c.drawText("Aa", w * 0.6f, hy + h * 0.03f, aaTypePaint)
    label(c, if (after) "×1.3" else "×0.8", w * 0.66f, hy, h * 0.065f, TEAL, Paint.Align.LEFT)
    // A settings list whose text follows the combined scale.
    rr(c, w * 0.12f, h * 0.26f, w * 0.88f, h * 0.96f, h * 0.06f, 0xCC131B26.toInt())
    val rowH = h * 0.135f * (0.75f + 0.25f * scale)
    for (i in 0 until 5) {
        val cy = h * 0.34f + i * rowH
        if (cy > h * 0.92f) break
        dot(c, w * 0.18f, cy, h * 0.03f * (0.8f + 0.2f * scale), if (i == 0) TEAL else FAINT)
        bar(c, w * 0.23f, cy - h * 0.02f * scale, w * (0.22f + 0.06f * (i % 3)) * scale, h * 0.03f * scale, INK)
        bar(c, w * 0.23f, cy + h * 0.025f * scale, w * (0.3f + 0.04f * (i % 2)) * scale, h * 0.018f * scale, alpha(MUTED, 0.8f))
        val on = (i + (t / 2f).toInt()) % 3 != 0
        rr(c, w * 0.78f, cy - h * 0.025f, w * 0.84f, cy + h * 0.025f, h * 0.025f, if (on) TEAL else FAINT)
        dot(c, if (on) w * 0.82f else w * 0.8f, cy, h * 0.019f, INK)
    }
}

private fun aaAccessibilityIcon(c: Canvas, x: Float, y: Float, s: Float) {
    ring(c, x, y, s * 0.5f, MUTED, s * 0.08f)
    dot(c, x, y - s * 0.24f, s * 0.08f, MUTED)
    line(c, x - s * 0.24f, y - s * 0.08f, x + s * 0.24f, y - s * 0.08f, MUTED, s * 0.08f)
    line(c, x, y - s * 0.08f, x, y + s * 0.08f, MUTED, s * 0.08f)
    line(c, x, y + s * 0.08f, x - s * 0.12f, y + s * 0.28f, MUTED, s * 0.08f)
    line(c, x, y + s * 0.08f, x + s * 0.12f, y + s * 0.28f, MUTED, s * 0.08f)
}

/**
 * Custom sound file: instead of the built-in click, the user's own file plays. Its copy lives in the
 * app's private vault, so it keeps playing even after the original file is deleted.
 */
private val aaSoundFile = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val p = frac(t / 5f)
    val y = h * 0.4f
    val sx = w * 0.84f
    if (after) {
        val fx = w * 0.14f
        val vx = w * 0.46f
        // The original in a folder; it is deleted later in the loop.
        val gone = smooth(0.6f, 0.7f, p) * (1f - smooth(0.95f, 1f, p))
        AudioAppKit.folder(c, fx, y + h * 0.05f, h * 0.28f, AMBER)
        aaAudioFile(c, fx, y - h * 0.02f, h * 0.2f, 1f - gone)
        if (gone > 0f) AudioAppKit.cross(c, fx, y - h * 0.02f, h * 0.12f * gone, RED, d * 2.5f)
        rr(c, vx - h * 0.16f, y - h * 0.16f, vx + h * 0.16f, y + h * 0.16f, h * 0.05f, PANEL_HI)
        rrStroke(c, vx - h * 0.16f, y - h * 0.16f, vx + h * 0.16f, y + h * 0.16f, h * 0.05f, TEAL, d * 1.5f)
        AudioAppKit.lock(c, vx + h * 0.11f, y + h * 0.11f, h * 0.08f, TEAL)
        val k = ease(smooth(0.05f, 0.35f, p))
        aaAudioFile(c, lerp(fx, vx, k), y - h * 0.02f - sin(k * PI.toFloat()) * h * 0.12f, h * 0.2f, 1f)
        // The copy keeps playing.
        val play = window(frac(t / 1.25f), 0f, 0.05f, 0.4f, 0.7f)
        AudioAppKit.speaker(c, sx - h * 0.02f, y, h * 0.16f, INK)
        AudioAppKit.soundArcs(c, sx, y, h * 0.16f, TEAL, 3, frac(t * 1.5f), play)
        chip(c, "≤ 5 s", w * 0.36f, h * 0.8f, h * 0.06f, INK, PANEL_HI)
        chip(c, "≤ 2 MB", w * 0.6f, h * 0.8f, h * 0.06f, INK, PANEL_HI)
    } else {
        // The built-in click: a tiny tick of sound.
        val tick = window(frac(t / 1.25f), 0f, 0.03f, 0.12f, 0.3f)
        rr(c, w * 0.1f, y - h * 0.14f, w * 0.62f, y + h * 0.14f, h * 0.06f, PANEL)
        val cx = w * 0.36f
        line(c, w * 0.13f, y, w * 0.59f, y, FAINT, d * 1.5f)
        path.reset()
        path.moveTo(cx - h * 0.1f, y)
        path.lineTo(cx - h * 0.04f, y - h * 0.09f * tick)
        path.lineTo(cx, y + h * 0.07f * tick)
        path.lineTo(cx + h * 0.04f, y - h * 0.03f * tick)
        path.lineTo(cx + h * 0.08f, y)
        stroke.color = TEAL
        stroke.strokeWidth = d * 2f
        c.drawPath(path, stroke)
        AudioAppKit.speaker(c, sx - h * 0.02f, y, h * 0.16f, INK)
        AudioAppKit.soundArcs(c, sx, y, h * 0.16f, TEAL, 2, frac(t * 2f), tick)
    }
}

/** An audio file: a document with a small waveform on it. */
private fun aaAudioFile(c: Canvas, x: Float, y: Float, s: Float, a: Float) {
    if (a <= 0f) return
    AudioAppKit.file(c, x, y, s, alpha(0xFFDDE4EE.toInt(), a))
    for (i in 0 until 5) {
        val bh = s * (0.08f + 0.14f * abs(sin(i * 1.7f + 0.4f)))
        val bx = x - s * 0.2f + i * s * 0.1f
        rr(c, bx - s * 0.03f, y + s * 0.05f - bh, bx + s * 0.03f, y + s * 0.05f + bh, s * 0.03f, alpha(BLUE, a))
    }
}

// ---- Library data -------------------------------------------------------------------------------

/** A CJK-like glyph: a square built from a few strokes picked by [seed]. */
private fun aaCjkGlyph(c: Canvas, x: Float, cy: Float, s: Float, seed: Int, color: Int) {
    val wd = s * 0.09f
    val l = x
    val r = x + s * 0.8f
    val t = cy - s * 0.4f
    val b = cy + s * 0.4f
    line(c, l, t + s * 0.1f, r, t + s * 0.1f, color, wd)
    line(c, (l + r) / 2f, t, (l + r) / 2f, b, color, wd)
    if (seed and 1 != 0) line(c, l + s * 0.08f, b - s * 0.05f, r - s * 0.08f, b - s * 0.05f, color, wd)
    if (seed and 2 != 0) line(c, l + s * 0.1f, cy, l + s * 0.1f, b, color, wd)
    if (seed and 4 != 0) line(c, (l + r) / 2f, cy, r, b, color, wd)
    if (seed and 8 != 0) {
        aaRect2.set(l + s * 0.12f, cy - s * 0.12f, r - s * 0.12f, cy + s * 0.18f)
        stroke.color = color
        stroke.strokeWidth = wd
        c.drawRect(aaRect2, stroke)
    }
}

private val aaRect2 = RectF()

/** A Latin-looking word made of letter shapes (o, l, n) without real letters; returns its end x. */
private fun aaLatinWord(c: Canvas, x: Float, cy: Float, s: Float, n: Int, seed: Int, color: Int): Float {
    var px = x
    val wd = s * 0.09f
    for (i in 0 until n) {
        when ((seed + i * 7) % 4) {
            0 -> { ring(c, px + s * 0.18f, cy + s * 0.1f, s * 0.17f, color, wd); px += s * 0.44f }
            1 -> { line(c, px + s * 0.06f, cy - s * 0.35f, px + s * 0.06f, cy + s * 0.27f, color, wd); px += s * 0.2f }
            2 -> {
                line(c, px + s * 0.04f, cy - s * 0.08f, px + s * 0.04f, cy + s * 0.27f, color, wd)
                stroke.color = color
                stroke.strokeWidth = wd
                aaRect2.set(px + s * 0.04f, cy - s * 0.08f, px + s * 0.36f, cy + s * 0.24f)
                c.drawArc(aaRect2, 180f, 180f, false, stroke)
                line(c, px + s * 0.36f, cy + s * 0.08f, px + s * 0.36f, cy + s * 0.27f, color, wd)
                px += s * 0.48f
            }
            else -> {
                ring(c, px + s * 0.17f, cy + s * 0.1f, s * 0.16f, color, wd)
                line(c, px + s * 0.33f, cy - s * 0.06f, px + s * 0.33f, cy + s * 0.27f, color, wd)
                px += s * 0.46f
            }
        }
    }
    return px
}

/** English titles: imported games listed under regional script switch to readable Latin names. */
private val aaEnglishTitles = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val rowH = h * 0.26f
    for (i in 0 until 3) {
        val top = h * 0.1f + i * rowH
        val sel = (t / 2.2f).toInt() % 3 == i
        rr(c, w * 0.1f, top, w * 0.9f, top + rowH * 0.86f, rowH * 0.2f, if (sel) 0xFF1E2A38.toInt() else 0xCC141C27.toInt())
        AudioAppKit.cover(c, w * 0.12f, top + rowH * 0.08f, w * 0.12f + rowH * 0.5f, top + rowH * 0.78f, i * 4 + 1, rowH * 0.08f)
        val tx = w * 0.12f + rowH * 0.66f
        val cy = top + rowH * 0.32f
        val s = rowH * 0.32f
        // The third game has no English database title, so it keeps its own name in both.
        if (after || i == 2) {
            var x = tx
            x = aaLatinWord(c, x, cy, s, 4 + i, i * 3, INK) + s * 0.3f
            aaLatinWord(c, x, cy, s, 3, i * 5 + 1, INK)
        } else {
            for (k in 0 until 5) aaCjkGlyph(c, tx + k * s * 1.05f, cy, s, (i * 5 + k * 3 + 6) % 16, INK)
        }
        bar(c, tx, top + rowH * 0.64f, w * 0.18f, rowH * 0.08f, alpha(MUTED, 0.7f))
        if (after && i < 2) AudioAppKit.badge(c, w * 0.85f, cy, rowH * 0.1f, true)
    }
}

/** BIOS file: without it the slot is empty and nothing boots; with it the chip clicks in and lights up. */
private val aaBiosPath = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val p = frac(t / 4.5f)
    val fx = w * 0.2f
    val sx = w * 0.62f
    val y = h * 0.46f
    AudioAppKit.folder(c, fx, y + h * 0.06f, h * 0.36f, AMBER)
    // The console body with a BIOS slot and a power light.
    rr(c, sx - h * 0.42f, y - h * 0.26f, sx + h * 0.42f, y + h * 0.26f, h * 0.06f, 0xFF1B2330.toInt())
    rrStroke(c, sx - h * 0.42f, y - h * 0.26f, sx + h * 0.42f, y + h * 0.26f, h * 0.06f, 0xFF334055.toInt(), d)
    for (i in 0 until 5) line(c, sx - h * 0.36f, y + h * (0.12f + i * 0.025f), sx - h * 0.1f, y + h * (0.12f + i * 0.025f), 0x22FFFFFF, d)
    val inserted = if (after) ease(smooth(0.1f, 0.42f, p)) else 0f
    val ok = after && p > 0.42f
    aaDashed(c, sx - h * 0.14f, y - h * 0.18f, sx + h * 0.14f, y + h * 0.1f, h * 0.03f, if (ok) alpha(TEAL, 0.5f) else MUTED)
    val led = if (ok) GREEN else RED
    glow(c, sx + h * 0.32f, y + h * 0.17f, h * 0.06f, led, 0.8f + 0.2f * sin(t * 4f))
    dot(c, sx + h * 0.32f, y + h * 0.17f, h * 0.018f, led)
    if (after) {
        val x = lerp(fx, sx, inserted)
        val yy = lerp(y - h * 0.02f, y - h * 0.04f, inserted) - sin(inserted * PI.toFloat()) * h * 0.18f
        if (ok) glow(c, sx, y - h * 0.04f, h * 0.22f, TEAL, 0.6f)
        AudioAppKit.chipIcon(c, x, yy, h * 0.2f, TEAL)
        if (ok) AudioAppKit.badge(c, sx + h * 0.42f, y - h * 0.26f, h * 0.05f, true)
    } else {
        AudioAppKit.chipIcon(c, fx, y - h * 0.02f, h * 0.2f, alpha(MUTED, 0.5f))
        label(c, "!", sx, y - h * 0.04f, h * 0.16f, RED)
    }
}

/** Game folders: added folders are scanned (sub-folders too) and their games fill the library grid. */
private val aaGamePath = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val p = frac(t / 6f)
    val gx0 = w * 0.46f
    val cols = 4
    val tw = (w * 0.48f) / cols
    val th = tw * 1.1f
    if (after) {
        // Folder tree on the left with a scan beam.
        val rows = floatArrayOf(0f, 1f, 1f, 2f, 0f, 1f)
        for (i in rows.indices) {
            val x = w * 0.08f + rows[i] * h * 0.09f
            val y = h * 0.14f + i * h * 0.13f
            if (rows[i] > 0f) {
                line(c, x - h * 0.06f, y - h * 0.08f, x - h * 0.06f, y, FAINT, d * 1.2f)
                line(c, x - h * 0.06f, y, x - h * 0.03f, y, FAINT, d * 1.2f)
            }
            AudioAppKit.folder(c, x + h * 0.03f, y, h * 0.09f, if (rows[i] == 0f) AMBER else mix(AMBER, MUTED, 0.4f))
        }
        val beam = h * (0.08f + 0.8f * smooth(0.05f, 0.5f, p))
        if (p < 0.55f) {
            rr(c, w * 0.04f, beam - h * 0.012f, w * 0.38f, beam + h * 0.012f, h * 0.012f, alpha(TEAL, 0.8f))
            glow(c, w * 0.21f, beam, h * 0.08f, TEAL, 0.7f)
        }
    } else {
        AudioAppKit.folder(c, w * 0.2f, h * 0.45f, h * 0.3f, alpha(MUTED, 0.6f))
        dot(c, w * 0.2f + h * 0.12f, h * 0.55f, h * 0.06f, TEAL)
        aaPlus(c, w * 0.2f + h * 0.12f, h * 0.55f, h * 0.1f, APP_BG)
    }
    for (i in 0 until 8) {
        val col = i % cols
        val row = i / cols
        val l = gx0 + col * tw + tw * 0.08f
        val top = h * 0.12f + row * (th + h * 0.08f)
        val appear = if (after) smooth(0.12f + i * 0.05f, 0.2f + i * 0.05f, p) * (1f - smooth(0.92f, 0.98f, p)) else 0f
        aaDashed(c, l, top, l + tw * 0.84f, top + th, tw * 0.1f, alpha(MUTED, 0.6f))
        if (appear > 0f) {
            val k = 0.7f + 0.3f * ease(appear)
            val cx = l + tw * 0.42f
            val cy = top + th / 2f
            AudioAppKit.cover(c, cx - tw * 0.42f * k, cy - th / 2f * k, cx + tw * 0.42f * k, cy + th / 2f * k, i, tw * 0.1f, 1f - appear)
        }
    }
}

/** An SD card: a slab with a cut corner and contacts. */
private fun aaSdCard(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
    path.reset()
    path.moveTo(x - s * 0.32f, y - s * 0.2f)
    path.lineTo(x - s * 0.12f, y - s * 0.44f)
    path.lineTo(x + s * 0.32f, y - s * 0.44f)
    path.lineTo(x + s * 0.32f, y + s * 0.44f)
    path.lineTo(x - s * 0.32f, y + s * 0.44f)
    path.close()
    fill.color = color
    c.drawPath(path, fill)
    for (i in 0 until 4) {
        val px = x - s * 0.12f + i * s * 0.11f
        rr(c, px - s * 0.03f, y - s * 0.38f, px + s * 0.03f, y - s * 0.2f, s * 0.02f, mix(color, BLACK, 0.4f))
    }
}

/** Data folder: memory cards, states, cheats and logs flow from the app into the chosen place. */
private val aaDataPath = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val ax = w * 0.14f
    val ay = h * 0.48f
    val dx = w * 0.82f
    glow(c, ax, ay, h * 0.2f, TEAL, 0.6f)
    AudioAppKit.chipIcon(c, ax, ay, h * 0.22f, TEAL)
    if (after) {
        glow(c, dx, ay, h * 0.24f, AMBER, 0.6f)
        aaSdCard(c, dx, ay, h * 0.42f, 0xFF2B3442.toInt())
        AudioAppKit.folder(c, dx, ay + h * 0.06f, h * 0.2f, AMBER)
    } else {
        rr(c, dx - h * 0.13f, ay - h * 0.26f, dx + h * 0.13f, ay + h * 0.26f, h * 0.05f, 0xFF2B3442.toInt())
        rr(c, dx - h * 0.11f, ay - h * 0.22f, dx + h * 0.11f, ay + h * 0.22f, h * 0.03f, APP_BG)
        AudioAppKit.folder(c, dx, ay + h * 0.02f, h * 0.16f, TEAL)
    }
    val col = if (after) AMBER else TEAL
    stroke.color = alpha(col, 0.25f)
    stroke.strokeWidth = d * 1.5f
    path.reset()
    path.moveTo(ax + h * 0.15f, ay)
    path.cubicTo(w * 0.4f, ay - h * 0.35f, w * 0.6f, ay + h * 0.35f, dx - h * 0.16f, ay)
    c.drawPath(path, stroke)
    for (i in 0 until 4) {
        val k = frac(t * 0.3f + i * 0.25f)
        val x0 = ax + h * 0.15f
        val x3 = dx - h * 0.16f
        // Cubic Bézier position along the same curve.
        val u = 1f - k
        val x = u * u * u * x0 + 3 * u * u * k * (w * 0.4f) + 3 * u * k * k * (w * 0.6f) + k * k * k * x3
        val y = u * u * u * ay + 3 * u * u * k * (ay - h * 0.35f) + 3 * u * k * k * (ay + h * 0.35f) + k * k * k * ay
        val a = smooth(0f, 0.1f, k) * (1f - smooth(0.88f, 1f, k))
        val s = h * 0.13f
        dot(c, x, y, s * 0.62f, alpha(0xFF1A2431.toInt(), a))
        when (i) {
            0 -> AudioAppKit.memoryCard(c, x, y, s * 0.8f, alpha(BLUE, a))
            1 -> AudioAppKit.saveLoad(c, x, y, s * 0.8f, alpha(INK, a), true)
            2 -> AudioAppKit.star(c, x, y, s * 0.8f, alpha(AMBER, a))
            else -> AudioAppKit.file(c, x, y, s * 0.7f, alpha(MUTED, a))
        }
    }
}

/** Cover style: flat front covers, or angled 3D aaBox renders that sway gently. */
private val aaCoverStyle = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val tw = w * 0.22f
    val th = tw * 1.38f
    for (i in 0 until 3) {
        val cx = w * (0.22f + 0.28f * i)
        val top = h * 0.5f - th / 2f
        if (after) {
            val depth = tw * (0.16f + 0.04f * sin(t * 0.9f + i))
            val l = cx - tw / 2f + depth / 2f
            // Shadow, spine, then the front face with a gloss.
            rr(c, l - depth, top + th - h * 0.01f, l + tw, top + th + h * 0.03f, h * 0.02f, 0x44000000)
            path.reset()
            path.moveTo(l, top)
            path.lineTo(l - depth, top + depth * 0.35f)
            path.lineTo(l - depth, top + th - depth * 0.35f)
            path.lineTo(l, top + th)
            path.close()
            fill.color = mix(AudioAppKit.coverColor(i * 4 + 2), BLACK, 0.45f)
            c.drawPath(path, fill)
            AudioAppKit.cover(c, l, top, l + tw, top + th, i * 4 + 2, tw * 0.03f)
            fill.color = 0x22FFFFFF
            path.reset()
            path.moveTo(l, top)
            path.lineTo(l + tw * 0.45f, top)
            path.lineTo(l, top + th * 0.5f)
            path.close()
            c.drawPath(path, fill)
        } else {
            rr(c, cx - tw / 2f, top + th - h * 0.01f, cx + tw / 2f, top + th + h * 0.03f, h * 0.02f, 0x44000000)
            AudioAppKit.cover(c, cx - tw / 2f, top, cx + tw / 2f, top + th, i * 4 + 2, tw * 0.06f)
        }
    }
}

/** An arcade aaCabinet tile: marquee, screen and control deck. */
private fun aaCabinet(c: Canvas, l: Float, t: Float, r: Float, b: Float, i: Int, a: Float) {
    val w = r - l
    val h = b - t
    val col = AudioAppKit.coverColor(i)
    rr(c, l, t, r, b, w * 0.1f, alpha(mix(col, BLACK, 0.55f), a))
    rr(c, l + w * 0.08f, t + h * 0.05f, r - w * 0.08f, t + h * 0.2f, w * 0.05f, alpha(col, a))
    rr(c, l + w * 0.14f, t + h * 0.26f, r - w * 0.14f, t + h * 0.6f, w * 0.05f, alpha(0xFF0A1018.toInt(), a))
    dot(c, l + w * 0.5f, t + h * 0.43f, w * 0.12f, alpha(mix(col, WHITE, 0.4f), a))
    rr(c, l + w * 0.04f, t + h * 0.66f, r - w * 0.04f, t + h * 0.76f, w * 0.04f, alpha(mix(col, WHITE, 0.15f), a))
    dot(c, l + w * 0.3f, t + h * 0.71f, w * 0.05f, alpha(RED, a))
    dot(c, l + w * 0.6f, t + h * 0.71f, w * 0.04f, alpha(AMBER, a))
}

/** Cover source: covers stream in from the built-in source, or from the user's own server. */
private fun aaCoverSourceDrawer(arcade: Boolean) = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val p = frac(t / 5f)
    val sx = w * 0.15f
    val sy = h * 0.48f
    if (after) {
        glow(c, sx, sy, h * 0.24f, AMBER, 0.7f)
        AudioAppKit.server(c, sx, sy, h * 0.3f, 0xFF2E3A4C.toInt(), t)
        aaChain(c, sx, sy + h * 0.25f, h * 0.12f, AMBER)
    } else {
        glow(c, sx, sy, h * 0.24f, TEAL, 0.7f)
        AudioAppKit.cloud(c, sx, sy, h * 0.3f, 0xFF2C4A5E.toInt())
        dot(c, sx + h * 0.02f, sy + h * 0.03f, h * 0.03f, TEAL)
    }
    val accent = if (after) AMBER else TEAL
    val cols = 4
    val gx = w * 0.33f
    val tw = w * 0.13f
    val th = if (arcade) tw * 1.5f else tw * 1.38f
    for (i in 0 until 8) {
        val col = i % cols
        val row = i / cols
        val l = gx + col * (tw + w * 0.02f)
        val top = h * 0.5f - th - h * 0.02f + row * (th + h * 0.04f)
        val start = 0.06f + i * 0.09f
        val arrived = smooth(start + 0.07f, start + 0.1f, p) * (1f - smooth(0.93f, 0.99f, p))
        aaDashed(c, l, top, l + tw, top + th, tw * 0.1f, alpha(MUTED, 0.5f))
        if (p in start..start + 0.1f) {
            val k = (p - start) / 0.1f
            val x = lerp(sx + h * 0.15f, l + tw / 2f, k)
            val y = lerp(sy, top + th / 2f, k) - sin(k * PI.toFloat()) * h * 0.08f
            glow(c, x, y, h * 0.05f, accent, 1f)
            dot(c, x, y, h * 0.014f, WHITE)
        }
        if (arrived > 0f) {
            if (arcade) aaCabinet(c, l, top, l + tw, top + th, i * 3 + 1, arrived)
            else AudioAppKit.cover(c, l, top, l + tw, top + th, i * 2 + 1, tw * 0.1f, 1f - arrived)
        }
    }
}

/** Per-game memory card: all games share the global card; one game gets its own card. */
private val aaPerGameCards = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val tw = w * 0.12f
    val th = tw * 1.3f
    val gy = h * 0.12f
    val gx = w * 0.5f
    val cardY = h * 0.75f
    val ownX = w * 0.84f
    for (i in 0 until 4) {
        val cx = w * (0.2f + 0.17f * i)
        val own = after && i == 2
        val tx = if (own) ownX else gx
        val col = if (own) AMBER else TEAL
        // A link from the game to its card, with data running along it.
        line(c, cx, gy + th, tx, cardY - h * 0.12f, alpha(col, 0.35f), d * 1.5f)
        val k = frac(t * 0.6f + i * 0.27f)
        dot(c, lerp(cx, tx, k), lerp(gy + th, cardY - h * 0.12f, k), h * 0.016f, col)
        if (own) {
            glow(c, cx, gy + th / 2f, tw, AMBER, 0.7f)
            rrStroke(c, cx - tw / 2f - d * 3f, gy - d * 3f, cx + tw / 2f + d * 3f, gy + th + d * 3f, tw * 0.12f, AMBER, d * 2f)
        }
        AudioAppKit.cover(c, cx - tw / 2f, gy, cx + tw / 2f, gy + th, i * 2 + 1, tw * 0.1f)
    }
    glow(c, gx, cardY, h * 0.18f, TEAL, 0.6f)
    AudioAppKit.memoryCard(c, gx, cardY, h * 0.24f, 0xFF2D6F8F.toInt())
    if (after) {
        glow(c, ownX, cardY, h * 0.18f, AMBER, 0.7f)
        AudioAppKit.memoryCard(c, ownX, cardY, h * 0.24f, 0xFFB07A28.toInt())
    }
}

/** Game serial: with the cover's wrong serial nothing is found; the right serial brings cover and data. */
private val aaSerialEditing = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val cl = w * 0.1f
    val ct = h * 0.12f
    val cw = h * 0.55f
    val ch = cw * 1.38f
    if (after) {
        glow(c, cl + cw / 2f, ct + ch / 2f, cw, TEAL, 0.5f)
        AudioAppKit.cover(c, cl, ct, cl + cw, ct + ch, 4, cw * 0.08f)
    } else {
        rr(c, cl, ct, cl + cw, ct + ch, cw * 0.08f, 0xFF253041.toInt())
        label(c, "?", cl + cw / 2f, ct + ch / 2f, cw * 0.5f, MUTED)
    }
    // The serial field.
    val fx = w * 0.42f
    val fy = h * 0.26f
    rr(c, fx, fy - h * 0.09f, w * 0.9f, fy + h * 0.09f, h * 0.05f, PANEL_HI)
    val serial = if (after) "21065" else "20312"
    val face = AudioAppKit.text.typeface
    AudioAppKit.text.typeface = Typeface.MONOSPACE
    label(c, serial, fx + h * 0.08f, fy, h * 0.09f, INK, Paint.Align.LEFT)
    val caret = fx + h * 0.09f + AudioAppKit.text.measureText(serial)
    AudioAppKit.text.typeface = face
    line(c, fx + h * 0.05f, fy + h * 0.065f, w * 0.78f, fy + h * 0.065f, if (after) TEAL else RED, d * 2f)
    if (after && frac(t * 1.4f) < 0.55f) line(c, caret, fy - h * 0.05f, caret, fy + h * 0.05f, TEAL, d * 2f)
    AudioAppKit.badge(c, w * 0.85f, fy, h * 0.035f, after)
    // What the serial unlocks: save states, cheats and the game database entry.
    for (i in 0 until 3) {
        val x = w * (0.5f + 0.15f * i)
        val y = h * 0.62f
        dot(c, x, y, h * 0.09f, 0xFF1A2431.toInt())
        val col = if (after) (if (i == 1) AMBER else TEAL) else alpha(MUTED, 0.5f)
        when (i) {
            0 -> AudioAppKit.saveLoad(c, x, y, h * 0.1f, col, true)
            1 -> AudioAppKit.star(c, x, y, h * 0.1f, col)
            else -> AudioAppKit.chipIcon(c, x, y, h * 0.1f, col)
        }
        AudioAppKit.badge(c, x + h * 0.07f, y + h * 0.07f, h * 0.025f, after)
    }
}

/** BIOS image: Automatic picks the most compatible image; the user can pick another one. */
private val aaBiosImage = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val p = frac(t / 4f)
    rr(c, w * 0.08f, h * 0.14f, w * 0.92f, h * 0.86f, h * 0.06f, 0xCC131B26.toInt())
    val pick = if (after) smooth(0.3f, 0.42f, p) * (1f - smooth(0.9f, 0.98f, p)) else 0f
    for (i in 0 until 3) {
        val x = w * (0.25f + 0.25f * i)
        val y = h * 0.44f
        val sel = when (i) {
            0 -> 1f - pick
            2 -> pick
            else -> 0f
        }
        val col = if (i == 2) AMBER else TEAL
        if (sel > 0f) {
            glow(c, x, y, h * 0.2f, col, sel)
            rrStroke(c, x - h * 0.15f, y - h * 0.17f, x + h * 0.15f, y + h * 0.3f, h * 0.04f, alpha(col, sel), d * 2f)
        }
        AudioAppKit.chipIcon(c, x, y, h * 0.2f, mix(MUTED, col, sel))
        // Region stripes: three colours per image.
        for (k in 0 until 3) {
            val c0 = aaREGION[(i * 3 + k) % aaREGION.size]
            rr(c, x - h * 0.09f + k * h * 0.065f, y + h * 0.17f, x - h * 0.04f + k * h * 0.065f, y + h * 0.22f, h * 0.01f, c0)
        }
    }
    if (!after) aaSparkle(c, w * 0.25f + h * 0.13f, h * 0.27f, h * 0.08f, TEAL, t)
    else {
        val f = window(p, 0.15f, 0.22f, 0.5f, 0.6f)
        if (f > 0f) AudioAppKit.finger(c, w * 0.75f, h * 0.48f, h * 0.06f, smooth(0.28f, 0.5f, p))
    }
}

private val aaREGION = intArrayOf(0xFFE8E8E8.toInt(), 0xFFD8433A.toInt(), 0xFF2F6FDE.toInt(), 0xFFF2C86B.toInt(), 0xFF2BA58F.toInt())

private fun aaSparkle(c: Canvas, x: Float, y: Float, s: Float, color: Int, t: Float) {
    glow(c, x, y, s * 0.9f, color, 0.8f + 0.3f * sin(t * 3f))
    path.reset()
    path.moveTo(x, y - s * 0.5f)
    path.quadTo(x, y, x + s * 0.5f, y)
    path.quadTo(x, y, x, y + s * 0.5f)
    path.quadTo(x, y, x - s * 0.5f, y)
    path.quadTo(x, y, x, y - s * 0.5f)
    fill.color = color
    c.drawPath(path, fill)
}

/** TV interface: a touch layout on the phone, or the big-screen TV layout driven by a moving focus. */
internal val aaTvInterface = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    if (after) {
        AudioAppKit.tv(c, w / 2f, h * 0.45f, w * 0.78f)
        AudioAppKit.beginScreen(c)
        val s = screen
        val u = s.height() / 20f
        AudioAppKit.themeBackground(c, s, t, true)
        bar(c, s.left + u * 2f, s.top + u * 2.2f, u * 8f, u * 1.1f, INK)
        val n = 4
        val gap = u * 1.4f
        val tw = (s.width() - gap * (n + 1)) / n
        val th = s.height() * 0.5f
        val focus = (t / 1.2f).toInt() % n
        val k = ease(smooth(0f, 0.25f, frac(t / 1.2f)))
        for (i in 0 until n) {
            val l = s.left + gap + i * (tw + gap)
            val top = s.top + u * 5f
            val f = if (i == focus) k else 0f
            val grow = tw * 0.06f * f
            if (f > 0f) {
                glow(c, l + tw / 2f, top + th / 2f, tw * 0.8f, TEAL, f)
                rrStroke(c, l - grow - u * 0.5f, top - grow - u * 0.5f, l + tw + grow + u * 0.5f, top + th + grow + u * 0.5f, u * 1.2f, alpha(WHITE, f), u * 0.35f)
            }
            AudioAppKit.cover(c, l - grow, top - grow, l + tw + grow, top + th + grow, i + 3, u * 0.8f, 0.35f * (1f - f))
        }
        c.restore()
        // A gamepad below drives the focus.
        val gx = w / 2f
        val gy = h * 0.92f
        rr(c, gx - h * 0.1f, gy - h * 0.04f, gx + h * 0.1f, gy + h * 0.04f, h * 0.04f, 0xFF2A3340.toInt())
        dot(c, gx - h * 0.06f, gy, h * 0.012f, INK)
        dot(c, gx + h * 0.06f, gy, h * 0.012f, TEAL)
    } else {
        AudioAppKit.phone(c, w / 2f, h * 0.5f, min(w * 0.86f, h * 1.86f), true)
        AudioAppKit.beginScreen(c)
        AudioAppKit.home(c, screen, t, cols = 7)
        val p = frac(t / 1.2f)
        val i = (t / 1.2f).toInt() % 3
        AudioAppKit.finger(c, screen.left + screen.width() * (0.2f + 0.28f * i), screen.top + screen.height() * 0.6f, screen.height() * 0.07f, smooth(0.1f, 0.6f, p))
        AudioAppKit.endScreen(c, true)
    }
}

// ---- Network hub and profile ----------------------------------------------------------------------

private fun aaGlobe(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
    ring(c, x, y, s * 0.42f, color, s * 0.08f)
    aaRect2.set(x - s * 0.18f, y - s * 0.42f, x + s * 0.18f, y + s * 0.42f)
    stroke.color = color
    stroke.strokeWidth = s * 0.07f
    c.drawOval(aaRect2, stroke)
    line(c, x - s * 0.42f, y, x + s * 0.42f, y, color, s * 0.07f)
}

private fun aaWifi(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
    stroke.color = color
    stroke.strokeWidth = s * 0.09f
    for (i in 1..3) {
        val r = s * 0.15f * i
        aaRect2.set(x - r, y + s * 0.25f - r, x + r, y + s * 0.25f + r)
        c.drawArc(aaRect2, 225f, 90f, false, stroke)
    }
    dot(c, x, y + s * 0.22f, s * 0.07f, color)
}

private fun aaChain(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
    c.save()
    c.rotate(-40f, x, y)
    rrStroke(c, x - s * 0.45f, y - s * 0.14f, x + s * 0.05f, y + s * 0.14f, s * 0.14f, color, s * 0.08f)
    rrStroke(c, x - s * 0.05f, y - s * 0.14f, x + s * 0.45f, y + s * 0.14f, s * 0.14f, color, s * 0.08f)
    c.restore()
}

/** Network hub: instead of one long list, a separate screen with a card per connection mode. */
private val aaNetworkHub = PreviewDrawer { c, w, h, t, after, _, d ->
    aaPortraitPhone(c, w, h, d)
    AudioAppKit.beginScreen(c)
    val s = screen
    val u = s.width() / 20f
    AudioAppKit.statusBar(c, s)
    bar(c, s.left + u * 1.5f, s.top + u * 3.2f, u * 7f, u * 0.8f, INK)
    if (after) {
        val open = (t / 1.6f).toInt() % 3
        val k = ease(smooth(0f, 0.3f, frac(t / 1.6f)))
        var y = s.top + u * 5f
        for (i in 0 until 3) {
            val ext = if (i == open) k else 0f
            val ch = u * (4.2f + 4.4f * ext)
            val col = when (i) { 0 -> TEAL; 1 -> BLUE; else -> AMBER }
            rr(c, s.left + u, y, s.right - u, y + ch, u * 1.2f, if (i == open) 0xFF1D2836.toInt() else PANEL)
            if (i == open) rrStroke(c, s.left + u, y, s.right - u, y + ch, u * 1.2f, alpha(col, 0.6f * ext), d)
            dot(c, s.left + u * 3.2f, y + u * 2.1f, u * 1.4f, alpha(col, 0.2f))
            when (i) {
                0 -> aaGlobe(c, s.left + u * 3.2f, y + u * 2.1f, u * 2f, col)
                1 -> aaWifi(c, s.left + u * 3.2f, y + u * 1.8f, u * 2.2f, col)
                else -> aaChain(c, s.left + u * 3.2f, y + u * 2.1f, u * 2f, col)
            }
            bar(c, s.left + u * 5.6f, y + u * 1.6f, u * 7f, u * 0.7f, INK)
            bar(c, s.left + u * 5.6f, y + u * 2.8f, u * 9f, u * 0.5f, alpha(MUTED, 0.8f))
            if (ext > 0.05f) {
                for (r in 0 until 2) {
                    val ry = y + u * (5.3f + r * 1.7f)
                    bar(c, s.left + u * 2.5f, ry, u * 8f, u * 0.55f, alpha(INK, 0.7f * ext))
                    rr(c, s.right - u * 4.5f, ry - u * 0.6f, s.right - u * 2.5f, ry + u * 0.6f, u * 0.6f, alpha(col, ext))
                }
            }
            y += ch + u * 0.8f
        }
    } else {
        // One long settings list with everything in it.
        for (i in 0 until 12) {
            val y = s.top + u * (5.5f + i * 2.2f)
            dot(c, s.left + u * 2f, y, u * 0.6f, FAINT)
            bar(c, s.left + u * 3.4f, y - u * 0.3f, u * (6f + (i * 37 % 5)), u * 0.5f, alpha(INK, 0.7f))
            bar(c, s.left + u * 3.4f, y + u * 0.5f, u * (8f + (i * 13 % 4)), u * 0.35f, alpha(MUTED, 0.6f))
            if (i % 3 != 1) rr(c, s.right - u * 3.8f, y - u * 0.55f, s.right - u * 1.8f, y + u * 0.55f, u * 0.55f, if (i % 2 == 0) TEAL else FAINT)
        }
    }
    AudioAppKit.endScreen(c, false)
}

private val aaACCENTS = intArrayOf(TEAL, AMBER, ORANGE, BLUE, GREEN)

/** A public profile card: avatar with an accent frame, badge, name bars, highlight bars and showcase. */
private fun aaProfileCard(c: Canvas, w: Float, h: Float, t: Float, accent: Int, showcase: Int, showcaseK: Float) {
    rr(c, w * 0.1f, h * 0.08f, w * 0.9f, h * 0.92f, h * 0.07f, 0xEE141C27.toInt())
    rr(c, w * 0.1f, h * 0.08f, w * 0.9f, h * 0.28f, h * 0.07f, alpha(accent, 0.22f))
    val ax = w * 0.22f
    val ay = h * 0.3f
    glow(c, ax, ay, h * 0.18f, accent, 0.8f)
    ring(c, ax, ay, h * 0.115f, accent, h * 0.022f)
    dot(c, ax, ay, h * 0.1f, 0xFF2A3545.toInt())
    dot(c, ax, ay - h * 0.025f, h * 0.035f, MUTED)
    rr(c, ax - h * 0.055f, ay + h * 0.02f, ax + h * 0.055f, ay + h * 0.08f, h * 0.03f, MUTED)
    // Badge.
    dot(c, ax + h * 0.085f, ay + h * 0.085f, h * 0.04f, accent)
    AudioAppKit.star(c, ax + h * 0.085f, ay + h * 0.085f, h * 0.05f, 0xFF10161F.toInt())
    bar(c, w * 0.33f, h * 0.34f, w * 0.22f, h * 0.04f, INK)
    bar(c, w * 0.33f, h * 0.41f, w * 0.14f, h * 0.028f, alpha(accent, 0.9f))
    chip(c, "42", w * 0.66f, h * 0.36f, h * 0.05f, INK, alpha(accent, 0.3f))
    chip(c, "128 h", w * 0.79f, h * 0.36f, h * 0.05f, INK, alpha(accent, 0.3f))
    // Showcase slots.
    val tw = w * 0.16f
    val th = h * 0.32f
    for (i in 0 until 3) {
        val l = w * 0.2f + i * (tw + w * 0.05f)
        val top = h * 0.52f
        if (i < showcase) {
            val k = ease(((showcaseK * 3f) - i).coerceIn(0f, 1f))
            if (k > 0f) {
                glow(c, l + tw / 2f, top + th / 2f, tw * 0.8f, accent, 0.5f * k)
                AudioAppKit.cover(c, l, top + (1f - k) * h * 0.05f, l + tw, top + th + (1f - k) * h * 0.05f, i * 4 + 2, tw * 0.08f, 1f - k)
                dot(c, l + tw, top, h * 0.035f * k, accent)
                AudioAppKit.star(c, l + tw, top, h * 0.045f * k, 0xFF10161F.toInt())
            }
        } else {
            aaDashed(c, l, top, l + tw, top + th, tw * 0.08f, alpha(MUTED, 0.6f))
            aaPlus(c, l + tw / 2f, top + th / 2f, h * 0.08f, MUTED)
        }
    }
}

/** Pro accent: the chosen colour flows through the badge, avatar frame and profile highlights. */
private val aaProAccent = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val accent = if (after) {
        val k = t / 1.8f
        val i = k.toInt()
        mix(aaACCENTS[i % aaACCENTS.size], aaACCENTS[(i + 1) % aaACCENTS.size], smooth(0.7f, 1f, frac(k)))
    } else MUTED
    c.save()
    c.translate(-w * 0.06f, 0f)
    aaProfileCard(c, w, h, t, accent, 3, 1f)
    c.restore()
    if (after) {
        val idx = (t / 1.8f + 0.15f).toInt() % aaACCENTS.size
        for (i in aaACCENTS.indices) {
            val y = h * (0.2f + 0.15f * i)
            val x = w * 0.92f
            if (i == idx) ring(c, x, y, h * 0.05f, INK, d * 2f)
            dot(c, x, y, h * 0.035f, aaACCENTS[i])
        }
    }
}

/** Pro games: the chosen games appear in the public profile showcase. */
private val aaProGames = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    aaProfileCard(c, w, h, t, TEAL, if (after) 3 else 0, smooth(0.05f, 0.5f, frac(t / 5f)) * (1f - smooth(0.92f, 1f, frac(t / 5f))))
}

internal val audioAppLibraryEntries: List<Pair<Int, CustomPreview>> by lazy {
    val offOn = R.string.help_preview_off to R.string.help_preview_on
    listOf(
        R.string.settings_help_cover_art_style to CustomPreview(
            aaCoverStyle, layout = PreviewLayout.SideBySide,
            labels = R.string.settings_cover_art_style_flat to R.string.settings_cover_art_style_3d
        ),
        R.string.settings_live_theme_background_help to CustomPreview(aaLiveThemeBackground, labels = offOn),
        R.string.settings_animation_speed_help to aaSpeedPreview(AaMotion.ALL),
        R.string.settings_animation_screens_help to aaSpeedPreview(AaMotion.SCREENS),
        R.string.settings_animation_pages_help to aaSpeedPreview(AaMotion.PAGES),
        R.string.settings_animation_windows_help to aaSpeedPreview(AaMotion.WINDOWS),
        R.string.settings_animation_game_menu_help to aaSpeedPreview(AaMotion.GAME_MENU),
        R.string.settings_animation_decorations_help to aaSpeedPreview(AaMotion.DECORATIONS),
        R.string.profile_customize_pro_accent_help to CustomPreview(aaProAccent),
        R.string.profile_customize_pro_games_help to CustomPreview(aaProGames)
    )
}

private fun aaSpeedPreview(what: AaMotion) = CustomPreview(
    aaAnimationSpeed(what), layout = PreviewLayout.SideBySide,
    labels = R.string.settings_animation_very_fast to R.string.settings_animation_very_slow
)
