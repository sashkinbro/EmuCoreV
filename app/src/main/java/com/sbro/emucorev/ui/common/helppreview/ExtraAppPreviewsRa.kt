// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.Paint
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.BLACK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.INK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.MUTED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.RED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.TEAL
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.alpha
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.dot
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.frac
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.glow
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.label
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.line
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.mix
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ring
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rr
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rrStroke
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.smooth
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.stroke
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.text
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.window
import kotlin.math.PI
import kotlin.math.sin

/*
 * RetroAchievements previews: each one is the game picture with the RetroAchievements overlay the option
 * controls (popups, badges, trackers, sounds, the hardcore lock). They loop on a shared 4.4 s cycle in which an
 * achievement unlocks at UNLOCK.
 */

private const val RA_CYCLE = 4.4f
private const val RA_UNLOCK = 0.9f
private const val GOLD = 0xFFFFC94D.toInt()
private val raOpts = SceneOptions()

private fun raBegin(c: Canvas, w: Float, h: Float, t: Float, scene: MiniScene, d: Float) {
    AudioAppKit.dp = d
    Ck.d = d
    scene.draw(c, w, h, t, raOpts)
}

/** Seconds into the current cycle. */
private fun raPhase(t: Float) = frac(t / RA_CYCLE) * RA_CYCLE

/** The popup's slide: in after the unlock, held, then out. */
private fun raToastK(p: Float): Float =
    smooth(RA_UNLOCK, RA_UNLOCK + 0.4f, p) * (1f - smooth(3.4f, 3.8f, p))

/** A small corner chip: a trophy and the unlocked count, which ticks up at the unlock either way. */
private fun raCounter(c: Canvas, w: Float, h: Float, p: Float) {
    val n = if (p >= RA_UNLOCK) "8/40" else "7/40"
    val s = h * 0.055f
    text.textSize = s
    val tw = text.measureText(n)
    val l = w * 0.03f
    val top = h * 0.05f
    val r = l + s * 2.6f + tw
    rr(c, l, top, r, top + s * 2f, s, 0xCC0E151F.toInt())
    rrStroke(c, l, top, r, top + s * 2f, s, alpha(GOLD, 0.5f), AudioAppKit.dp)
    XaKit.trophy(c, l + s * 1.2f, top + s * 1.05f, s * 1.3f, GOLD)
    label(c, n, l + s * 2.1f, top + s, s, INK, Paint.Align.LEFT)
    val pop = window(p, RA_UNLOCK, RA_UNLOCK + 0.1f, RA_UNLOCK + 0.5f, RA_UNLOCK + 0.9f)
    if (pop > 0.01f) glow(c, (l + r) / 2f, top + s, s * 2.5f, GOLD, pop)
}

/** Enable RetroAchievements: the unlock pops up and is counted; when off nothing is tracked at all. */
private val raEnabled = PreviewDrawer { c, w, h, t, on, scene, d ->
    raBegin(c, w, h, t, scene, d)
    val p = raPhase(t)
    if (on) {
        XaKit.toast(c, w, h, raToastK(p), XaKit.TOAST_ACHIEVEMENT, "+10")
        raCounter(c, w, h, p)
    } else {
        // A grey trophy with a ban sign: no tracking.
        val x = w * 0.03f + h * 0.08f
        val y = h * 0.13f
        val s = h * 0.09f
        dot(c, x, y, s * 0.9f, 0xCC0E151F.toInt())
        XaKit.trophy(c, x, y + s * 0.05f, s * 1.1f, MUTED)
        Ck.ban(c, x, y, s * 0.9f, RED, 0.9f)
    }
}

