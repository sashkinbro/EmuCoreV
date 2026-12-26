// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import com.sbro.emucorev.ui.common.helppreview.EmuKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.EmuKit.BLUE
import com.sbro.emucorev.ui.common.helppreview.EmuKit.CORAL
import com.sbro.emucorev.ui.common.helppreview.EmuKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.EmuKit.INK
import com.sbro.emucorev.ui.common.helppreview.EmuKit.TEAL
import com.sbro.emucorev.ui.common.helppreview.EmuKit.alpha
import com.sbro.emucorev.ui.common.helppreview.EmuKit.fill
import com.sbro.emucorev.ui.common.helppreview.EmuKit.rect
import com.sbro.emucorev.ui.common.helppreview.EmuKit.sideX
import com.sbro.emucorev.ui.common.helppreview.EmuKit.stroke
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min

/**
 * A scrolling profiler strip: lanes (threads or CPU cores) with blocks of work per frame, drawn up to a live
 * playhead on the right. Time runs in units of one display refresh ([vs] pixels); each frame has a dashed
 * deadline one refresh after it starts, and any work past it turns coral.
 */
private object Strip {
    var u = 0f
    var l = 0f
    var r = 0f
    var head = 0f
    var top = 0f
    var laneH = 0f
    var gap = 0f
    var vs = 0f
    var scroll = 0f
    var lanes = 1

    fun setup(w: Float, h: Float, t: Float, lanes: Int, topFrac: Float = 0.28f) {
        u = h / 100f
        this.lanes = lanes
        l = w * 0.13f
        r = w * 0.97f
        head = w * 0.9f
        laneH = if (lanes == 1) h * 0.24f else h * 0.16f
        gap = h * 0.07f
        top = h * topFrac
        vs = w * 0.27f
        scroll = t * vs * 0.5f
    }

    fun laneTop(i: Int) = top + i * (laneH + gap)
    val bottom: Float get() = laneTop(lanes - 1) + laneH
}

private val D_ONE = floatArrayOf(1f)

/** Backdrop, lane tracks and a chip per lane; [lit] dims lanes that have nothing to run. */
private fun stripBase(c: Canvas, w: Float, h: Float, tags: Array<String>, colors: IntArray, lit: FloatArray? = null) {
    EmuKit.backdrop(c, w, h)
    val u = Strip.u
    for (i in 0 until Strip.lanes) {
        val top = Strip.laneTop(i)
        rect.set(Strip.l - u, top, Strip.r, top + Strip.laneH)
        fill.color = 0x12FFFFFF
        c.drawRoundRect(rect, u * 2f, u * 2f, fill)
        val s = min(Strip.laneH * 0.62f, u * 12f)
        EmuKit.chip(c, Strip.l * 0.5f, top + Strip.laneH / 2f, s, colors[i], tags[i], u, lit?.get(i) ?: 1f)
    }
}

/** Calls [body] for every frame visible between the left edge and the playhead, oldest first. */
private inline fun frames(durations: FloatArray, body: (index: Int, x: Float) -> Unit) {
    var cycle = 0f
    for (d in durations) cycle += d
    val cyclePx = cycle * Strip.vs
    val k0 = floor((Strip.scroll - (Strip.head - Strip.l)) / cyclePx).toInt() - 1
    var x = Strip.head - Strip.scroll + k0 * cyclePx
    var i = 0
    while (x < Strip.head) {
        body(i, x)
        x += durations[i] * Strip.vs
        i = (i + 1) % durations.size
    }
}

private fun beginContent(c: Canvas) {
    c.save()
    c.clipRect(Strip.l, Strip.top - Strip.u * 4f, Strip.head, Strip.bottom + Strip.u * 30f)
}

/** Ends the clipped content and draws the glowing playhead. */
private fun endContent(c: Canvas) {
    c.restore()
    val u = Strip.u
    stroke.color = alpha(INK, 0.18f)
    stroke.strokeWidth = u * 2.2f
    c.drawLine(Strip.head, Strip.top - u * 3f, Strip.head, Strip.bottom + u * 3f, stroke)
    stroke.color = alpha(INK, 0.85f)
    stroke.strokeWidth = u * 0.6f
    c.drawLine(Strip.head, Strip.top - u * 3f, Strip.head, Strip.bottom + u * 3f, stroke)
    EmuKit.glow(c, Strip.head, Strip.top - u * 3f, u * 1.2f, INK)
}

/** A frame's start line across all lanes and its deadline one refresh later. */
private fun frameMarks(c: Canvas, x: Float) {
    val u = Strip.u
    stroke.color = alpha(INK, 0.3f)
    stroke.strokeWidth = u * 0.45f
    c.drawLine(x, Strip.top - u * 2f, x, Strip.bottom + u * 2f, stroke)
    stroke.color = alpha(INK, 0.16f)
    var y = Strip.top - u * 2f
    val d = x + Strip.vs
    while (y < Strip.bottom + u * 2f) {
        c.drawLine(d, y, d, min(y + u * 1.6f, Strip.bottom + u * 2f), stroke)
        y += u * 3.2f
    }
}

