// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.Paint
import com.sbro.emucorev.ui.common.helppreview.EmuKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.EmuKit.BLUE
import com.sbro.emucorev.ui.common.helppreview.EmuKit.CORAL
import com.sbro.emucorev.ui.common.helppreview.EmuKit.GOLD
import com.sbro.emucorev.ui.common.helppreview.EmuKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.EmuKit.INK
import com.sbro.emucorev.ui.common.helppreview.EmuKit.MUTED
import com.sbro.emucorev.ui.common.helppreview.EmuKit.SURFACE_HI
import com.sbro.emucorev.ui.common.helppreview.EmuKit.TEAL
import com.sbro.emucorev.ui.common.helppreview.EmuKit.alpha
import com.sbro.emucorev.ui.common.helppreview.EmuKit.ease
import com.sbro.emucorev.ui.common.helppreview.EmuKit.fill
import com.sbro.emucorev.ui.common.helppreview.EmuKit.frac
import com.sbro.emucorev.ui.common.helppreview.EmuKit.hash
import com.sbro.emucorev.ui.common.helppreview.EmuKit.path
import com.sbro.emucorev.ui.common.helppreview.EmuKit.rect
import com.sbro.emucorev.ui.common.helppreview.EmuKit.stroke
import kotlin.math.PI
import kotlin.math.floor
import kotlin.math.min
import kotlin.math.sin
import kotlin.math.sqrt

// Side-by-side diagrams: each picture is a whole little machine, so before and after are drawn in full.

private val PIN_SEQ = intArrayOf(0, 5, 2, 7, 4, 1, 6, 3)
private val THREAD_COLORS = intArrayOf(TEAL, AMBER, BLUE)
private val coreX = FloatArray(8)
private val coreY = FloatArray(8)
private val coreS = FloatArray(8)
private val coreLit = IntArray(8)
private val tokX = FloatArray(3)
private val tokY = FloatArray(3)
private val tokSmall = BooleanArray(3)

/**
 * Thread pinning: a phone CPU with four big cores (gold) and four little ones. Unpinned, the three emulator
 * threads get moved around by the system, sometimes onto little cores, and the frame rate wobbles; pinned,
 * each sits on a big core and the rate holds steady.
 */
internal val threadPinningPreview = CustomPreview(layout = PreviewLayout.SideBySide, drawer = { c, w, h, t, after, _, _ ->
    val u = h / 100f
    EmuKit.backdrop(c, w, h)
    val cx = w * 0.5f
    val cy = h * 0.42f
    val dw = min(w * 0.78f, h * 1.35f)
    val dh = h * 0.62f
    // The die.
    rect.set(cx - dw / 2f, cy - dh / 2f, cx + dw / 2f, cy + dh / 2f)
    fill.style = Paint.Style.FILL
    fill.color = 0xFF101925.toInt()
    c.drawRoundRect(rect, u * 4f, u * 4f, fill)
    stroke.strokeWidth = u * 0.7f
    stroke.color = if (after) alpha(AMBER, 0.35f + 0.15f * sin(t * 2f)) else 0x40FFFFFF
    c.drawRoundRect(rect, u * 4f, u * 4f, stroke)
    val big = min(dw / 4f * 0.74f, dh * 0.4f)
    for (j in 0 until 8) {
        val col = j % 4
        coreX[j] = cx - dw / 2f + dw * (0.125f + 0.25f * col)
        coreY[j] = if (j < 4) cy - dh * 0.2f else cy + dh * 0.25f
        coreS[j] = if (j < 4) big else big * 0.6f
        coreLit[j] = -1
    }
    // Where each thread is now, or where it is sliding to while the system moves it.
    var onBig = 0f
    for (k in 0 until 3) {
        if (after) {
            tokX[k] = coreX[k]; tokY[k] = coreY[k]; tokSmall[k] = false
            coreLit[k] = k
            onBig += 1f
            continue
        }
        val hop = t / 1.15f + k * 0.37f
        val n = floor(hop).toInt()
        val e = ease((frac(hop) - 0.65f) / 0.35f)
        val from = PIN_SEQ[(n + k * 3).mod(8)]
        val to = PIN_SEQ[(n + 1 + k * 3).mod(8)]
        tokX[k] = coreX[from] + (coreX[to] - coreX[from]) * e
        tokY[k] = coreY[from] + (coreY[to] - coreY[from]) * e
        val at = if (e > 0.5f) to else from
        tokSmall[k] = at >= 4
        coreLit[at] = k
        if (at < 4) onBig += 1f
    }
    for (j in 0 until 8) {
        val s = coreS[j]
        rect.set(coreX[j] - s / 2f, coreY[j] - s / 2f, coreX[j] + s / 2f, coreY[j] + s / 2f)
        fill.color = SURFACE_HI
        c.drawRoundRect(rect, s * 0.18f, s * 0.18f, fill)
        val lit = coreLit[j]
        stroke.color = when {
            lit >= 0 -> THREAD_COLORS[lit]
            j < 4 -> alpha(GOLD, 0.55f)
            else -> 0x40FFFFFF
        }
        stroke.strokeWidth = u * 0.6f
        c.drawRoundRect(rect, s * 0.18f, s * 0.18f, stroke)
    }
    for (k in 0 until 3) {
        val px = tokX[k]
        val py = tokY[k]
        val small = tokSmall[k]
        val r = if (small) big * 0.14f else big * 0.2f
        EmuKit.glow(c, px, py, r, if (small) alpha(THREAD_COLORS[k], 0.6f) else THREAD_COLORS[k])
        if (after) {
            // A pin holds the thread on its core.
            stroke.color = INK
            stroke.strokeWidth = u * 0.7f
            c.drawLine(px + r * 1.3f, py - r * 1.3f, px + r * 2.6f, py - r * 2.6f, stroke)
            fill.color = CORAL
            c.drawCircle(px + r * 2.8f, py - r * 2.8f, r * 0.75f, fill)
        }
    }
    val value = if (after) 60 else (46f + 14f * (onBig / 3f) + sin(t * 3f)).toInt().coerceAtMost(59)
    EmuKit.readout(c, cx, h * 0.87f, EmuKit.num(value), "FPS", if (after) GREEN else AMBER, u, 10f)
})

