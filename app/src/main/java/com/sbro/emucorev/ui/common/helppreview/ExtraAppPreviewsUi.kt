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
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.TEAL
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.WHITE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.alpha
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.bar
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.dot
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.fill
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.frac
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.glow
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.label
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.lerp
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.line
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.mix
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ring
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rr
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rrStroke
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.screen
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.smooth
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.window
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.min
import kotlin.math.sin

private val xuPal = XA_LIGHT.copyOf()
private val xuRect = RectF()

// ---- Theme -------------------------------------------------------------------------------------------

private val xuThemes = arrayOf(XA_LIGHT, XA_DARK, XA_NEON, XA_CRIMSON)
private const val XU_THEME_STEP = 1.9f

/** A round swatch: the theme's background on the left half, its accent on the right. */
private fun xuSwatch(c: Canvas, x: Float, y: Float, r: Float, p: XaPalette, on: Boolean) {
    xuRect.set(x - r, y - r, x + r, y + r)
    fill.color = p.bg
    c.drawArc(xuRect, 90f, 180f, true, fill)
    fill.color = p.primary
    c.drawArc(xuRect, -90f, 180f, true, fill)
    ring(c, x, y, r, if (on) INK else alpha(MUTED, 0.6f), AudioAppKit.dp * (if (on) 2f else 1f))
    if (on) glow(c, x, y, r * 2f, p.primary, 0.7f)
}

/** Sun (k = 0) turning into a moon (k = 1) in a round sky badge: the phone's own light/dark setting. */
private fun xuDayNight(c: Canvas, x: Float, y: Float, r: Float, k: Float) {
    dot(c, x, y, r, mix(0xFF7CC3F5.toInt(), 0xFF141E3A.toInt(), k))
    ring(c, x, y, r, alpha(INK, 0.5f), AudioAppKit.dp * 1.2f)
    val sun = 1f - k
    if (sun > 0.01f) {
        val col = alpha(0xFFFFD166.toInt(), sun)
        dot(c, x, y, r * 0.3f, col)
        for (i in 0 until 8) {
            val a = i * PI.toFloat() / 4f
            line(c, x + cos(a) * r * 0.45f, y + sin(a) * r * 0.45f, x + cos(a) * r * 0.62f, y + sin(a) * r * 0.62f, col, r * 0.08f)
        }
    }
    if (k > 0.01f) {
        dot(c, x, y, r * 0.42f, alpha(0xFFF2EBD0.toInt(), k))
        dot(c, x + r * 0.2f, y - r * 0.14f, r * 0.36f, mix(0xFF7CC3F5.toInt(), 0xFF141E3A.toInt(), k))
        dot(c, x - r * 0.5f, y + r * 0.45f, r * 0.05f, alpha(WHITE, k))
        dot(c, x + r * 0.45f, y + r * 0.5f, r * 0.04f, alpha(WHITE, k))
    }
}

/**
 * Theme. Left, System: the phone switches between day and night and the app follows, light to dark.
 * Right: the fixed themes one after another (Light, Dark, Neon, Crimson Pro), with a swatch for each.
 */
internal val xuTheme = PreviewDrawer { c, w, h, t, second, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val cx = w * 0.4f
    XaKit.closePhone(c, h, cx)
    val side = cx + XaKit.closePhoneHalf(h)
    if (!second) {
        val p = frac(t / 5.6f)
        val night = smooth(0.32f, 0.46f, p) * (1f - smooth(0.82f, 0.96f, p))
        AudioAppKit.beginScreen(c)
        XaKit.themedHome(c, screen, t, xuPal.set(XA_LIGHT, XA_DARK, night))
        AudioAppKit.endScreen(c, false)
        val bx = (side + w) / 2f
        xuDayNight(c, bx, h * 0.34f, h * 0.13f, night)
        // The setting follows the phone: an arrow from the badge to the app.
        Ck.d = d
        Ck.arrow(c, bx - h * 0.16f, h * 0.6f, side + h * 0.04f, h * 0.6f, alpha(INK, 0.6f), d * 1.6f)
    } else {
        val k = t / XU_THEME_STEP
        val i = k.toInt() % xuThemes.size
        val next = (i + 1) % xuThemes.size
        val blend = smooth(0.78f, 1f, frac(k))
        AudioAppKit.beginScreen(c)
        XaKit.themedHome(c, screen, t, xuPal.set(xuThemes[i], xuThemes[next], blend))
        AudioAppKit.endScreen(c, false)
        val active = if (blend > 0.5f) next else i
        val sx = (side + w) / 2f
        for (j in xuThemes.indices) {
            xuSwatch(c, sx, h * (0.17f + 0.21f * j), h * 0.065f, xuThemes[j], j == active)
        }
    }
}

