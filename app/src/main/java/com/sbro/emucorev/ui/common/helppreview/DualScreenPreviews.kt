// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.Path
import android.graphics.RectF
import com.sbro.emucorev.R
import kotlin.math.sin

/*
 * Second-display previews. Two pictures recur: a clamshell handheld (game on top, companion
 * panel on the lower touch screen) and a phone next to a TV for an external display.
 */

private val topScreen = RectF()
private val bottomScreen = RectF()
private val body = RectF()
private val graphPath = Path()

/** A clamshell handheld centred in the frame; fills [topScreen] and [bottomScreen]. */
private fun clamshell(c: Canvas, w: Float, h: Float) {
    val th = h * 0.4f
    val tw = th * 16f / 9f
    val bh = h * 0.36f
    val bw = bh * 1.18f
    val cx = w / 2f
    val top = h * 0.05f
    body.set(cx - tw / 2f - h * 0.035f, top, cx + tw / 2f + h * 0.035f, top + th + h * 0.07f)
    Ck.fill.color = Ck.BODY
    c.drawRoundRect(body, h * 0.04f, h * 0.04f, Ck.fill)
    Ck.stroke.color = Ck.BODY_RIM
    Ck.stroke.strokeWidth = 1.4f * Ck.d
    c.drawRoundRect(body, h * 0.04f, h * 0.04f, Ck.stroke)
    topScreen.set(cx - tw / 2f, top + h * 0.035f, cx + tw / 2f, top + h * 0.035f + th)
    val lowTop = body.bottom + h * 0.012f
    body.set(cx - bw / 2f - h * 0.05f, lowTop, cx + bw / 2f + h * 0.05f, lowTop + bh + h * 0.06f)
    Ck.fill.color = Ck.BODY
    c.drawRoundRect(body, h * 0.04f, h * 0.04f, Ck.fill)
    c.drawRoundRect(body, h * 0.04f, h * 0.04f, Ck.stroke)
    bottomScreen.set(cx - bw / 2f, lowTop + h * 0.03f, cx + bw / 2f, lowTop + h * 0.03f + bh)
    Ck.fill.color = Ck.SCREEN
    c.drawRect(topScreen, Ck.fill)
    c.drawRect(bottomScreen, Ck.fill)
}

/** The quick-actions panel in miniature: a cover, a title line and a grid of buttons. */
private fun miniDashboard(c: Canvas, r: RectF, a: Float, stats: Boolean = false, t: Float = 0f) {
    val s = r.height()
    Ck.fill.color = Ck.alpha(0xFF3C5A7A.toInt(), a)
    Ck.rect.set(r.left + s * 0.08f, r.top + s * 0.1f, r.left + s * 0.3f, r.top + s * 0.4f)
    c.drawRoundRect(Ck.rect, s * 0.03f, s * 0.03f, Ck.fill)
    Ck.fill.color = Ck.alpha(Ck.INK, 0.55f * a)
    Ck.rect.set(r.left + s * 0.36f, r.top + s * 0.14f, r.right - s * 0.1f, r.top + s * 0.2f)
    c.drawRoundRect(Ck.rect, s * 0.03f, s * 0.03f, Ck.fill)
    if (stats) {
        // A live FPS line under the title.
        Ck.stroke.color = Ck.alpha(Ck.GREEN, a)
        Ck.stroke.strokeWidth = 1.6f * Ck.d
        graphPath.reset()
        val l = r.left + s * 0.36f
        val gw = r.right - s * 0.1f - l
        for (i in 0..20) {
            val x = l + gw * i / 20f
            val y = r.top + s * 0.32f - s * 0.05f * sin(t * 3f + i * 0.7f) * 0.6f
            if (i == 0) graphPath.moveTo(x, y) else graphPath.lineTo(x, y)
        }
        c.drawPath(graphPath, Ck.stroke)
    }
    val cols = 3
    val gap = s * 0.05f
    val bw = (r.width() - s * 0.16f - gap * (cols - 1)) / cols
    for (row in 0 until 2) for (col in 0 until cols) {
        val l = r.left + s * 0.08f + col * (bw + gap)
        val tp = r.top + s * 0.5f + row * s * 0.22f
        Ck.fill.color = Ck.alpha(Ck.TEAL, 0.55f * a)
        Ck.rect.set(l, tp, l + bw, tp + s * 0.16f)
        c.drawRoundRect(Ck.rect, s * 0.08f, s * 0.08f, Ck.fill)
    }
}