private val route = FloatArray(12)
private val segLen = FloatArray(5)
private val point = FloatArray(2)

/** Fills [point] with the spot [d] pixels along the first [count] points of [route]. */
private fun along(count: Int, d: Float) {
    var left = d
    for (i in 0 until count - 1) {
        val len = segLen[i]
        if (left <= len || i == count - 2) {
            val k = if (len > 0f) (left / len).coerceIn(0f, 1f) else 0f
            point[0] = route[i * 2] + (route[i * 2 + 2] - route[i * 2]) * k
            point[1] = route[i * 2 + 1] + (route[i * 2 + 3] - route[i * 2 + 1]) * k
            return
        }
        left -= len
    }
}

private fun measureRoute(count: Int): Float {
    var total = 0f
    for (i in 0 until count - 1) {
        val dx = route[i * 2 + 2] - route[i * 2]
        val dy = route[i * 2 + 3] - route[i * 2 + 1]
        segLen[i] = sqrt(dx * dx + dy * dy)
        total += segLen[i]
    }
    return total
}

/**
 * Fastmem: off, every memory access from the CPU takes a detour through a slow software handler (the gear)
 * before it reaches RAM; on, accesses go straight to RAM along a direct lane, many times faster.
 */
internal val fastmemPreview = CustomPreview(layout = PreviewLayout.SideBySide, drawer = { c, w, h, t, after, _, _ ->
    val u = h / 100f
    EmuKit.backdrop(c, w, h)
    val y = h * 0.36f
    val cpuX = w * 0.17f
    val ramX = w * 0.83f
    val chipS = h * 0.24f
    val count: Int
    if (after) {
        route[0] = cpuX + chipS * 0.7f; route[1] = y
        route[2] = ramX - h * 0.17f; route[3] = y
        count = 2
    } else {
        val dropY = h * 0.66f
        route[0] = cpuX + chipS * 0.7f; route[1] = y
        route[2] = w * 0.36f; route[3] = y
        route[4] = w * 0.36f; route[5] = dropY
        route[6] = w * 0.64f; route[7] = dropY
        route[8] = w * 0.64f; route[9] = y
        route[10] = ramX - h * 0.17f; route[11] = y
        count = 6
    }
    val total = measureRoute(count)
    // The lane.
    path.reset()
    path.moveTo(route[0], route[1])
    for (i in 1 until count) path.lineTo(route[i * 2], route[i * 2 + 1])
    stroke.color = alpha(if (after) TEAL else AMBER, 0.16f)
    stroke.strokeWidth = u * 4.5f
    c.drawPath(path, stroke)
    stroke.color = alpha(if (after) TEAL else AMBER, 0.55f)
    stroke.strokeWidth = u * 0.7f
    c.drawPath(path, stroke)
    if (!after) {
        // The software handler every access has to pass through.
        val gx = w * 0.5f
        val gy = h * 0.66f
        EmuKit.card(c, gx - h * 0.12f, gy - h * 0.12f, gx + h * 0.12f, gy + h * 0.12f, u, alpha(AMBER, 0.6f))
        EmuKit.gear(c, gx, gy, h * 0.075f, AMBER, t * 0.5f)
    }
    // Packets.
    val packets = if (after) 6 else 3
    val period = if (after) 0.9f else 2.8f
    for (k in 0 until packets) {
        val p = frac(t / period + k / packets.toFloat())
        val d = if (after) p * total else {
            // Stop at the handler for a while: the slow part.
            val half = total / 2f
            when {
                p < 0.35f -> p / 0.35f * half
                p < 0.65f -> half
                else -> half + (p - 0.65f) / 0.35f * half
            }
        }
        along(count, d)
        EmuKit.glow(c, point[0], point[1], u * 1.7f, if (after) TEAL else AMBER)
    }
    // CPU and a RAM stick.
    EmuKit.chip(c, cpuX, y, chipS, TEAL, "CPU", u)
    val rw = h * 0.34f
    val rh = h * 0.2f
    rect.set(ramX - rw / 2f, y - rh / 2f, ramX + rw / 2f, y + rh / 2f)
    fill.style = Paint.Style.FILL
    fill.color = 0xFF1C5B47.toInt()
    c.drawRoundRect(rect, u, u, fill)
    for (k in 0 until 3) {
        val x0 = ramX - rw / 2f + rw * (0.08f + 0.31f * k)
        rect.set(x0, y - rh * 0.32f, x0 + rw * 0.22f, y + rh * 0.12f)
        fill.color = 0xFF0E1218.toInt()
        c.drawRect(rect, fill)
    }
    fill.color = GOLD
    var px = ramX - rw / 2f + rw * 0.06f
    while (px < ramX + rw / 2f - rw * 0.06f) {
        c.drawRect(px, y + rh * 0.3f, px + rw * 0.04f, y + rh / 2f, fill)
        px += rw * 0.075f
    }
    EmuKit.readout(c, w * 0.5f, h * 0.89f, if (after) "60" else "21", "FPS", if (after) GREEN else CORAL, u, 10f)
})