// ---- Theme manager -----------------------------------------------------------------------------------

/** The Theme Manager presets (primary, background, surface) and a corner rounding for each. */
private val xuPresets = arrayOf(
    XaPalette(0xFF061018.toInt(), 0xFF0D1B25.toInt(), 0xFF16283A.toInt(), 0xFF36A9FF.toInt(), 0xFF36A9FF.toInt(), INK, 0xFF6F8296.toInt(), 1f, 0f),
    XaPalette(0xFF07110C.toInt(), 0xFF101D15.toInt(), 0xFF1A2C21.toInt(), 0xFF73D998.toInt(), 0xFF73D998.toInt(), INK, 0xFF6E8A78.toInt(), 0.45f, 0f),
    XaPalette(0xFF160B11.toInt(), 0xFF24131B.toInt(), 0xFF331C27.toInt(), 0xFFFF7B72.toInt(), 0xFFFF7B72.toInt(), INK, 0xFF8E7380.toInt(), 1.5f, 0f),
    XaPalette(0xFF090909.toInt(), 0xFF151515.toInt(), 0xFF232323.toInt(), 0xFFF1F1F1.toInt(), 0xFFF1F1F1.toInt(), INK, 0xFF7A7A7A.toInt(), 0.2f, 0f)
)
private const val XU_PRESET_STEP = 2.2f

/**
 * Theme Manager. Left: the stock Dark theme. Right: an editor card picks the accent, background, surface and
 * corner rounding, and the app beside it is repainted live with every pick.
 */
private val xuThemeManager = PreviewDrawer { c, w, h, t, second, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    if (!second) {
        XaKit.closePhone(c, h, w / 2f)
        AudioAppKit.beginScreen(c)
        XaKit.themedHome(c, screen, t, XA_DARK)
        AudioAppKit.endScreen(c, false)
        return@PreviewDrawer
    }
    val cx = w * 0.31f
    XaKit.closePhone(c, h, cx)
    val k = t / XU_PRESET_STEP
    val i = k.toInt() % xuPresets.size
    val next = (i + 1) % xuPresets.size
    val f = frac(k)
    val blend = smooth(0.62f, 0.9f, f)
    val pal = xuPal.set(xuPresets[i], xuPresets[next], blend)
    AudioAppKit.beginScreen(c)
    XaKit.themedHome(c, screen, t, pal)
    AudioAppKit.endScreen(c, false)

    // The editor card.
    val l = cx + XaKit.closePhoneHalf(h) + h * 0.06f
    val r = w - h * 0.05f
    val top = h * 0.1f
    val bottom = h * 0.9f
    rr(c, l, top + d * 3f, r, bottom + d * 3f, h * 0.05f, 0x55000000)
    rr(c, l, top, r, bottom, h * 0.05f, 0xFF1A2230.toInt())
    rrStroke(c, l, top, r, bottom, h * 0.05f, 0xFF35425A.toInt(), d)
    val rowH = (bottom - top) / 4.2f
    val sw = (r - l) * 0.13f
    var tapX = 0f
    var tapY = 0f
    for (row in 0 until 3) {
        val y = top + rowH * (0.7f + row)
        // Row marker: a dot for the accent, a filled square for the background, an outlined card for the surface.
        val mx = l + (r - l) * 0.1f
        when (row) {
            0 -> dot(c, mx, y, sw * 0.32f, pal.primary)
            1 -> rr(c, mx - sw * 0.32f, y - sw * 0.32f, mx + sw * 0.32f, y + sw * 0.32f, sw * 0.06f, mix(pal.bg, WHITE, 0.15f))
            else -> rrStroke(c, mx - sw * 0.34f, y - sw * 0.26f, mx + sw * 0.34f, y + sw * 0.26f, sw * 0.1f, MUTED, d * 1.2f)
        }
        for (j in xuPresets.indices) {
            val x = l + (r - l) * (0.3f + 0.19f * j)
            val col = when (row) {
                0 -> xuPresets[j].primary
                1 -> mix(xuPresets[j].bg, WHITE, 0.12f)
                else -> mix(xuPresets[j].surface, WHITE, 0.12f)
            }
            dot(c, x, y, sw * 0.42f, col)
            ring(c, x, y, sw * 0.42f, alpha(WHITE, 0.25f), d)
            val selA = if (j == next) blend else if (j == i) 1f - blend else 0f
            if (selA > 0.01f) ring(c, x, y, sw * 0.62f, alpha(INK, selA), d * 2f)
            if (row == 0 && j == next) { tapX = x; tapY = y }
        }
    }
    // Corner rounding slider.
    val sy = top + rowH * 3.7f
    val sl = l + (r - l) * 0.12f
    val sr = r - (r - l) * 0.1f
    rr(c, sl - sw * 0.25f, sy - sw * 0.25f, sl + sw * 0.25f, sy + sw * 0.25f, sw * 0.04f * pal.round * 2f, MUTED)
    rr(c, sl + sw * 0.6f, sy - d, sr, sy + d, d, 0xFF3A4656.toInt())
    val kx = lerp(sl + sw * 0.6f, sr, (pal.round / 1.5f).coerceIn(0f, 1f))
    rr(c, sl + sw * 0.6f, sy - d, kx, sy + d, d, pal.primary)
    dot(c, kx, sy, sw * 0.26f, INK)
    // A finger taps the next accent just before the app repaints.
    val tap = window(f, 0.42f, 0.5f, 0.72f, 0.82f)
    if (tap > 0.01f) {
        val press = smooth(0.5f, 0.64f, f)
        AudioAppKit.finger(c, tapX + sw * 0.15f, tapY + sw * 0.2f, sw * 0.45f, press * tap)
    }
}