/** A touch gamepad filling a small screen. */
private fun miniGamepad(c: Canvas, r: RectF, a: Float, t: Float) {
    val press = ((t * 1.6f).toInt() % 4)
    Ck.miniOverlay(c, r, a, press, Ck.window(Ck.frac(t * 1.6f), 0.1f, 0.6f, 0.1f))
    Ck.stick(c, r.centerX(), r.top + r.height() * 0.78f, r.height() * 0.13f, sin(t * 1.3f) * 0.7f, 0f, a)
}

/** Second display: the game on the phone and the panel on the TV, or the other way round. */
internal val dualShowGameDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    Ck.tv(c, w * 0.62f, h * 0.42f, w * 0.56f, h * 0.56f)
    val tvScreen = RectF(Ck.screen)
    if (!after) {
        Ck.fill.color = Ck.SCREEN
        c.drawRect(tvScreen, Ck.fill)
        miniDashboard(c, tvScreen, 1f)
    }
    val save = Ck.phoneBegin(c, w * 0.2f, h * 0.7f, w * 0.3f, h * 0.3f, 0f)
    val phone = RectF(Ck.screen)
    c.save()
    c.clipRect(phone)
    if (after) {
        Ck.fill.color = Ck.SCREEN
        c.drawRect(phone, Ck.fill)
        Ck.miniOverlay(c, phone, 1f, ((t * 1.5f).toInt() % 4), Ck.window(Ck.frac(t * 1.5f), 0.1f, 0.6f, 0.1f))
    } else {
        Ck.miniGame(c, phone, 1f)
        Ck.miniOverlay(c, phone, 0.75f)
    }
    c.restore()
    c.restoreToCount(save)
    // The picture travelling to the TV.
    if (after) {
        val p = Ck.frac(t / 3f)
        val k = Ck.window(p, 0.05f, 0.4f, 0.1f)
        if (k > 0f) Ck.arrow(c, w * 0.34f, h * 0.62f, w * 0.42f, h * 0.5f, Ck.alpha(Ck.AMBER, k), 3f * Ck.d)
    }
}

/** Start on the second display: a launched game opens on the phone, or straight on the TV. */
internal val dualStartDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    val p = Ck.frac(t / 3.2f)
    val launched = p > 0.35f
    Ck.tv(c, w * 0.62f, h * 0.42f, w * 0.56f, h * 0.56f)
    val tvScreen = RectF(Ck.screen)
    if (!(after && launched)) {
        Ck.fill.color = Ck.SCREEN
        c.drawRect(tvScreen, Ck.fill)
        if (launched) miniDashboard(c, tvScreen, 1f)
    }
    val save = Ck.phoneBegin(c, w * 0.2f, h * 0.7f, w * 0.3f, h * 0.3f, 0f)
    val phone = RectF(Ck.screen)
    c.save()
    c.clipRect(phone)
    if (!launched) {
        // The library: three covers, the middle one gets tapped.
        val cw = phone.height() * 0.5f
        for (k in 0 until 3) {
            val l = phone.centerX() - cw * 1.7f + k * cw * 1.2f
            Ck.fill.color = if (k == 1) 0xFF4F7FA8.toInt() else 0xFF34485E.toInt()
            Ck.rect.set(l, phone.top + phone.height() * 0.2f, l + cw, phone.top + phone.height() * 0.2f + cw * 1.3f)
            c.drawRoundRect(Ck.rect, cw * 0.08f, cw * 0.08f, Ck.fill)
        }
        val tap = Ck.window(p, 0.15f, 0.33f, 0.05f)
        Ck.finger(c, phone.centerX(), phone.top + phone.height() * 0.5f, phone.height() * 0.2f, tap)
    } else if (after) {
        Ck.fill.color = Ck.SCREEN
        c.drawRect(phone, Ck.fill)
        Ck.miniOverlay(c, phone, 1f)
    } else {
        Ck.miniGame(c, phone, 1f)
        Ck.miniOverlay(c, phone, 0.75f)
    }
    c.restore()
    c.restoreToCount(save)
}

/** Companion modes: the lower screen with quick actions, or with a full touch gamepad. */
internal val dualModeDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    clamshell(c, w, h)
    Ck.miniGame(c, topScreen, 1f)
    if (after) miniGamepad(c, bottomScreen, 1f, t) else miniDashboard(c, bottomScreen, 1f)
}