private val READS = Array(13) { "×$it" }

/**
 * INTC status speedhack: the EE waits for an interrupt by reading the interrupt status register. Off, it
 * reads it again and again (pulses back and forth) until the bit flips; on, the read is short-cut and the
 * EE moves on the moment the bit is set.
 */
internal val intcPreview = CustomPreview(layout = PreviewLayout.SideBySide, drawer = { c, w, h, t, after, _, _ ->
    val u = h / 100f
    EmuKit.backdrop(c, w, h)
    val loop = 3.2f
    val lt = t % loop
    val fire = 1.5f
    val set = lt >= fire && lt < loop - 0.3f
    val cpuX = w * 0.2f
    val regX = w * 0.8f
    val y = h * 0.4f
    val chipS = h * 0.26f
    val cellS = h * 0.11f
    val l = cpuX + chipS * 0.7f
    val r = regX - cellS * 0.8f
    stroke.color = 0x30FFFFFF
    stroke.strokeWidth = u * 0.6f
    c.drawLine(l, y, r, y, stroke)
    var reads: Int
    if (after) {
        // One read, then the EE simply waits for the bit and goes on at once.
        reads = 1
        val p = (lt / 0.5f).coerceIn(0f, 1f)
        if (p < 1f) {
            val x = if (p < 0.5f) l + (r - l) * p * 2f else r - (r - l) * (p - 0.5f) * 2f
            EmuKit.glow(c, x, y, u * 1.8f, TEAL)
        } else if (!set) {
            EmuKit.fastForward(c, (l + r) / 2f + u * 2f, y - u * 6f, u * 3f, alpha(TEAL, 0.8f))
        }
    } else {
        // Read after read after read, each one a round trip.
        val trip = 0.32f
        reads = (min(lt, fire + trip) / trip).toInt() + 1
        if (lt < fire + trip) {
            val p = frac(lt / trip)
            val x = if (p < 0.5f) l + (r - l) * p * 2f else r - (r - l) * (p - 0.5f) * 2f
            EmuKit.glow(c, x, y, u * 1.8f, AMBER)
            EmuKit.loopArrow(c, cpuX, y - chipS * 0.95f, u * 3.2f, AMBER, t * 1.6f, u)
        }
    }
    // The register: four status bits, one of which is the interrupt.
    for (k in 0 until 4) {
        val cy = y + (k - 1.5f) * cellS * 1.2f
        rect.set(regX - cellS / 2f, cy - cellS / 2f, regX + cellS / 2f, cy + cellS / 2f)
        val isIrq = k == 1
        val on = isIrq && set
        fill.style = Paint.Style.FILL
        fill.color = if (on) alpha(GREEN, 0.3f) else SURFACE_HI
        c.drawRoundRect(rect, u, u, fill)
        stroke.color = if (on) GREEN else 0x40FFFFFF
        stroke.strokeWidth = u * 0.5f
        c.drawRoundRect(rect, u, u, stroke)
        EmuKit.label(c, if (on) "1" else "0", regX, cy, cellS * 0.6f, if (on) GREEN else MUTED)
        if (on && lt < fire + 0.4f) EmuKit.glow(c, regX, cy, cellS * 0.3f, alpha(GREEN, 1f - (lt - fire) / 0.4f))
    }
    val done = set && (after || lt > fire + 0.32f)
    EmuKit.chip(c, cpuX, y, chipS, if (done) GREEN else TEAL, "EE", u)
    reads = reads.coerceIn(0, READS.size - 1)
    EmuKit.readout(c, w * 0.5f, h * 0.86f, READS[reads], null, if (after) GREEN else AMBER, u, 10f)
})

