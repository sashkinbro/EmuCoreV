// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.Paint
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.INK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.MUTED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.RED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.TEAL
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.alpha
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.bar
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
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.smooth
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.stroke
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.window
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.min
import kotlin.math.sin

private fun xmBegin(c: Canvas, w: Float, h: Float, d: Float) {
    Ck.begin(c, w, h, d, panel = true)
    AudioAppKit.dp = d
}

/** Moves along a wire from (x0) to (x1) while p goes a..b; returns -1 outside. */
private fun xmTravel(p: Float, a: Float, b: Float): Float = if (p < a || p > b) -1f else ease((p - a) / (b - a))

/** The emulator node: a chip in a teal ring. */
private fun xmEmulator(c: Canvas, x: Float, y: Float, s: Float, lit: Float) {
    if (lit > 0.01f) glow(c, x, y, s * 0.9f, TEAL, lit)
    dot(c, x, y, s * 0.52f, 0xFF142030.toInt())
    ring(c, x, y, s * 0.52f, mix(0xFF35425A.toInt(), TEAL, 0.4f + 0.6f * lit), AudioAppKit.dp * 1.6f)
    AudioAppKit.chipIcon(c, x, y, s * 0.55f, TEAL)
}

/** The home router: a box with two antennas and blinking lights. */
private fun xmRouter(c: Canvas, x: Float, y: Float, s: Float, t: Float, lit: Float) {
    if (lit > 0.01f) glow(c, x, y, s * 0.9f, AMBER, lit)
    line(c, x - s * 0.3f, y - s * 0.12f, x - s * 0.4f, y - s * 0.55f, 0xFF8794A6.toInt(), s * 0.06f)
    line(c, x + s * 0.3f, y - s * 0.12f, x + s * 0.4f, y - s * 0.55f, 0xFF8794A6.toInt(), s * 0.06f)
    rr(c, x - s * 0.5f, y - s * 0.15f, x + s * 0.5f, y + s * 0.2f, s * 0.08f, 0xFF242E3D.toInt())
    rrStroke(c, x - s * 0.5f, y - s * 0.15f, x + s * 0.5f, y + s * 0.2f, s * 0.08f, 0xFF4A5668.toInt(), AudioAppKit.dp)
    for (i in 0 until 4) {
        val on = sin(t * 6f + i * 1.7f) > -0.2f
        dot(c, x - s * 0.3f + i * s * 0.2f, y + s * 0.03f, s * 0.04f, if (on) GREEN else 0xFF2E3A48.toInt())
    }
}

// ---- Network -----------------------------------------------------------------------------------------

/**
 * Intercept DHCP. Off: the PS2's request goes out to the router and the answer comes back the long way.
 * On: the emulator answers straight away and the console has its address much sooner.
 */