/** Keep the main overlay: with the gamepad below, the top screen is clean or keeps its controls. */
internal val dualKeepOverlayDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    clamshell(c, w, h)
    Ck.miniGame(c, topScreen, 1f)
    if (after) Ck.miniOverlay(c, topScreen, 0.8f)
    miniGamepad(c, bottomScreen, 1f, t)
}

/** Touchpad sensitivity: the same swipe below turns the view above a little or a lot. */
internal class DualTouchpadDrawer : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = true)
        clamshell(c, w, h)
        val swipe = sin(t * 1.4f)
        val gain = if (after) 1f else 0.4f
        // The view: a skyline sliding with the turn.
        c.save()
        c.clipRect(topScreen)
        Ck.miniGame(c, topScreen, 1f)
        val shift = swipe * gain * topScreen.width() * 0.3f
        Ck.fill.color = 0xFF16202C.toInt()
        for (k in -2..6) {
            val bx = topScreen.left + k * topScreen.width() * 0.18f + shift
            val bh = topScreen.height() * (0.18f + 0.08f * ((k + 7) % 3))
            c.drawRect(bx, topScreen.top + topScreen.height() * 0.62f - bh, bx + topScreen.width() * 0.12f, topScreen.top + topScreen.height() * 0.62f, Ck.fill)
        }
        Ck.reticle(c, topScreen.centerX(), topScreen.centerY(), topScreen.height() * 0.09f, if (after) Ck.AMBER else Ck.TEAL)
        c.restore()
        // The pad with the finger.
        Ck.card(c, bottomScreen.left + 4f * Ck.d, bottomScreen.top + 4f * Ck.d, bottomScreen.right - 4f * Ck.d, bottomScreen.bottom - 4f * Ck.d, 8f * Ck.d)
        val fx = bottomScreen.centerX() + swipe * bottomScreen.width() * 0.28f
        Ck.finger(c, fx, bottomScreen.centerY(), bottomScreen.height() * 0.16f, 1f)
    }
}

/** Dimming: the lower screen stays lit, or fades to black after a while and wakes on a tap. */
internal val dualDimDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    clamshell(c, w, h)
    Ck.miniGame(c, topScreen, 1f)
    miniDashboard(c, bottomScreen, 1f)
    if (after) {
        val p = Ck.frac(t / 4f)
        val dark = Ck.window(p, 0.25f, 0.85f, 0.12f)
        if (dark > 0f) {
            Ck.fill.color = Ck.alpha(Ck.BLACK, 0.92f * dark)
            c.drawRect(bottomScreen, Ck.fill)
        }
        val tap = Ck.window(p, 0.82f, 0.92f, 0.03f)
        if (tap > 0f) Ck.finger(c, bottomScreen.centerX(), bottomScreen.centerY(), bottomScreen.height() * 0.16f, tap)
    }
}

/** Performance stats: the panel without or with a live FPS line. */
internal val dualStatsDrawer = PreviewDrawer { c, w, h, t, after, _, density ->
    Ck.begin(c, w, h, density, panel = true)
    clamshell(c, w, h)
    Ck.miniGame(c, topScreen, 1f)
    miniDashboard(c, bottomScreen, 1f, stats = after, t = t)
}

private val OFF_ON = R.string.help_preview_off to R.string.help_preview_on
private val SIDE = PreviewLayout.SideBySide

internal val dualScreenPreviews: List<Pair<Int, CustomPreview>> = listOf(
    R.string.help_dual_show_game to CustomPreview(dualShowGameDrawer, layout = SIDE, labels = OFF_ON),
    R.string.help_dual_start_on_second to CustomPreview(dualStartDrawer, layout = SIDE, labels = OFF_ON),
    R.string.help_dual_mode to CustomPreview(
        dualModeDrawer, layout = SIDE,
        labels = R.string.settings_companion_mode_dashboard to R.string.companion_mode_gamepad
    ),
    R.string.help_dual_keep_main_overlay to CustomPreview(dualKeepOverlayDrawer, layout = SIDE, labels = OFF_ON),
    R.string.help_dual_touchpad_sensitivity to CustomPreview(
        DualTouchpadDrawer(), layout = SIDE,
        labels = R.string.help_preview_less to R.string.help_preview_more
    ),
    R.string.help_dual_dim_after to CustomPreview(
        dualDimDrawer, layout = SIDE,
        labelText = PreviewLabelText {
            it.getString(R.string.dual_dim_never) to it.getString(R.string.controls_seconds_value, 30)
        }
    ),
    R.string.settings_companion_show_performance_desc to CustomPreview(dualStatsDrawer, layout = SIDE, labels = OFF_ON)
)