/**
 * VU flag hack: VU instructions ride a conveyor past the flag unit (four lamps). Accurate flags stop every
 * instruction while each flag is worked out; the faster approximation lets them flow straight through.
 */
internal val vuFlagPreview = CustomPreview(layout = PreviewLayout.SideBySide, drawer = { c, w, h, t, after, _, _ ->
    val u = h / 100f
    EmuKit.backdrop(c, w, h)
    val beltY = h * 0.56f
    val l = w * 0.04f
    val r = w * 0.96f
    val slot = w * 0.2f
    val gx = w * 0.5f
    // Belt with rollers.
    rect.set(l, beltY, r, beltY + h * 0.07f)
    fill.style = Paint.Style.FILL
    fill.color = 0xFF1A2534.toInt()
    c.drawRoundRect(rect, h * 0.035f, h * 0.035f, fill)
    val travel: Float
    val stopped: Float
    if (after) {
        travel = t / 0.42f
        stopped = 0f
    } else {
        val period = 0.75f
        val n = floor(t / period)
        val p = frac(t / period)
        travel = n + ease(p / 0.45f)
        stopped = if (p > 0.45f) (p - 0.45f) / 0.55f else 0f
    }
    var rx = l + h * 0.035f - frac(travel) * slot / 3f
    stroke.color = 0x40FFFFFF
    stroke.strokeWidth = u * 0.5f
    while (rx < r) {
        if (rx > l + u) c.drawCircle(rx, beltY + h * 0.035f, h * 0.02f, stroke)
        rx += slot / 3f
    }
    // Instructions.
    val bs = h * 0.16f
    val offset = frac(travel) * slot
    val first = floor(travel).toInt()
    for (k in -1..5) {
        val x = gx - (k * slot) + offset
        if (x < l || x > r) continue
        val id = first - k
        val color = if (id % 2 == 0) TEAL else BLUE
        EmuKit.block(c, x - bs / 2f, beltY - bs - u, x + bs / 2f, beltY - u, color, u)
        stroke.color = 0x660B121B
        stroke.strokeWidth = u * 0.6f
        for (j in 0 until 3) {
            val ly = beltY - bs - u + bs * (0.38f + 0.2f * j)
            c.drawLine(x - bs * 0.28f, ly, x + bs * (0.1f + 0.1f * ((id + j) % 3)), ly, stroke)
        }
    }
    // The flag unit: an arch over the belt with four lamps.
    val archTop = h * 0.16f
    stroke.color = 0x66FFFFFF
    stroke.strokeWidth = u * 0.8f
    c.drawLine(gx - bs * 0.8f, beltY, gx - bs * 0.8f, archTop + u * 6f, stroke)
    c.drawLine(gx + bs * 0.8f, beltY, gx + bs * 0.8f, archTop + u * 6f, stroke)
    EmuKit.card(c, gx - bs * 1.4f, archTop, gx + bs * 1.4f, archTop + u * 11f, u)
    for (j in 0 until 4) {
        val lx = gx - bs * 1.05f + j * bs * 0.7f
        val on = if (after) frac(t * 2.4f + j * 0.37f) < 0.5f else stopped > 0f && stopped * 4f > j
        EmuKit.glow(c, lx, archTop + u * 5.5f, u * 1.8f, if (on) (if (after) TEAL else AMBER) else 0xFF2C3A4E.toInt(), if (on) 1f else 0.3f)
    }
    EmuKit.readout(c, w * 0.5f, h * 0.86f, if (after) "60" else "54", "FPS", if (after) GREEN else AMBER, u, 10f)
})