/** A block of work in [lane] from [from] to [to] (in refreshes after [x]); work after the deadline turns coral. */
private fun work(c: Canvas, lane: Int, x: Float, from: Float, to: Float, color: Int, tag: String? = null) {
    val u = Strip.u
    val l = x + from * Strip.vs + u * 0.35f
    val r = x + to * Strip.vs - u * 0.35f
    val top = Strip.laneTop(lane) + Strip.laneH * 0.16f
    val b = Strip.laneTop(lane) + Strip.laneH * 0.84f
    EmuKit.block(c, l, top, r, b, color, u)
    val deadline = x + Strip.vs
    if (r > deadline) {
        c.save()
        c.clipRect(max(deadline, l), top - u * 2f, r + u * 2f, b + u * 2f)
        EmuKit.block(c, l, top, r, b, CORAL, u)
        c.restore()
    }
    if (tag != null && r - l > Strip.laneH * 0.9f) {
        EmuKit.label(c, tag, (l + r) / 2f, (top + b) / 2f, Strip.laneH * 0.3f, 0xE60B121B.toInt())
    }
}

/** A lane with nothing to do: a faint dashed line. */
private fun idle(c: Canvas, lane: Int, x: Float, from: Float, to: Float) {
    val u = Strip.u
    val y = Strip.laneTop(lane) + Strip.laneH / 2f
    stroke.color = 0x22FFFFFF
    stroke.strokeWidth = u * 0.5f
    var px = x + from * Strip.vs
    val end = x + to * Strip.vs
    while (px < end) {
        c.drawLine(px, y, min(px + u * 1.5f, end), y, stroke)
        px += u * 3.5f
    }
}

private fun fps(c: Canvas, w: Float, h: Float, after: Boolean, value: Int) {
    EmuKit.readout(c, sideX(w, after), h * 0.86f, EmuKit.num(value), "FPS", if (value >= 60) GREEN else AMBER, Strip.u, 9f)
}

private val TAGS_EE_GS = arrayOf("EE", "GS")
private val COLORS_EE_GS = intArrayOf(TEAL, BLUE)
private val D_118 = floatArrayOf(1.18f)
private val D_125 = floatArrayOf(1.25f)

/** EE cycle rate: at 100% the EE's work overruns the frame on a weak device; at 60% it fits and the game holds 60. */
internal val eeCycleRatePreview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    Strip.setup(w, h, t, 2)
    stripBase(c, w, h, TAGS_EE_GS, COLORS_EE_GS)
    val ee = if (after) 0.71f else 1.18f
    beginContent(c)
    frames(if (after) D_ONE else D_118) { _, x ->
        frameMarks(c, x)
        work(c, 0, x, 0f, ee, TEAL, if (after) "60%" else "100%")
        work(c, 1, x, 0.12f, 0.55f, BLUE)
    }
    endContent(c)
    fps(c, w, h, after, if (after) 60 else 51)
})

/** EE cycle skip: off, the EE runs every slice of its work and overruns; on, some slices are skipped and it fits. */
internal val eeCycleSkipPreview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    Strip.setup(w, h, t, 2)
    stripBase(c, w, h, TAGS_EE_GS, COLORS_EE_GS)
    val u = Strip.u
    beginContent(c)
    frames(if (after) D_ONE else D_125) { _, x ->
        frameMarks(c, x)
        var pos = 0f
        for (k in 0 until 5) {
            if (after && k % 2 == 1) {
                // A skipped slice: only a thin dashed outline is left where the work would have been.
                val l = x + pos * Strip.vs + u * 0.4f
                val r = x + (pos + 0.05f) * Strip.vs - u * 0.4f
                val top = Strip.laneTop(0) + Strip.laneH * 0.16f
                rect.set(l, top, max(r, l + u), Strip.laneTop(0) + Strip.laneH * 0.84f)
                stroke.color = alpha(AMBER, 0.8f)
                stroke.strokeWidth = u * 0.5f
                c.drawRoundRect(rect, u, u, stroke)
                pos += 0.05f
            } else {
                work(c, 0, x, pos, pos + 0.25f, TEAL)
                pos += 0.25f
            }
        }
        work(c, 1, x, 0.12f, 0.5f, BLUE)
    }
    endContent(c)
    fps(c, w, h, after, if (after) 60 else 48)
})

private val TAGS_EE_VU1 = arrayOf("EE", "VU1")
private val COLORS_EE_VU1 = intArrayOf(TEAL, AMBER)
private val LIT_SECOND_IDLE = floatArrayOf(1f, 0.25f)
private val D_117 = floatArrayOf(1.17f)

