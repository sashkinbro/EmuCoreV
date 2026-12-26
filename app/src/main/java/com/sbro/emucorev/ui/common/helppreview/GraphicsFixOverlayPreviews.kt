// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import com.sbro.emucorev.ui.common.helppreview.GfxKit.CORAL
import com.sbro.emucorev.ui.common.helppreview.GfxKit.PLAIN
import com.sbro.emucorev.ui.common.helppreview.GfxKit.TEAL
import kotlin.math.floor

// The performance overlay drawn over the game: on/off, compact or detailed, corner, size and metrics.

/** Show FPS: no overlay before; after, a live FPS counter tucked into the top corner. */
internal val gfxShowFps = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    if (after) GfxFps.compact(c, w - 12f * d, GfxKit.badgeTop(d), right = true, bottom = false, scale = 1f, t, h, d)
}

/** Overlay mode: the compact counter versus the detailed stats panel (fps, frame time, CPU, GPU, graph). */
internal val gfxFpsMode = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    if (after) {
        GfxFps.extended(c, 8f * d, 8f * d, right = false, bottom = false, scale = 1f, rows = 5, t, h, d)
    } else {
        GfxFps.compact(c, 8f * d, 8f * d, right = false, bottom = false, scale = 1.1f, t, h, d)
    }
}

/**
 * Overlay position: before, the counter sits on top of the game's own HUD in the bottom corner; after, it
 * moves to a free corner (the four corner marks show the choices).
 */
internal val gfxFpsPosition = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    val m = 8f * d
    if (!after) {
        GfxFps.compact(c, m + 10f * d, h - m - 6f * d, right = false, bottom = true, scale = 1.25f, t, h, d)
        drawCornerMarks(c, w, h, d, 2, warn = true)
        return@PreviewDrawer
    }
    // Hop between the three free corners, gliding from one to the next.
    val period = 2.6f
    val k = t / period
    val from = floor(k).toInt() % 3
    val to = (from + 1) % 3
    val glide = MiniScene.smooth(0.78f, 1f, k - floor(k))
    val ax = cornerX(from, w, m)
    val ay = cornerY(from, h, m)
    val bx = cornerX(to, w, m)
    val by = cornerY(to, h, m)
    val x = ax + (bx - ax) * glide
    val y = ay + (by - ay) * glide
    val right = (if (glide < 0.5f) from else to) != 0
    val bottom = (if (glide < 0.5f) from else to) == 2
    GfxFps.compact(c, x, y, right, bottom, scale = 1.25f, t, h, d)
    drawCornerMarks(c, w, h, d, if (glide < 0.5f) cornerMark(from) else cornerMark(to), warn = false)
}

/** Corner 0 = top left, 1 = top right, 2 = bottom right (bottom left holds the game HUD). */
private fun cornerX(i: Int, w: Float, m: Float) = if (i == 0) m else w - m
private fun cornerY(i: Int, h: Float, m: Float) = if (i == 2) h - m else m
private fun cornerMark(i: Int) = when (i) { 0 -> 0; 1 -> 1; else -> 3 }

/** Four small L marks in the corners; mark [active] (0 TL, 1 TR, 2 BL, 3 BR) is lit. */
private fun drawCornerMarks(c: Canvas, w: Float, h: Float, d: Float, active: Int, warn: Boolean) {
    val len = 9f * d
    val m = 3f * d
    val st = GfxKit.stroke
    st.strokeWidth = 2f * d
    for (i in 0 until 4) {
        val right = i == 1 || i == 3
        val bottom = i >= 2
        val x = if (right) w - m else m
        val y = if (bottom) h - m else m
        st.color = if (i == active) (if (warn) CORAL else TEAL) else 0x55FFFFFF
        c.drawLine(x, y, x + if (right) -len else len, y, st)
        c.drawLine(x, y, x, y + if (bottom) -len else len, st)
    }
}

/** Overlay scale: the same detailed panel small and large; larger also widens it. */
internal val gfxFpsScale = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    GfxFps.extended(c, 8f * d, 8f * d, right = false, bottom = false, scale = if (after) 1.3f else 0.72f, rows = 4, t, h, d)
}

/** Overlay metrics: a panel with two values versus one with all five; the newly added rows glow. */
internal val gfxFpsMetrics = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    GfxFps.extended(
        c, 8f * d, 8f * d, right = false, bottom = false, scale = 1f, rows = if (after) 5 else 2, t, h, d,
        newFrom = if (after) 2 else 99
    )
}