private val xmInterceptDhcp = PreviewDrawer { c, w, h, t, on, _, d ->
    xmBegin(c, w, h, d)
    val p = frac(t / 4.4f) * 4.4f
    val y = h * 0.46f
    val xa = w * 0.15f
    val xb = w * 0.5f
    val xc = w * 0.85f
    val s = h * 0.24f
    XaKit.wire(c, xa + s * 0.62f, y, xb - s * 0.55f, y, 0xFF3A4656.toInt())
    XaKit.wire(c, xb + s * 0.55f, y, xc - s * 0.55f, y, alpha(0xFF3A4656.toInt(), if (on) 0.4f else 1f))
    val ipAt = if (on) 1.5f else 2.9f
    val lit = smooth(ipAt, ipAt + 0.2f, p) * (1f - smooth(4.1f, 4.4f, p))
    XaKit.console(c, xa, y, s, lit)
    val emuLit = if (on) window(p, 0.85f, 0.95f, 1.2f, 1.5f) else 0f
    xmEmulator(c, xb, y, s, emuLit)
    val routerLit = if (on) 0f else window(p, 1.25f, 1.35f, 1.6f, 1.9f)
    xmRouter(c, xc, y, s, t, routerLit)
    if (on) {
        // A dim router: not asked.
        fill.color = 0x88080C13.toInt()
        c.drawCircle(xc, y, s * 0.7f, fill)
    }
    val ps = h * 0.055f
    // The request.
    xmTravel(p, 0.2f, 0.9f).let { k -> if (k >= 0f) XaKit.packet(c, "DHCP", lerp(xa + s * 0.6f, xb - s * 0.5f, k), y - s * 0.78f, ps, AMBER) }
    if (!on) {
        xmTravel(p, 0.9f, 1.4f).let { k -> if (k >= 0f) XaKit.packet(c, "DHCP", lerp(xb + s * 0.5f, xc - s * 0.5f, k), y - s * 0.78f, ps, AMBER) }
        xmTravel(p, 1.7f, 2.3f).let { k -> if (k >= 0f) XaKit.packet(c, "IP", lerp(xc - s * 0.5f, xb + s * 0.5f, k), y + s * 0.78f, ps, TEAL) }
        xmTravel(p, 2.3f, 2.9f).let { k -> if (k >= 0f) XaKit.packet(c, "IP", lerp(xb - s * 0.5f, xa + s * 0.6f, k), y + s * 0.78f, ps, TEAL) }
    } else {
        xmTravel(p, 0.95f, 1.5f).let { k -> if (k >= 0f) XaKit.packet(c, "IP", lerp(xb - s * 0.5f, xa + s * 0.6f, k), y + s * 0.78f, ps, TEAL) }
    }
    // The console's address once it arrives, with a check.
    if (lit > 0.01f) {
        val ty = y + s * 1.25f
        XaKit.packet(c, "IP", xa - ps * 0.8f, ty, ps * 1.1f, GREEN, lit)
        dot(c, xa + ps * 1.9f, ty, ps * 0.75f, alpha(GREEN, lit))
        AudioAppKit.check(c, xa + ps * 1.9f, ty, ps * 0.9f, alpha(0xFF0B1A10.toInt(), lit))
    }
    // A stopwatch shows how long the console waited.
    val wait = min(p, ipAt) / 2.9f
    val cx = xa
    val cy = h * 0.14f
    val r = h * 0.07f
    dot(c, cx, cy, r, 0xFF142030.toInt())
    ring(c, cx, cy, r, 0xFF35425A.toInt(), d * 1.4f)
    stroke.color = if (on) GREEN else AMBER
    stroke.strokeWidth = d * 2.4f
    AudioAppKit.rect.set(cx - r * 0.72f, cy - r * 0.72f, cx + r * 0.72f, cy + r * 0.72f)
    c.drawArc(AudioAppKit.rect, -90f, 360f * wait, false, stroke)
    rr(c, cx - r * 0.18f, cy - r * 1.32f, cx + r * 0.18f, cy - r * 1.08f, r * 0.06f, 0xFF35425A.toInt())
}

/** A terminal-style log card filling the bottom of the panel; returns the line height. */
private fun xmLogCard(c: Canvas, w: Float, h: Float): Float {
    val l = w * 0.07f
    val r = w * 0.93f
    val top = h * 0.58f
    val b = h * 0.94f
    rr(c, l, top, r, b, h * 0.04f, 0xFF0B1118.toInt())
    rrStroke(c, l, top, r, b, h * 0.04f, 0xFF2C3746.toInt(), AudioAppKit.dp)
    for (i in 0 until 3) dot(c, l + h * (0.05f + i * 0.035f), top + h * 0.045f, h * 0.011f, 0xFF3A4656.toInt())
    AudioAppKit.file(c, r - h * 0.06f, top + h * 0.05f, h * 0.07f, 0xFF3A4656.toInt())
    return (b - top - h * 0.09f) / 3.2f
}

/**
 * The DHCP / DNS logging previews: two exchanges between the PS2 and the network per loop; with logging on,
 * every packet that passes the emulator adds a line to the log below.
 */