/**
 * Low latency mode: a press of the Cross button rides inside a frame through the GS queue to the screen,
 * where the character jumps. Without the mode three frames wait in the queue; with it only one.
 */
internal val lowLatencyPreview = frameQueuePreview(3, 1, "67", "25")

/**
 * The frame queue between the emulator and the screen: a press rides inside a frame through [slotsBefore] or
 * [slotsAfter] queued frames before the character on screen reacts; the readouts give the delay in ms.
 */
internal fun frameQueuePreview(slotsBefore: Int, slotsAfter: Int, msBefore: String, msAfter: String) =
    CustomPreview(layout = PreviewLayout.SideBySide, drawer = { c, w, h, t, after, _, _ ->
    val u = h / 100f
    EmuKit.backdrop(c, w, h)
    val slots = if (after) slotsAfter else slotsBefore
    val tick = 0.5f
    val every = 6
    val y = h * 0.42f
    val n = floor(t / tick).toInt()
    val p = frac(t / tick)
    val e = ease(p / 0.35f)
    val qL = w * 0.25f
    val qR = w * 0.68f
    val fs = h * 0.17f
    val step = (qR - qL) / 3f
    val q0 = (qL + qR) / 2f - (slots - 1) * step / 2f
    // Button: pressed at the start of every cycle.
    val bx = w * 0.1f
    val pressed = n.mod(every) == 0 && p < 0.7f
    val br = h * 0.085f
    if (pressed) EmuKit.glow(c, bx, y, br, alpha(TEAL, 0.5f))
    fill.style = Paint.Style.FILL
    fill.color = if (pressed) 0xFF2A4A6A.toInt() else SURFACE_HI
    c.drawCircle(bx, y + (if (pressed) u * 0.6f else 0f), br, fill)
    stroke.color = BLUE
    stroke.strokeWidth = u * 1f
    val k = br * 0.42f
    c.drawLine(bx - k, y - k, bx + k, y + k, stroke)
    c.drawLine(bx - k, y + k, bx + k, y - k, stroke)
    // Queue slots.
    for (j in 0 until slots) {
        val sx = q0 + j * step
        rect.set(sx - fs * 0.62f, y - fs * 0.62f, sx + fs * 0.62f, y + fs * 0.62f)
        stroke.color = 0x30FFFFFF
        stroke.strokeWidth = u * 0.5f
        c.drawRoundRect(rect, u * 2f, u * 2f, stroke)
    }
    // Frames moving through the queue; the one carrying the press glows. Frame n - j sits in slot j.
    for (j in -1 until slots) {
        val from = q0 + j * step
        val to = if (j == slots - 1) w * 0.86f else q0 + (j + 1) * step
        val x = from + (to - from) * e
        val a = when (j) {
            -1 -> e
            slots - 1 -> 1f - e
            else -> 1f
        }
        if (a <= 0.01f) continue
        val isInput = (n - j - 1).mod(every) == 0
        val s = fs * (if (j == slots - 1) 1f - 0.4f * e else 1f)
        rect.set(x - s / 2f, y - s / 2f, x + s / 2f, y + s / 2f)
        if (isInput) EmuKit.glow(c, x, y, s * 0.3f, alpha(TEAL, 0.35f * a), a)
        fill.color = alpha(if (isInput) TEAL else 0xFF3A4C66.toInt(), a)
        c.drawRoundRect(rect, u * 1.6f, u * 1.6f, fill)
    }
    // Screen with a character that jumps when the press arrives.
    val sx = w * 0.86f
    val sw = h * 0.36f
    val sh = h * 0.26f
    rect.set(sx - sw / 2f, y - sh / 2f, sx + sw / 2f, y + sh / 2f)
    fill.color = 0xFF0B121B.toInt()
    c.drawRoundRect(rect, u * 1.6f, u * 1.6f, fill)
    stroke.color = 0x66FFFFFF
    stroke.strokeWidth = u * 0.7f
    c.drawRoundRect(rect, u * 1.6f, u * 1.6f, stroke)
    c.drawLine(sx, y + sh / 2f, sx, y + sh / 2f + u * 3f, stroke)
    c.drawLine(sx - u * 4f, y + sh / 2f + u * 3f, sx + u * 4f, y + sh / 2f + u * 3f, stroke)
    // The press reaches the screen [slots] ticks after it was made.
    val arrive = (n - slots).mod(every)
    val since = arrive * tick + p * tick - 0.35f * tick
    val hop = if (since in 0f..0.8f) sin(since / 0.8f * PI.toFloat()) else 0f
    val gy = y + sh * 0.32f
    fill.color = 0x553FD4C2
    c.drawRect(sx - sw * 0.42f, gy, sx + sw * 0.42f, gy + u * 0.8f, fill)
    val cyH = gy - u * 3.2f - hop * sh * 0.32f
    fill.color = if (hop > 0f) TEAL else INK
    rect.set(sx - u * 2.6f, cyH - u * 3.2f, sx + u * 2.6f, cyH + u * 3.2f)
    c.drawRoundRect(rect, u * 2f, u * 2f, fill)
    if (hop > 0f) {
        stroke.color = alpha(TEAL, hop)
        stroke.strokeWidth = u * 0.6f
        c.drawCircle(sx, cyH, u * 4f + (1f - hop) * u * 6f, stroke)
    }
    val lessLag = (if (after) slotsAfter else slotsBefore) <= minOf(slotsBefore, slotsAfter)
    EmuKit.readout(c, w * 0.5f, h * 0.84f, if (after) msAfter else msBefore, "ms", if (lessLag) GREEN else AMBER, u, 10f)
})