/** MTVU: off, VU1 work waits behind the EE on one thread; on, it runs alongside on a thread of its own. */
internal val mtvuPreview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    Strip.setup(w, h, t, 2)
    stripBase(c, w, h, TAGS_EE_VU1, COLORS_EE_VU1, if (after) null else LIT_SECOND_IDLE)
    beginContent(c)
    frames(if (after) D_ONE else D_117) { _, x ->
        frameMarks(c, x)
        work(c, 0, x, 0f, 0.55f, TEAL, "EE")
        if (after) {
            work(c, 1, x, 0.1f, 0.72f, AMBER, "VU1")
        } else {
            work(c, 0, x, 0.55f, 1.17f, AMBER, "VU1")
            idle(c, 1, x, 0f, 1.17f)
        }
    }
    endContent(c)
    fps(c, w, h, after, if (after) 60 else 51)
})

private val TAGS_EE_IOP = arrayOf("EE", "IOP")
private val COLORS_EE_IOP = intArrayOf(TEAL, GREEN)
private val D_120 = floatArrayOf(1.2f)

/** IOP thread: off, the IOP's small jobs keep interrupting the EE; on, they run on their own thread. */
internal val iopThreadPreview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    Strip.setup(w, h, t, 2)
    stripBase(c, w, h, TAGS_EE_IOP, COLORS_EE_IOP, if (after) null else LIT_SECOND_IDLE)
    beginContent(c)
    frames(if (after) D_ONE else D_120) { _, x ->
        frameMarks(c, x)
        if (after) {
            work(c, 0, x, 0f, 0.82f, TEAL, "EE")
            for (k in 0 until 5) work(c, 1, x, 0.04f + k * 0.17f, 0.12f + k * 0.17f, GREEN)
        } else {
            for (k in 0 until 5) {
                work(c, 0, x, k * 0.24f, k * 0.24f + 0.16f, TEAL)
                work(c, 0, x, k * 0.24f + 0.16f, k * 0.24f + 0.24f, GREEN)
            }
            idle(c, 1, x, 0f, 1.2f)
        }
    }
    endContent(c)
    fps(c, w, h, after, if (after) 60 else 50)
})

private val TAGS_EE = arrayOf("EE")
private val COLORS_EE = intArrayOf(TEAL)
private val D_WAIT = floatArrayOf(1.2f)

/** Wait loop speedhack: off, the EE spins in a tight wait loop for most of the frame; on, the loop is fast-forwarded. */
internal val waitLoopPreview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    Strip.setup(w, h, t, 1, 0.3f)
    stripBase(c, w, h, TAGS_EE, COLORS_EE)
    val u = Strip.u
    val top = Strip.laneTop(0) + Strip.laneH * 0.16f
    val b = Strip.laneTop(0) + Strip.laneH * 0.84f
    val mid = (top + b) / 2f
    beginContent(c)
    frames(if (after) D_ONE else D_WAIT) { _, x ->
        frameMarks(c, x)
        work(c, 0, x, 0f, 0.35f, TEAL)
        val waitEnd = if (after) 0.41f else 0.9f
        val l = x + 0.35f * Strip.vs + u * 0.35f
        val r = x + waitEnd * Strip.vs - u * 0.35f
        rect.set(l, top, r, b)
        fill.color = alpha(AMBER, 0.22f)
        c.drawRoundRect(rect, u * 1.6f, u * 1.6f, fill)
        stroke.color = alpha(AMBER, 0.75f)
        stroke.strokeWidth = u * 0.5f
        c.drawRoundRect(rect, u * 1.6f, u * 1.6f, stroke)
        if (after) {
            EmuKit.fastForward(c, (l + r) / 2f + u * 1.2f, top - u * 4f, u * 2.4f, AMBER)
        } else {
            // The loop spinning in place, again and again.
            var ax = l + Strip.laneH * 0.32f
            while (ax < r - Strip.laneH * 0.2f) {
                EmuKit.loopArrow(c, ax, mid, Strip.laneH * 0.16f, AMBER, t * 1.4f, u)
                ax += Strip.laneH * 0.62f
            }
        }
        work(c, 0, x, waitEnd, waitEnd + 0.3f, TEAL)
    }
    endContent(c)
    fps(c, w, h, after, if (after) 60 else 50)
})

private val TAGS_CORES = arrayOf("1", "2")
private val COLORS_CORES = intArrayOf(0xFF9FB3C8.toInt(), 0xFF9FB3C8.toInt())
private val D_AOT_BEFORE = floatArrayOf(1f, 1f, 1.45f)
private val D_AOT_AFTER = floatArrayOf(1f, 1f, 1f)