// ---- Language ----------------------------------------------------------------------------------------

private val xuCodes = arrayOf("EN", "UA", "繁", "AR")
private val xuTitles = arrayOf("Aa Bb", "Її Єє", "文字", "أ ب ت")
private val xuRows = arrayOf(
    arrayOf("Cc Dd", "Ee Ff", "Gg Hh", "Ii Jj", "Kk Ll"),
    arrayOf("Ґґ Бб", "Жж Шш", "Щщ Юю", "Яя Ьь", "Дд Зз"),
    arrayOf("遊戲", "設定", "畫面", "聲音", "語言"),
    arrayOf("ث ج", "ح خ", "د ذ", "ر ز", "س ش")
)

/** The settings list in script [lang] (0 Latin, 1 Cyrillic, 2 Chinese, 3 Arabic, laid out right to left). */
private fun xuLanguageScreen(c: Canvas, s: RectF, lang: Int, a: Float) {
    val u = s.width() / 20f
    val rtl = lang == 3
    fun x(px: Float) = if (rtl) s.left + s.right - px else px
    val start = if (rtl) Paint.Align.RIGHT else Paint.Align.LEFT
    val ink = alpha(INK, a)
    // Title and the language badge, as in the language picker.
    label(c, xuTitles[lang], x(s.left + u * 1.4f), s.top + u * 3.6f, u * 1.7f, ink, start)
    val bx = x(s.right - u * 2.6f)
    rr(c, bx - u * 1.6f, s.top + u * 2.6f, bx + u * 1.6f, s.top + u * 4.6f, u, alpha(TEAL, 0.25f * a))
    rrStroke(c, bx - u * 1.6f, s.top + u * 2.6f, bx + u * 1.6f, s.top + u * 4.6f, u, alpha(TEAL, a), AudioAppKit.dp)
    label(c, xuCodes[lang], bx, s.top + u * 3.6f, u * 0.95f, alpha(TEAL, a))
    for (i in 0 until 5) {
        val top = s.top + u * (6.2f + i * 3.6f)
        rr(c, s.left + u, top, s.right - u, top + u * 3f, u * 0.9f, alpha(0xFF17202C.toInt(), a))
        val ix = x(s.left + u * 2.6f)
        dot(c, ix, top + u * 1.5f, u * 0.85f, alpha(AudioAppKit.coverColor(i + 2), a))
        label(c, xuRows[lang][i], x(s.left + u * 4.2f), top + u * 1.2f, u * 1.3f, ink, start)
        val bl = if (rtl) s.right - u * 4.2f - u * 4.5f else s.left + u * 4.2f
        bar(c, bl, top + u * 2.4f, u * 4.5f, u * 0.4f, alpha(MUTED, 0.8f * a))
        // A switch at the end of the row: on for every other row.
        val on = i % 2 == 0
        val sx = x(s.right - u * 3f)
        rr(c, sx - u * 1.2f, top + u * 0.95f, sx + u * 1.2f, top + u * 2.05f, u * 0.55f, alpha(if (on) TEAL else 0xFF3A4656.toInt(), a))
        val knob = if (on == !rtl) sx + u * 0.6f else sx - u * 0.6f
        dot(c, knob, top + u * 1.5f, u * 0.42f, alpha(WHITE, a))
    }
}