private fun xmLogDrawer(dns: Boolean) = PreviewDrawer { c, w, h, t, on, _, d ->
    xmBegin(c, w, h, d)
    val cycle = 5.2f
    val loop = floor(t / cycle).toInt()
    val p = frac(t / cycle) * cycle
    val y = h * 0.29f
    val xa = w * 0.15f
    val xb = w * 0.5f
    val xc = w * 0.85f
    val s = h * 0.22f
    XaKit.wire(c, xa + s * 0.62f, y, xb - s * 0.55f, y, 0xFF3A4656.toInt())
    XaKit.wire(c, xb + s * 0.55f, y, xc - s * 0.55f, y, 0xFF3A4656.toInt())
    XaKit.console(c, xa, y, s)
    xmEmulator(c, xb, y, s, 0f)
    if (dns) {
        AudioAppKit.server(c, xc, y, s * 0.8f, 0xFF4A5668.toInt(), t)
    } else {
        xmRouter(c, xc, y, s, t, 0f)
    }
    val ps = h * 0.05f
    val tag = if (dns) "DNS" else "DHCP"
    val ask = if (dns) "?" else "DHCP"
    // Each exchange: a request left to right, then the reply right to left; a log line when each passes the emulator.
    val starts = floatArrayOf(0.2f, 2.6f)
    var lines = 0
    for (e in starts.indices) {
        val st = starts[e]
        val req = xmTravel(p, st, st + 1.0f)
        if (req >= 0f) XaKit.packet(c, ask, lerp(xa + s * 0.6f, xc - s * 0.6f, req), y - s * 0.8f, ps, AMBER)
        val rep = xmTravel(p, st + 1.2f, st + 2.2f)
        if (rep >= 0f) XaKit.packet(c, "IP", lerp(xc - s * 0.6f, xa + s * 0.6f, rep), y + s * 0.8f, ps, TEAL)
        if (p > st + 0.5f) lines++
        if (p > st + 1.7f) lines++
    }
    val lh = xmLogCard(c, w, h)
    val l = w * 0.07f + h * 0.05f
    val top = h * 0.58f + h * 0.09f
    if (on) {
        // The newest lines at the bottom; older lines scroll up and off.
        val first = (lines - 3).coerceAtLeast(0)
        for (i in first until lines) {
            val row = i - first
            val ly = top + lh * (row + 0.5f)
            val isReply = i % 2 == 1
            val col = if (isReply) TEAL else AMBER
            val et = starts[i / 2] + (if (isReply) 1.7f else 0.5f)
            val age = smooth(et, et + 0.3f, p)
            label(c, tag, l, ly, lh * 0.62f, alpha(col, 0.5f + 0.5f * age), Paint.Align.LEFT)
            AudioAppKit.text.textSize = lh * 0.62f
            val tw = AudioAppKit.text.measureText(tag)
            label(c, if (isReply) "◂" else "▸", l + tw + lh * 0.4f, ly, lh * 0.62f, alpha(col, age), Paint.Align.LEFT)
            bar(c, l + tw + lh * 1.3f, ly, w * (0.3f + 0.12f * ((i + loop) * 7 % 5) / 5f) * age, lh * 0.3f, alpha(INK, 0.55f))
        }
        // The cursor on the next line.
        if (frac(t * 1.6f) < 0.55f) rr(c, l, top + lh * (min(lines, 3) + 0.25f), l + lh * 0.35f, top + lh * (min(lines, 3) + 0.75f), lh * 0.05f, alpha(INK, 0.7f))
    } else {
        // Logging off: the log stays empty apart from the idle cursor.
        if (frac(t * 1.6f) < 0.55f) rr(c, l, top + lh * 0.25f, l + lh * 0.35f, top + lh * 0.75f, lh * 0.05f, alpha(MUTED, 0.6f))
    }
}

// ---- Frame generation --------------------------------------------------------------------------------

/**
 * Frame multiplier. A dot circles in a box: every shown frame leaves a mark, teal for the game's real frames,
 * amber for generated ones; below, the same frames scroll past on a timeline. ×2 adds one between two real
 * frames, ×4 adds three, so the motion is drawn twice as densely.
 */