/** Hardcore: save-state loading, cheats and slow motion are crossed out, the session earns hardcore points. */
private val raHardcore = PreviewDrawer { c, w, h, t, on, scene, d ->
    raBegin(c, w, h, t, scene, d)
    val p = raPhase(t)
    // A menu strip along the bottom with the three tools hardcore takes away.
    val s = h * 0.13f
    val gap = s * 1.6f
    val cy = h * 0.83f
    val l = w / 2f - gap * 1.5f
    rr(c, l - s * 0.1f, cy - s * 0.75f, l + gap * 3f + s * 0.1f, cy + s * 0.75f, s * 0.4f, 0xD90E151F.toInt())
    rrStroke(c, l - s * 0.1f, cy - s * 0.75f, l + gap * 3f + s * 0.1f, cy + s * 0.75f, s * 0.4f, 0xFF35425A.toInt(), d)
    val tapIndex = (t / RA_CYCLE).toInt() % 3
    for (i in 0 until 3) {
        val x = l + gap * (i + 0.5f)
        val tapped = i == tapIndex
        val tapK = if (tapped) window(p, 1.6f, 1.7f, 2.3f, 2.6f) else 0f
        val shake = if (on && tapped) sin(p * 60f) * s * 0.08f * tapK else 0f
        val col = if (on) MUTED else INK
        when (i) {
            0 -> AudioAppKit.saveLoad(c, x + shake, cy, s * 0.9f, col, save = false)
            1 -> raWand(c, x + shake, cy, s * 0.85f, col)
            else -> label(c, "0.5×", x + shake, cy, s * 0.42f, col)
        }
        if (on) {
            Ck.ban(c, x + shake, cy, s * 0.55f, RED, 0.85f + 0.15f * tapK)
        } else {
            if (tapK > 0.01f) glow(c, x, cy, s * 0.9f, TEAL, tapK)
            dot(c, x + s * 0.42f, cy - s * 0.42f, s * 0.16f, GREEN)
            AudioAppKit.check(c, x + s * 0.42f, cy - s * 0.42f, s * 0.2f, 0xFF0B1A10.toInt())
        }
        if (tapped && tapK > 0.01f) AudioAppKit.finger(c, x + s * 0.2f, cy + s * 0.3f, s * 0.32f, smooth(1.6f, 1.9f, p) * tapK)
    }
    // The badge in the corner: gold HC when hardcore, a plain trophy otherwise.
    val bx = w * 0.88f
    val by = h * 0.13f
    if (on) {
        glow(c, bx, by, h * 0.14f, GOLD, 0.6f + 0.3f * sin(t * 3f))
        rr(c, bx - h * 0.1f, by - h * 0.055f, bx + h * 0.1f, by + h * 0.055f, h * 0.055f, mix(GOLD, BLACK, 0.2f))
        label(c, "HC", bx, by, h * 0.06f, 0xFF1A1205.toInt())
    } else {
        dot(c, bx, by, h * 0.065f, 0xCC0E151F.toInt())
        XaKit.trophy(c, bx, by + h * 0.005f, h * 0.08f, 0xFFC9CED6.toInt())
    }
}

/** A magic wand: cheats. */
private fun raWand(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
    line(c, x - s * 0.32f, y + s * 0.32f, x + s * 0.12f, y - s * 0.12f, color, s * 0.11f)
    AudioAppKit.star(c, x + s * 0.2f, y - s * 0.2f, s * 0.42f, color)
}

/** Achievement notifications: the popup on unlock; when off the unlock is still counted, silently. */
private val raAchievementNotifications = PreviewDrawer { c, w, h, t, on, scene, d ->
    raBegin(c, w, h, t, scene, d)
    val p = raPhase(t)
    if (on) XaKit.toast(c, w, h, raToastK(p), XaKit.TOAST_ACHIEVEMENT, "+10")
    raCounter(c, w, h, p)
}

/** Leaderboard notifications: a popup when an attempt starts, then one with the submitted result. */
private val raLeaderboardNotifications = PreviewDrawer { c, w, h, t, on, scene, d ->
    raBegin(c, w, h, t, scene, d)
    val p = frac(t / 5.2f) * 5.2f
    if (on) {
        val start = smooth(0.3f, 0.65f, p) * (1f - smooth(1.9f, 2.25f, p))
        val done = smooth(2.6f, 2.95f, p) * (1f - smooth(4.6f, 4.95f, p))
        XaKit.toast(c, w, h, start, XaKit.TOAST_LB_START, "▶")
        XaKit.toast(c, w, h, done, XaKit.TOAST_LB_SUBMIT, "1:23.4")
    }
}