private val PRESETS = arrayOf(
    floatArrayOf(0.3f, 0.78f, 0.9f, 0.3f),
    floatArrayOf(0.6f, 0.6f, 0.6f, 0.55f),
    floatArrayOf(0.95f, 0.38f, 0.3f, 0.85f)
)
private val SLIDER_COLORS = intArrayOf(AMBER, TEAL, GREEN, CORAL)

/** Slider glyphs: bolt (speed), diamond (image quality), battery, thermometer (heat). */
private fun sliderIcon(c: Canvas, i: Int, x: Float, y: Float, s: Float, color: Int, u: Float) {
    fill.style = Paint.Style.FILL
    fill.color = color
    stroke.color = color
    stroke.strokeWidth = u * 0.6f
    path.reset()
    when (i) {
        0 -> {
            path.moveTo(x + s * 0.15f, y - s)
            path.lineTo(x - s * 0.5f, y + s * 0.15f)
            path.lineTo(x - s * 0.02f, y + s * 0.15f)
            path.lineTo(x - s * 0.15f, y + s)
            path.lineTo(x + s * 0.5f, y - s * 0.15f)
            path.lineTo(x + s * 0.02f, y - s * 0.15f)
            path.close()
            c.drawPath(path, fill)
        }
        1 -> {
            path.moveTo(x, y - s * 0.85f)
            path.lineTo(x + s * 0.8f, y)
            path.lineTo(x, y + s * 0.85f)
            path.lineTo(x - s * 0.8f, y)
            path.close()
            c.drawPath(path, fill)
        }
        2 -> {
            rect.set(x - s * 0.85f, y - s * 0.45f, x + s * 0.7f, y + s * 0.45f)
            c.drawRoundRect(rect, s * 0.15f, s * 0.15f, stroke)
            c.drawRect(x + s * 0.7f, y - s * 0.2f, x + s * 0.9f, y + s * 0.2f, fill)
            c.drawRect(x - s * 0.7f, y - s * 0.3f, x + s * 0.2f, y + s * 0.3f, fill)
        }
        else -> {
            c.drawCircle(x, y + s * 0.55f, s * 0.38f, fill)
            rect.set(x - s * 0.18f, y - s * 0.9f, x + s * 0.18f, y + s * 0.5f)
            c.drawRoundRect(rect, s * 0.18f, s * 0.18f, fill)
        }
    }
}