private val xmFrameMultiplier = PreviewDrawer { c, w, h, t, after, _, d ->
    xmBegin(c, w, h, d)
    val m = if (after) 4 else 2
    val xc = if (after) w * 0.75f else w * 0.25f
    val realT = 0.42f
    val shown = realT / m
    val n = floor(t / shown).toInt()
    // The orbit.
    val oy = h * 0.4f
    val orr = h * 0.2f
    ring(c, xc, oy, orr, 0x22FFFFFF, d)
    val omega = 2f * PI.toFloat() / 3.4f
    for (j in 7 downTo 0) {
        val k = n - j
        if (k < 0) continue
        val ang = k * shown * omega - PI.toFloat() / 2f
        val x = xc + cos(ang) * orr
        val y = oy + sin(ang) * orr
        val real = k % m == 0
        val col = if (real) TEAL else AMBER
        val a = 1f - j / 8f
        if (j == 0) glow(c, x, y, h * 0.06f, col, 1f)
        dot(c, x, y, h * (if (j == 0) 0.035f else 0.022f), alpha(col, a))
    }
    Ck.tag(c, if (after) "120 FPS" else "60 FPS", xc, h * 0.08f, h * 0.06f, if (after) AMBER else TEAL)
    // The timeline: the frame now on screen sits under the playhead.
    val ty = h * 0.86f
    val px = (w * 0.5f) / (realT * 3.2f)
    line(c, 0f, ty, w, ty, 0xFF3A4656.toInt(), d * 1.4f)
    val k0 = n - ((xc / px) / shown).toInt() - 2
    val k1 = n + (((w - xc) / px) / shown).toInt() + 2
    for (k in k0..k1) {
        val x = xc + (k * shown - t) * px
        if (x < -h * 0.05f || x > w + h * 0.05f) continue
        val real = ((k % m) + m) % m == 0
        val bh = if (real) h * 0.16f else h * 0.1f
        val col = if (real) TEAL else AMBER
        val bw = h * 0.026f
        val hit = k == n
        rr(c, x - bw / 2f, ty - bh, x + bw / 2f, ty, bw * 0.3f, alpha(col, if (hit) 1f else 0.7f))
        if (hit) glow(c, x, ty - bh / 2f, bh * 0.6f, col, 0.8f)
    }
    line(c, xc, ty - h * 0.22f, xc, ty + h * 0.03f, alpha(INK, 0.8f), d * 1.4f)
}

/** Real-frame gaps (in output steps at the target rate) of a game whose speed keeps changing; loops. */
private val xmGaps = intArrayOf(2, 2, 3, 3, 4, 4, 2, 1, 1, 1, 2, 3)
private val xmGapStart = IntArray(xmGaps.size).also { a -> var s = 0; for (i in xmGaps.indices) { a[i] = s; s += xmGaps[i] } }
private val xmLoopSteps = xmGaps.sum()

/** The real-frame gap that covers output step [step] (any integer, wraps). */
private fun xmGapAt(step: Float): Int {
    val s = ((step % xmLoopSteps) + xmLoopSteps) % xmLoopSteps
    for (i in xmGaps.indices.reversed()) if (s >= xmGapStart[i]) return i
    return 0
}

/**
 * Adaptive target rate (×4 multiplier). The game's real frames (teal) arrive unevenly. Fixed always inserts
 * three generated frames (amber) per gap, so the output rate jumps with the game; a 60 Hz target generates only
 * what is needed, so frames land on an even grid and the rate line above stays flat at 60.
 */