/** Indicators: a challenge badge and a measured-progress ring that fills step by step. */
private val raIndicators = PreviewDrawer { c, w, h, t, on, scene, d ->
    raBegin(c, w, h, t, scene, d)
    if (!on) return@PreviewDrawer
    val s = h * 0.14f
    val y = h * 0.84f
    // Challenge: a badge with a pulsing outline while the challenge is active.
    val cx = w - s * 2.7f
    val pulse = 0.5f + 0.5f * sin(t * 4f)
    glow(c, cx, y, s * 1.1f, AMBER, 0.4f + 0.4f * pulse)
    rr(c, cx - s * 0.6f, y - s * 0.6f, cx + s * 0.6f, y + s * 0.6f, s * 0.16f, 0xFF2A1F0E.toInt())
    rrStroke(c, cx - s * 0.6f, y - s * 0.6f, cx + s * 0.6f, y + s * 0.6f, s * 0.16f, alpha(AMBER, 0.6f + 0.4f * pulse), d * 1.6f)
    AudioAppKit.star(c, cx, y, s * 0.8f, AMBER)
    // Measured progress: 6/10 to 10/10, one step every 0.9 s.
    val px = w - s * 1.1f
    val step = ((t / 0.9f).toInt() % 5) + 6
    val fill = (step - 1 + smooth(0f, 0.35f, frac(t / 0.9f))) / 10f
    dot(c, px, y, s * 0.62f, 0xCC0E151F.toInt())
    ring(c, px, y, s * 0.5f, 0xFF2A3442.toInt(), s * 0.14f)
    stroke.color = TEAL
    stroke.strokeWidth = s * 0.14f
    AudioAppKit.rect.set(px - s * 0.5f, y - s * 0.5f, px + s * 0.5f, y + s * 0.5f)
    c.drawArc(AudioAppKit.rect, -90f, 360f * fill, false, stroke)
    label(c, "$step", px, y - s * 0.08f, s * 0.42f, INK)
    label(c, "10", px, y + s * 0.26f, s * 0.22f, MUTED)
}

/** Trackers: the live time of a leaderboard attempt in the top corner, counting up. */
private val raTrackers = PreviewDrawer { c, w, h, t, on, scene, d ->
    raBegin(c, w, h, t, scene, d)
    if (!on) return@PreviewDrawer
    val run = frac(t / 30f) * 30f + 12f
    val secs = run.toInt()
    val tenths = ((run - secs) * 10f).toInt()
    val time = "0:" + (if (secs < 10) "0" else "") + secs + "." + tenths
    val s = h * 0.07f
    text.textSize = s
    val tw = text.measureText("0:00.0")
    val r = w - h * 0.04f
    val l = r - tw - s * 2.9f
    val top = h * 0.05f
    rr(c, l, top, r, top + s * 2f, s, 0xCC0E151F.toInt())
    rrStroke(c, l, top, r, top + s * 2f, s, alpha(TEAL, 0.55f), d)
    AudioAppKit.clock(c, l + s * 1.15f, top + s, s * 1.4f, TEAL, t * 4f)
    label(c, time, l + s * 2.2f, top + s, s, INK, Paint.Align.LEFT)
}