/** Language: the same settings screen, in English, then in Ukrainian, Chinese and Arabic (mirrored, right to left). */
internal val xuLanguage = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    XaKit.closePhone(c, h, w / 2f)
    AudioAppKit.beginScreen(c, AudioAppKit.APP_BG)
    AudioAppKit.statusBar(c, screen)
    if (!after) {
        xuLanguageScreen(c, screen, 0, 1f)
    } else {
        val k = t / 2.4f
        val lang = 1 + k.toInt() % 3
        val f = frac(k)
        val a = smooth(0f, 0.12f, f) * (1f - smooth(0.88f, 1f, f))
        xuLanguageScreen(c, screen, lang, a)
    }
    AudioAppKit.endScreen(c, false)
}

// ---- Background shading ------------------------------------------------------------------------------

/** Background shading: the same library over the user's picture, lightly shaded (left) or heavily (right). */
private val xuBackgroundDim = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    XaKit.closePhone(c, h, w / 2f)
    AudioAppKit.beginScreen(c)
    val s = screen
    val u = s.width() / 20f
    xuRect.set(s.left, s.top, s.right, min(s.bottom, s.top + s.width() * 1.35f))
    fill.color = 0xFF0F1B2B.toInt()
    c.drawRect(s, fill)
    AudioAppKit.artBackground(c, xuRect, t, true)
    val dim = if (after) 0.7f else 0.1f
    fill.color = alpha(BLACK, dim)
    c.drawRect(s, fill)
    AudioAppKit.statusBar(c, s)
    val y = s.top + u * 3.2f
    dot(c, s.left + u * 2f, y, u * 0.9f, TEAL)
    dot(c, s.left + u * 2f, y, u * 0.38f, AudioAppKit.APP_BG)
    bar(c, s.left + u * 3.5f, y, u * 6f, u * 0.75f, INK)
    val gap = u * 0.8f
    val tw = (s.width() - gap * 5f) / 4f
    val th = tw * 1.38f
    for (row in 0 until 2) {
        val top = s.top + u * 5.4f + row * (th + u * 1.7f)
        for (k in 0 until 4) {
            val l = s.left + gap + k * (tw + gap)
            AudioAppKit.cover(c, l, top, l + tw, top + th, row * 4 + k, u * 0.45f)
            bar(c, l + u * 0.1f, top + th + u * 0.75f, tw * (0.5f + 0.35f * ((row * 4 + k) * 37 % 10) / 10f), u * 0.45f, alpha(INK, 0.85f))
        }
    }
    AudioAppKit.endScreen(c, false)
    val tx = if (after) w * 0.86f else w * 0.14f
    xuShadeIcon(c, tx, h * 0.4f, h * 0.1f, dim)
    Ck.d = d
    Ck.tag(c, if (after) "70%" else "10%", tx, h * 0.6f, h * 0.075f, if (after) AMBER else TEAL)
}

/** A round picture icon with a shade drawn over it by [dim]. */
private fun xuShadeIcon(c: Canvas, x: Float, y: Float, r: Float, dim: Float) {
    dot(c, x, y, r, 0xFF5B7FA6.toInt())
    dot(c, x + r * 0.3f, y - r * 0.25f, r * 0.25f, 0xFFFFE0A8.toInt())
    xuRect.set(x - r, y - r, x + r, y + r)
    fill.color = 0xFF243A57.toInt()
    c.drawArc(xuRect, 20f, 140f, false, fill)
    dot(c, x, y, r, alpha(BLACK, dim))
    ring(c, x, y, r, alpha(INK, 0.6f), AudioAppKit.dp * 1.2f)
}

// ---- Side artwork shading ----------------------------------------------------------------------------