/**
 * VU AOT: without it a new VU1 program is compiled the moment it is needed, stalling that frame (a spike in
 * the frame-time graph); with it the program was compiled ahead on another core and every frame is even.
 */
internal val vuAotPreview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    Strip.setup(w, h, t, 2, 0.24f)
    stripBase(c, w, h, TAGS_CORES, COLORS_CORES)
    val u = Strip.u
    val gTop = h * 0.7f
    val gBottom = h * 0.95f
    rect.set(Strip.l - u, gTop, Strip.r, gBottom)
    fill.color = 0x12FFFFFF
    c.drawRoundRect(rect, u * 2f, u * 2f, fill)
    fun yOf(d: Float) = gBottom - u * 2f - (d / 1.6f) * (gBottom - gTop - u * 4f)
    stroke.color = 0x30FFFFFF
    stroke.strokeWidth = u * 0.4f
    c.drawLine(Strip.l, yOf(1f), Strip.r, yOf(1f), stroke)
    beginContent(c)
    var prevY = Float.NaN
    frames(if (after) D_AOT_AFTER else D_AOT_BEFORE) { i, x ->
        frameMarks(c, x)
        work(c, 0, x, 0f, 0.45f, TEAL, "EE")
        val dur = if (after) 1f else D_AOT_BEFORE[i]
        if (i == 2 && !after) {
            work(c, 0, x, 0.45f, 1.1f, AMBER)
            EmuKit.gear(c, x + 0.775f * Strip.vs, Strip.laneTop(0) + Strip.laneH / 2f, Strip.laneH * 0.22f, 0xE60B121B.toInt(), t * 0.6f)
            work(c, 0, x, 1.1f, 1.45f, BLUE, "VU1")
        } else {
            work(c, 0, x, 0.45f, 0.8f, BLUE, "VU1")
        }
        if (after && i == 0) {
            // Compiled ahead of time, off the main thread.
            work(c, 1, x, 0.15f, 0.6f, AMBER)
            EmuKit.gear(c, x + 0.375f * Strip.vs, Strip.laneTop(1) + Strip.laneH / 2f, Strip.laneH * 0.22f, 0xE60B121B.toInt(), t * 0.6f)
        }
        // Frame-time graph, one step per frame.
        val y = yOf(dur)
        val color = if (dur > 1.01f) CORAL else GREEN
        if (!prevY.isNaN()) {
            stroke.color = alpha(INK, 0.5f)
            stroke.strokeWidth = u * 0.6f
            c.drawLine(x, prevY, x, y, stroke)
        }
        if (dur > 1.01f) {
            rect.set(x, y, x + dur * Strip.vs, gBottom - u * 2f)
            fill.color = alpha(CORAL, 0.22f)
            c.drawRect(rect, fill)
        }
        stroke.color = color
        stroke.strokeWidth = u * 0.8f
        c.drawLine(x, y, x + dur * Strip.vs, y, stroke)
        prevY = y
    }
    endContent(c)
    EmuKit.readout(c, sideX(w, after), (gTop + gBottom) / 2f, if (after) "17" else "24", "ms", if (after) GREEN else CORAL, u, 8f)
})

private val TAGS_VU1_GS = arrayOf("VU1", "GS")
private val COLORS_VU1_GS = intArrayOf(AMBER, BLUE)
private val D_112 = floatArrayOf(1.12f)

/**
 * Instant VU1: off, VU1 hands packets to the GS at a strict pace with waits between them; on, it finishes all
 * of them at once and the GS chews through them back to back, so the frame ends sooner.
 */
internal val instantVu1Preview = CustomPreview(drawer = { c, w, h, t, after, _, _ ->
    Strip.setup(w, h, t, 2)
    stripBase(c, w, h, TAGS_VU1_GS, COLORS_VU1_GS)
    val u = Strip.u
    beginContent(c)
    frames(if (after) D_ONE else D_112) { _, x ->
        frameMarks(c, x)
        var gsEnd = 0f
        for (k in 0 until 4) {
            val start = if (after) k * 0.14f else k * 0.26f
            val end = start + 0.14f
            work(c, 0, x, start, end, AMBER)
            val gsStart = max(gsEnd, end + 0.02f)
            gsEnd = gsStart + 0.17f
            work(c, 1, x, gsStart, gsEnd, BLUE)
            // The hand-off from VU1 to the GS.
            val hx = x + end * Strip.vs
            val gx = x + gsStart * Strip.vs + u
            stroke.color = alpha(INK, 0.35f)
            stroke.strokeWidth = u * 0.45f
            c.drawLine(hx, Strip.laneTop(0) + Strip.laneH * 0.84f, gx, Strip.laneTop(1) + Strip.laneH * 0.16f, stroke)
        }
    }
    endContent(c)
    fps(c, w, h, after, if (after) 60 else 54)
})