private val xmTargetRate = PreviewDrawer { c, w, h, t, after, _, d ->
    xmBegin(c, w, h, d)
    val xp = if (after) w * 0.75f else w * 0.25f
    val stepT = 0.13f
    val gx = w * 0.042f
    val now = t / stepT
    // Rate graph.
    val gTop = h * 0.22f
    val gBot = h * 0.56f
    fun rateY(rate: Float) = gBot - (rate / 240f) * (gBot - gTop)
    line(c, 0f, gBot, w, gBot, 0xFF2A3442.toInt(), d)
    stroke.pathEffect = Ck.dashed()
    stroke.color = alpha(TEAL, 0.5f)
    stroke.strokeWidth = d
    c.drawLine(0f, rateY(60f), w, rateY(60f), stroke)
    stroke.pathEffect = null
    path.reset()
    var first = true
    var sx = -2f
    while (sx <= w / gx + 2f) {
        val step = now + (sx * gx - xp) / gx
        val gap = xmGaps[xmGapAt(floor(step))]
        val rate = if (after) 60f else 240f / gap
        val x = sx * gx
        if (first) { path.moveTo(x, rateY(rate)); first = false } else path.lineTo(x, rateY(rate))
        sx += 0.25f
    }
    stroke.color = if (after) TEAL else AMBER
    stroke.strokeWidth = d * 2.2f
    c.drawPath(path, stroke)
    // Timeline of frames.
    val ty = h * 0.88f
    line(c, 0f, ty, w, ty, 0xFF3A4656.toInt(), d * 1.4f)
    val lo = floor(now - xp / gx).toInt() - 4
    val hi = floor(now + (w - xp) / gx).toInt() + 4
    // Walk real frames from the gap containing lo.
    val gi0 = xmGapAt(lo.toFloat())
    val loopBase = floor(lo.toFloat() / xmLoopSteps).toInt() * xmLoopSteps
    var cur = loopBase + xmGapStart[gi0]
    var gi = gi0
    val bw = h * 0.024f
    while (cur <= hi) {
        val gap = xmGaps[gi]
        val x = xp + (cur - now) * gx
        rr(c, x - bw / 2f, ty - h * 0.15f, x + bw / 2f, ty, bw * 0.3f, alpha(TEAL, 0.9f))
        val extra = if (after) gap - 1 else 3
        for (j in 1..extra) {
            val gxp = x + gap * gx * j / (extra + 1)
            rr(c, gxp - bw / 2f, ty - h * 0.09f, gxp + bw / 2f, ty, bw * 0.3f, alpha(AMBER, 0.85f))
        }
        cur += gap
        gi = (gi + 1) % xmGaps.size
    }
    line(c, xp, gTop - h * 0.04f, xp, ty + h * 0.03f, alpha(INK, 0.7f), d * 1.4f)
    val gap = xmGaps[xmGapAt(floor(now))]
    val rate = if (after) 60 else 240 / gap
    dot(c, xp, rateY(rate.toFloat()), h * 0.022f, if (after) TEAL else AMBER)
    Ck.tag(c, "$rate Hz", xp, h * 0.09f, h * 0.06f, if (after) TEAL else AMBER)
}

// ---- Show controls -----------------------------------------------------------------------------------

private val xmLook = OverlayLook()
private val xmOpts = SceneOptions()

/** Show controls: the game with the touch controls over it, or the clean picture without them. */
private val xmShowControls = PreviewDrawer { c, w, h, t, after, scene, d ->
    Ck.begin(c, w, h, d, panel = false)
    scene.draw(c, w, h, t, xmOpts)
    if (after) {
        xmLook.reset()
        idlePlay(xmLook, t)
        drawOverlay(c, w, h, xmLook)
    }
}

// ---- Auto save ---------------------------------------------------------------------------------------

/**
 * Auto save on a 20-minute play timeline: saves land every [every] minutes (0 = auto save off), then the game
 * crashes at 17:12 and everything since the last save is lost, shown in red with the lost time.
 */