/** Side artwork shading: the artwork beside the 4:3 game picture, lightly shaded (left) or heavily (right). */
private val xuSideArtworkDim = PreviewDrawer { c, w, h, t, after, scene, d ->
    xuRect.set(0f, 0f, w, h)
    AudioAppKit.artBackground(c, xuRect, t, true)
    val gw = h * 4f / 3f
    val gl = (w - gw) / 2f
    val dim = if (after) 0.7f else 0.1f
    fill.color = alpha(BLACK, dim)
    c.drawRect(0f, 0f, gl, h, fill)
    c.drawRect(gl + gw, 0f, w, h, fill)
    xuRect.set(gl, 0f, gl + gw, h)
    AudioAppKit.game(c, scene, xuRect, t)
    line(c, gl, 0f, gl, h, 0x66000000, d * 2f)
    line(c, gl + gw, 0f, gl + gw, h, 0x66000000, d * 2f)
    Ck.d = d
    val tx = if (after) gl + gw + gl / 2f else gl / 2f
    Ck.tag(c, if (after) "70%" else "10%", tx, h * 0.86f, min(h * 0.06f, gl * 0.18f), if (after) AMBER else TEAL)
}

// ---- Sound volume ------------------------------------------------------------------------------------

/**
 * App sound volume: every tap makes a sound; the waves and the level meter are small on the quiet side and
 * large on the loud one.
 */
private val xuSoundVolume = PreviewDrawer { c, w, h, t, after, _, d ->
    Ck.begin(c, w, h, d, panel = true)
    AudioAppKit.dp = d
    val period = 1.3f
    val p = frac(t / period) * period
    val env = exp(-p * 3.2f)
    val level = if (after) 1f else 0.28f
    val color = if (after) AMBER else TEAL
    val cy = h * 0.46f
    // The wave across the panel, louder on the right.
    val amp = h * 0.2f * level * (0.35f + 0.65f * env)
    AudioAppKit.wave(c, w * 0.2f, w * 0.8f, cy, amp, 5f, t * 9f, alpha(color, 0.9f), d * 2f)
    AudioAppKit.wave(c, w * 0.2f, w * 0.8f, cy, amp * 0.55f, 7f, -t * 7f, alpha(color, 0.4f), d * 1.4f)
    // A speaker at each end facing in, with its own arcs and meter.
    val sx = if (after) w * 0.9f else w * 0.1f
    c.save()
    if (after) c.scale(-1f, 1f, sx, cy)
    AudioAppKit.speaker(c, sx - h * 0.02f, cy, h * 0.16f, INK)
    AudioAppKit.soundArcs(c, sx + h * 0.02f, cy, h * 0.16f * (0.7f + 0.6f * level), color, 3, frac(t * 2f), (0.4f + 0.6f * env) * (0.35f + 0.65f * level))
    c.restore()
    // Ten-segment meter under the speaker; the lit part follows the volume and pulses with each tap.
    val segs = 10
    val mw = h * 0.42f
    val ml = sx - mw / 2f
    val my = h * 0.84f
    val lit = (segs * level * (0.75f + 0.25f * env) + 0.5f).toInt()
    for (i in 0 until segs) {
        val x = ml + mw * i / segs
        val bh = h * (0.03f + 0.012f * i)
        val col = if (i < lit) mix(TEAL, AMBER, i / (segs - 1f)) else 0xFF2A3442.toInt()
        rr(c, x, my - bh, x + mw / segs * 0.7f, my, d, col)
    }
    // A tap mark above the speaker at each sound.
    val tap = window(p / period, 0f, 0.04f, 0.2f, 0.35f)
    if (tap > 0.01f) {
        val k = smooth(0f, 0.3f, p / period)
        ring(c, sx, cy, h * (0.12f + 0.16f * k), alpha(color, tap * (1f - k)), d * 2f)
    }
    Ck.tag(c, if (after) "100%" else "25%", if (after) w * 0.72f else w * 0.28f, h * 0.12f, h * 0.07f, color)
}

internal val extraAppUiEntries: List<Pair<Int, CustomPreview>> by lazy {
    listOf(
        com.sbro.emucorev.R.string.help_app_language to CustomPreview(
            xuLanguage, layout = PreviewLayout.SideBySide, labelText = previewTexts("EN", "UA · 繁 · AR")
        )
    )
}