/** Sound effects: the unlock popup appears either way; on, the speaker plays a chime with it. */
internal val raSoundEffects = PreviewDrawer { c, w, h, t, on, scene, d ->
    raBegin(c, w, h, t, scene, d)
    val p = raPhase(t)
    XaKit.toast(c, w, h, raToastK(p), XaKit.TOAST_ACHIEVEMENT, "+10")
    val x = w * 0.88f
    val y = h * 0.82f
    val s = h * 0.15f
    dot(c, x, y, s * 0.75f, 0xCC0E151F.toInt())
    val chime = window(p, RA_UNLOCK, RA_UNLOCK + 0.15f, 2.4f, 3f)
    if (on) {
        glow(c, x, y, s * 1.2f, GOLD, chime)
        AudioAppKit.speaker(c, x - s * 0.12f, y, s * 0.7f, INK)
        AudioAppKit.soundArcs(c, x - s * 0.05f, y, s * 0.75f, GOLD, 3, frac(t * 2.2f), 0.25f + 0.75f * chime)
        // Notes rising from the speaker during the chime.
        for (i in 0 until 3) {
            val k = frac(p / 1.2f + i / 3f)
            val a = chime * sin(k * PI.toFloat())
            if (a > 0.01f) AudioAppKit.note(c, x - s * 0.3f + i * s * 0.35f, y - s * (0.7f + 1.4f * k), s * 0.32f, alpha(GOLD, a))
        }
    } else {
        AudioAppKit.speaker(c, x - s * 0.12f, y, s * 0.7f, MUTED)
        AudioAppKit.cross(c, x + s * 0.28f, y, s * 0.34f, RED, d * 2f)
    }
}

/**
 * Unofficial achievements: the official achievement unlocks either way (+10). With the option on, a second
 * popup follows for an achievement still in testing: it unlocks but gives no points (+0), counted apart.
 */
private val raUnofficial = PreviewDrawer { c, w, h, t, on, scene, d ->
    raBegin(c, w, h, t, scene, d)
    val p = raPhase(t)
    XaKit.toast(c, w, h, smooth(RA_UNLOCK, RA_UNLOCK + 0.4f, p) * (1f - smooth(2.0f, 2.3f, p)), XaKit.TOAST_ACHIEVEMENT, "+10")
    raCounter(c, w, h, p)
    if (on) {
        XaKit.toast(c, w, h, smooth(2.4f, 2.8f, p) * (1f - smooth(3.9f, 4.2f, p)), XaKit.TOAST_ACHIEVEMENT, "+0")
        // The unofficial count beside the main counter: a grey trophy with its own number.
        val s = h * 0.055f
        val l = w * 0.03f
        val top = h * 0.05f + s * 2.5f
        val n = if (p >= 2.4f) "1" else "0"
        text.textSize = s
        val r = l + s * 2.6f + text.measureText(n)
        rr(c, l, top, r, top + s * 2f, s, 0xCC0E151F.toInt())
        rrStroke(c, l, top, r, top + s * 2f, s, alpha(MUTED, 0.6f), AudioAppKit.dp)
        XaKit.trophy(c, l + s * 1.2f, top + s * 1.05f, s * 1.3f, MUTED)
        label(c, n, l + s * 2.1f, top + s, s, INK, Paint.Align.LEFT)
    }
}

/**
 * Encore mode: a finished set (40/40) played again. Off, reaching an earned achievement shows nothing; on, its
 * popup plays again (the replay arrow), while the counter and the original unlock stay unchanged.
 */
private val raEncore = PreviewDrawer { c, w, h, t, on, scene, d ->
    raBegin(c, w, h, t, scene, d)
    val p = raPhase(t)
    val s = h * 0.055f
    val n = "40/40"
    text.textSize = s
    val tw = text.measureText(n)
    val l = w * 0.03f
    val top = h * 0.05f
    val r = l + s * 2.6f + tw
    rr(c, l, top, r, top + s * 2f, s, 0xCC0E151F.toInt())
    rrStroke(c, l, top, r, top + s * 2f, s, alpha(GOLD, 0.5f), AudioAppKit.dp)
    XaKit.trophy(c, l + s * 1.2f, top + s * 1.05f, s * 1.3f, GOLD)
    label(c, n, l + s * 2.1f, top + s, s, INK, Paint.Align.LEFT)
    if (on) XaKit.toast(c, w, h, raToastK(p), XaKit.TOAST_ACHIEVEMENT, "↻")
}

internal val extraAppRaEntries: List<Pair<Int, CustomPreview>> by lazy {
    val offOn = R.string.help_preview_off to R.string.help_preview_on
    fun ra(d: PreviewDrawer) = CustomPreview(d, usesScene = true, layout = PreviewLayout.SideBySide, labels = offOn)
    listOf<Pair<Int, CustomPreview>>()
}