private fun xmAutoSave(every: Int, d: Float, c: Canvas, w: Float, h: Float, t: Float) {
    xmBegin(c, w, h, d)
    val cycle = 6.4f
    val p = frac(t / cycle) * cycle
    val l = w * 0.07f
    val r = w * 0.93f
    val y = h * 0.56f
    val span = 20f
    fun xAt(min: Float) = l + (r - l) * min / span
    val crashMin = 17.2f
    val run = smooth(0.2f, 4f, p) * crashMin
    val crashed = p > 4f
    val fade = 1f - smooth(6f, 6.4f, p)
    // Track and minute ticks.
    rr(c, l, y - h * 0.02f, r, y + h * 0.02f, h * 0.02f, 0xFF242E3D.toInt())
    for (m in 0..20 step 5) line(c, xAt(m.toFloat()), y + h * 0.05f, xAt(m.toFloat()), y + h * 0.08f, 0xFF3A4656.toInt(), d)
    rr(c, l, y - h * 0.02f, xAt(run), y + h * 0.02f, h * 0.02f, alpha(TEAL, fade))
    // Saves.
    var lastSave = 0f
    if (every > 0) {
        var m = every.toFloat()
        while (m < span) {
            val x = xAt(m)
            val reached = run >= m
            if (reached) lastSave = m
            val pop = if (reached) smooth(m, m + 0.6f, run) else 0f
            val s = h * 0.075f * (0.7f + 0.3f * pop) * (if (every < 4) 0.8f else 1f)
            if (pop > 0f && pop < 1f) glow(c, x, y - h * 0.15f, s * 2f, GREEN, (1f - pop) * fade)
            Ck.icon(c, Ck.ICON_SAVE, x, y - h * 0.15f, s, if (reached) GREEN else 0xFF3A4656.toInt(), if (reached) fade else 1f)
            line(c, x, y - h * 0.07f, x, y - h * 0.02f, alpha(if (reached) GREEN else 0xFF3A4656.toInt(), if (reached) fade else 1f), d)
            m += every
        }
    }
    // The playhead, then the crash.
    val hx = xAt(run)
    if (!crashed) {
        dot(c, hx, y, h * 0.035f, alpha(INK, fade))
    } else {
        val k = smooth(4f, 4.4f, p) * fade
        rr(c, xAt(lastSave), y - h * 0.028f, hx, y + h * 0.028f, h * 0.028f, alpha(RED, 0.85f * k))
        xmBolt(c, hx, y - h * 0.34f, h * 0.13f, alpha(RED, k))
        XaKit.burst(c, hx, y - h * 0.34f, h * 0.07f, smooth(4f, 4.8f, p), RED)
        // Back to the last save: an arrow and the lost time.
        val back = smooth(4.5f, 5.2f, p) * fade
        if (back > 0.01f) {
            val lost = crashMin - lastSave
            val mm = lost.toInt()
            val ss = ((lost - mm) * 60f + 0.5f).toInt()
            val txt = "−" + mm + ":" + (if (ss < 10) "0" else "") + ss
            val tx = (xAt(lastSave) + hx) / 2f
            Ck.tag(c, txt, tx.coerceIn(l + h * 0.16f, r - h * 0.16f), y + h * 0.28f, h * 0.065f, RED)
            if (lastSave > 0f) {
                Ck.arrow(c, hx, y + h * 0.12f, lerp(hx, xAt(lastSave), back), y + h * 0.12f, alpha(TEAL, back), d * 1.8f)
            }
        }
    }
    // A clock in the corner: play time.
    AudioAppKit.clock(c, l + h * 0.05f, h * 0.14f, h * 0.1f, MUTED, run)
    val mm = run.toInt()
    val ss = ((run - mm) * 60f).toInt()
    label(c, "" + mm + ":" + (if (ss < 10) "0" else "") + ss, l + h * 0.12f, h * 0.14f, h * 0.06f, INK, Paint.Align.LEFT)
}

/** A lightning bolt: the crash. */
private fun xmBolt(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
    path.reset()
    path.moveTo(x + s * 0.1f, y - s * 0.5f)
    path.lineTo(x - s * 0.28f, y + s * 0.06f)
    path.lineTo(x - s * 0.02f, y + s * 0.06f)
    path.lineTo(x - s * 0.12f, y + s * 0.5f)
    path.lineTo(x + s * 0.3f, y - s * 0.1f)
    path.lineTo(x + s * 0.04f, y - s * 0.1f)
    path.close()
    fill.color = color
    c.drawPath(path, fill)
}

private val xmAutoSaveToggle = PreviewDrawer { c, w, h, t, on, _, d -> xmAutoSave(if (on) 4 else 0, d, c, w, h, t) }
private val xmAutoSaveInterval = PreviewDrawer { c, w, h, t, longer, _, d -> xmAutoSave(if (longer) 10 else 2, d, c, w, h, t) }

internal val extraAppMiscEntries: List<Pair<Int, CustomPreview>> by lazy {
    val offOn = R.string.help_preview_off to R.string.help_preview_on
    listOf(
        R.string.help_app_show_controls to CustomPreview(xmShowControls, usesScene = true, labels = offOn)
    )
}