/**
 * Performance preset: by hand, settings are tuned one slider at a time; a preset sets them all in one step.
 * Each preset tap glides speed, image quality, battery and heat together to a tested combination.
 */
internal val performancePresetPreview = CustomPreview(layout = PreviewLayout.SideBySide, drawer = { c, w, h, t, after, _, _ ->
    val u = h / 100f
    EmuKit.backdrop(c, w, h)
    val l = w * 0.2f
    val r = w * 0.9f
    val rowTop = h * 0.33f
    val rowStep = h * 0.17f
    val period = 2.2f
    val pi = floor(t / period).toInt()
    val pp = frac(t / period)
    val cur = PRESETS[pi.mod(3)]
    val prev = PRESETS[(pi - 1).mod(3)]
    val move = ease(pp / 0.4f)
    // Preset buttons along the top (after) or a dim, unused row (before).
    for (k in 0 until 3) {
        val bx = w * (0.32f + 0.18f * k)
        val by = h * 0.13f
        val sel = after && pi.mod(3) == k
        rect.set(bx - w * 0.075f, by - h * 0.065f, bx + w * 0.075f, by + h * 0.065f)
        fill.style = Paint.Style.FILL
        fill.color = if (sel) alpha(TEAL, 0.28f) else 0x14FFFFFF
        c.drawRoundRect(rect, h * 0.065f, h * 0.065f, fill)
        stroke.color = if (sel) TEAL else 0x30FFFFFF
        stroke.strokeWidth = u * 0.6f
        c.drawRoundRect(rect, h * 0.065f, h * 0.065f, stroke)
        // One to three bars: gentle to fast.
        for (b in 0..k) {
            val x0 = bx - u * 3.6f + b * u * 2.8f
            fill.color = if (sel) TEAL else MUTED
            c.drawRect(x0, by + u * 2.8f - (b + 1) * u * 1.8f, x0 + u * 1.8f, by + u * 2.8f, fill)
        }
    }
    // By hand: one slider at a time.
    val focusStep = floor(t / 1.1f).toInt()
    val focus = focusStep.mod(4)
    val fp = ease(frac(t / 1.1f) / 0.55f)
    var cursorX = 0f
    var cursorY = 0f
    for (i in 0 until 4) {
        val y = rowTop + i * rowStep
        val v = if (after) prev[i] + (cur[i] - prev[i]) * move else {
            fun target(count: Int) = 0.2f + 0.7f * hash(i * 31 + count)
            val visits = if (focusStep >= i) (focusStep - i) / 4 else -1
            if (i == focus) target(visits - 1) + (target(visits) - target(visits - 1)) * fp else target(visits)
        }
        sliderIcon(c, i, w * 0.1f, y, h * 0.05f, SLIDER_COLORS[i], u)
        stroke.color = 0x30FFFFFF
        stroke.strokeWidth = u * 1.2f
        c.drawLine(l, y, r, y, stroke)
        val kx = l + (r - l) * v
        stroke.color = SLIDER_COLORS[i]
        c.drawLine(l, y, kx, y, stroke)
        EmuKit.glow(c, kx, y, u * 2.2f, INK, if (after && move < 1f) 1.4f else 0.8f)
        if (!after && i == focus) {
            cursorX = kx
            cursorY = y
        }
    }
    if (!after) {
        // A fingertip doing the work.
        fill.color = 0x55FFFFFF
        c.drawCircle(cursorX + u * 2f, cursorY + u * 4f, u * 3.6f, fill)
        stroke.color = 0xAAFFFFFF.toInt()
        stroke.strokeWidth = u * 0.5f
        c.drawCircle(cursorX + u * 2f, cursorY + u * 4f, u * 3.6f, stroke)
    }
})
