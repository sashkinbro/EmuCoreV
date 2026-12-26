// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.Paint
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.BLACK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.BLUE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.FAINT
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.INK
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.MUTED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.RIM
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.RED
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.TEAL
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.WHITE
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.alpha
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.bar
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.chip
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.dot
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.fill
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.frac
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.glow
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.label
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.lerp
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.line
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.mix
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rr
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rrStroke
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.screen
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.smooth
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.window
import kotlin.math.sin

/*
 * Previews for the Vita video, texture and debug options that no other family covers. Each drawing shows the
 * effect of the option in code: a frame-time graph for stutter, a cache that skips the second compile, texture
 * tiles travelling to and from a folder, and a log window for the developer switches.
 */

private const val GRAPH_LEFT = 0.1f
private const val GRAPH_RIGHT = 0.9f

/** The frame-time graph card used by the pipeline and shader-cache drawings. */
private fun vpGraphCard(c: Canvas, w: Float, h: Float, d: Float, title: String) {
    AudioAppKit.backdrop(c, w, h, d)
    VitaKit.card(c, w * GRAPH_LEFT, h * 0.14f, w * GRAPH_RIGHT, h * 0.82f, d)
    label(c, title, w * 0.5f, h * 0.24f, h * 0.075f, MUTED)
}

/** Async pipeline: compiling on a worker thread removes the tall frame-time spikes. */
internal val vpAsyncPipeline = PreviewDrawer { c, w, h, t, after, _, d ->
    vpGraphCard(c, w, h, d, "ms")
    VitaKit.frameGraph(c, w * 0.16f, h * 0.32f, w * 0.84f, h * 0.74f, t, d) { n ->
        if (after) 0.14f + 0.06f * VitaKit.noise(n) + (if (n % 11 == 0) 0.12f else 0f)
        else if (n % 6 == 0) 0.95f - 0.15f * VitaKit.noise(n) else 0.16f + 0.06f * VitaKit.noise(n)
    }
    if (after) {
        // The background worker: a chip with a spinning ring while a pipeline is built off-thread.
        val cx = w * 0.84f
        val cy = h * 0.24f
        AudioAppKit.chipIcon(c, cx - h * 0.07f, cy, h * 0.1f, TEAL)
        VitaKit.spinner(c, cx + h * 0.045f, cy, h * 0.032f, t, TEAL, d)
    }
}

/** Shader cache: the first run compiles (spikes); later runs read the saved shaders and stay smooth. */
internal val vpShaderCache = PreviewDrawer { c, w, h, t, after, _, d ->
    vpGraphCard(c, w, h, d, "ms")
    VitaKit.frameGraph(c, w * 0.16f, h * 0.32f, w * 0.84f, h * 0.74f, t, d) { n ->
        // The graph restarts a "launch" every six seconds; with the cache only the very first launch compiles.
        val launchTime = n / 7f
        val firstRun = launchTime < 3.4f
        val compiling = if (after) firstRun else frac(launchTime / 3.4f) < 0.7f
        if (compiling && n % 4 == 0) 0.9f - 0.2f * VitaKit.noise(n) else 0.15f + 0.06f * VitaKit.noise(n)
    }
    val fx = w * 0.83f
    val fy = h * 0.24f
    AudioAppKit.file(c, fx, fy, h * 0.12f, if (after) TEAL else FAINT)
    if (after) AudioAppKit.check(c, fx + h * 0.07f, fy + h * 0.05f, h * 0.06f, GREEN) else AudioAppKit.cross(c, fx + h * 0.07f, fy + h * 0.05f, h * 0.06f, RED)
}

/** Shader notice: a small "compiling" toast on the game while a new shader is being built. */
internal val vpShaderNotice = PreviewDrawer { c, w, h, t, after, scene, d ->
    VitaKit.landscape(c, w, h, d)
    AudioAppKit.beginScreen(c, BLACK)
    AudioAppKit.game(c, scene, screen, t)
    if (after) {
        val show = window(frac(t / 3.6f), 0.08f, 0.2f, 0.74f, 0.88f)
        if (show > 0f) {
            val u = screen.height() / 10f
            val cx = screen.centerX()
            val top = screen.top + u * (0.5f + 0.5f * show) - u * 0.5f
            rr(c, cx - u * 3.4f, top, cx + u * 3.4f, top + u * 1.5f, u * 0.75f, alpha(0xFF10161F.toInt(), 0.9f * show))
            rrStroke(c, cx - u * 3.4f, top, cx + u * 3.4f, top + u * 1.5f, u * 0.75f, alpha(TEAL, 0.6f * show), d)
            VitaKit.spinner(c, cx - u * 2.5f, top + u * 0.75f, u * 0.38f, t, alpha(TEAL, show), d)
            bar(c, cx - u * 1.7f, top + u * 0.75f, u * 4.6f, u * 0.4f, alpha(INK, 0.85f * show))
        }
    }
    AudioAppKit.endScreen(c, true)
}

/** High accuracy: glitchy, flickering blocks and a high frame rate against a clean image and a lower frame rate. */
internal val vpHighAccuracy = PreviewDrawer { c, w, h, t, after, scene, d ->
    VitaKit.landscape(c, w, h, d)
    AudioAppKit.beginScreen(c, BLACK)
    AudioAppKit.game(c, scene, screen, t)
    val u = screen.height() / 10f
    if (!after) {
        // Compact artefacts that jump around a few times a second.
        val seed = (t * 5f).toInt()
        for (i in 0 until 7) {
            val n = seed * 7 + i
            val x = screen.left + screen.width() * (0.08f + 0.84f * VitaKit.noise(n))
            val y = screen.top + screen.height() * (0.14f + 0.7f * VitaKit.noise(n + 91))
            val bw = u * (0.8f + 1.8f * VitaKit.noise(n + 7))
            fill.color = if (i % 2 == 0) alpha(0xFFFF00FF.toInt(), 0.55f) else alpha(0xFF00E5FF.toInt(), 0.5f)
            c.drawRect(x, y, x + bw, y + u * 0.35f, fill)
        }
    } else {
        glow(c, screen.centerX(), screen.centerY(), screen.height() * 0.5f, TEAL, 0.3f)
    }
    chip(c, if (after) "42" else "60", screen.right - u * 1.7f, screen.bottom - u * 1f, u * 0.85f, INK,
        alpha(if (after) AMBER else GREEN, 0.7f))
    AudioAppKit.endScreen(c, true)
}

/** GPU memory mapping: direct page-table mapping versus a staging double buffer between guest and GPU. */
internal val vpMemoryMapping = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val lx = w * 0.2f
    val rx = w * 0.8f
    val mx = w * 0.5f
    val bw = w * 0.15f
    val bh = h * 0.15f
    for (i in 0 until 3) {
        val y = h * (0.28f + 0.22f * i)
        rr(c, lx - bw / 2f, y - bh / 2f, lx + bw / 2f, y + bh / 2f, 4f * d, alpha(BLUE, 0.85f))
        rr(c, rx - bw / 2f, y - bh / 2f, rx + bw / 2f, y + bh / 2f, 4f * d, alpha(TEAL, 0.85f))
        if (!after) {
            VitaKit.flow(c, lx + bw / 2f, y, rx - bw / 2f, y, t * 0.7f + i * 0.33f, AMBER, d)
        } else {
            VitaKit.flow(c, lx + bw / 2f, y, mx - bw / 2f, y, t * 0.7f + i * 0.33f, AMBER, d)
            VitaKit.flow(c, mx + bw / 2f, y, rx - bw / 2f, y, t * 0.7f + i * 0.33f - 0.4f, AMBER, d)
        }
    }
    if (after) {
        // Two staging buffers that take turns being copied into and read from.
        val flip = (t * 1.4f).toInt() % 2
        for (i in 0 until 2) {
            val y = h * (0.39f + 0.22f * i)
            val busy = if (i == flip) 1f else 0.45f
            rr(c, mx - bw / 2f, y - bh * 0.8f, mx + bw / 2f, y + bh * 0.8f, 4f * d, alpha(AMBER, 0.25f + 0.5f * busy))
            rrStroke(c, mx - bw / 2f, y - bh * 0.8f, mx + bw / 2f, y + bh * 0.8f, 4f * d, AMBER, d)
        }
    }
    label(c, "RAM", lx, h * 0.9f, h * 0.075f, MUTED)
    label(c, "GPU", rx, h * 0.9f, h * 0.075f, MUTED)
}

/** Import textures: replacement tiles from a folder appear in the game's texture grid. */
internal val vpImportTextures = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val cell = h * 0.2f
    val gl = w * 0.5f
    val gt = h * 0.5f - cell * 1.5f
    val lit = if (after) smooth(0f, 1f, frac(t / 6f) * 1.3f) * 7f else 0f
    VitaKit.tiles(c, gl, gt, cell, 3, 3, lit)
    val fx = w * 0.22f
    AudioAppKit.folder(c, fx, h * 0.5f, h * 0.34f, if (after) AMBER else FAINT)
    if (after) {
        for (i in 0 until 3) VitaKit.flow(c, fx + h * 0.2f, h * 0.5f, gl - cell * 0.2f, gt + cell * (0.5f + i), t * 0.8f + i * 0.31f, AMBER, d)
    }
}

/** Export textures: tiles of the running game travel into a folder on storage. */
internal val vpExportTextures = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val cell = h * 0.2f
    val gl = w * 0.14f
    val gt = h * 0.5f - cell * 1.5f
    VitaKit.tiles(c, gl, gt, cell, 3, 3, 9f)
    val fx = w * 0.78f
    val fy = h * 0.5f
    AudioAppKit.folder(c, fx, fy, h * 0.34f, if (after) AMBER else FAINT)
    if (after) {
        // One tile at a time lifts off the grid and drops into the folder.
        val k = frac(t / 1.6f)
        val which = (t / 1.6f).toInt() % 9
        val sx = gl + (which % 3 + 0.5f) * cell
        val sy = gt + (which / 3 + 0.5f) * cell
        val e = smooth(0f, 1f, k)
        val px = lerp(sx, fx, e)
        val py = lerp(sy, fy, e) - sin(e * Math.PI.toFloat()) * h * 0.1f
        rr(c, px - cell * 0.35f, py - cell * 0.35f, px + cell * 0.35f, py + cell * 0.35f, cell * 0.1f,
            alpha(AudioAppKit.coverColor(which), 1f - 0.5f * e))
        if (k > 0.85f) glow(c, fx, fy, h * 0.2f, AMBER, 0.8f)
    } else {
        AudioAppKit.cross(c, fx, fy, h * 0.14f, RED)
    }
}

/** Export as PNG: DDS files that most viewers cannot open versus PNG files with a visible picture. */
internal val vpExportPng = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val cx = w * 0.5f
    val cy = h * 0.46f
    val s = h * 0.64f
    rr(c, cx - s * 0.36f, cy - s * 0.44f, cx + s * 0.36f, cy + s * 0.44f, s * 0.05f, 0xFF1D2733.toInt())
    rrStroke(c, cx - s * 0.36f, cy - s * 0.44f, cx + s * 0.36f, cy + s * 0.44f, s * 0.05f, if (after) TEAL else RIM, 1.4f * d)
    if (after) {
        VitaKit.thumb(c, cx - s * 0.3f, cy - s * 0.37f, cx + s * 0.3f, cy + s * 0.12f, false, d)
        AudioAppKit.check(c, cx + s * 0.23f, cy + s * 0.34f, s * 0.14f, GREEN)
    } else {
        // An unreadable preview: a hatched box with a question mark.
        rr(c, cx - s * 0.3f, cy - s * 0.37f, cx + s * 0.3f, cy + s * 0.12f, s * 0.03f, 0xFF2B3544.toInt())
        for (i in -3..3) line(c, cx + i * s * 0.1f - s * 0.08f, cy + s * 0.1f, cx + i * s * 0.1f + s * 0.08f, cy - s * 0.35f, 0x22FFFFFF, d)
        label(c, "?", cx, cy - s * 0.12f, s * 0.2f, MUTED)
        AudioAppKit.cross(c, cx + s * 0.23f, cy + s * 0.34f, s * 0.14f, RED)
    }
    chip(c, if (after) "PNG" else "DDS", cx - s * 0.12f, cy + s * 0.3f, s * 0.1f, INK, alpha(if (after) TEAL else FAINT, 0.7f))
}

/** Screenshot format: a blocky, small JPEG against a crisp, larger PNG; the bar shows the file size. */
internal val vpScreenshotFormat = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val l = w * 0.18f
    val r = w * 0.82f
    val top = h * 0.12f
    val bottom = h * 0.62f
    VitaKit.thumb(c, l, top, r, bottom, !after, d)
    // The shutter flash that repeats every few seconds.
    val flash = window(frac(t / 3f), 0.05f, 0.1f, 0.12f, 0.3f)
    if (flash > 0f) {
        fill.color = alpha(WHITE, 0.5f * flash)
        c.drawRect(l, top, r, bottom, fill)
    }
    val by = h * 0.8f
    rr(c, l, by - h * 0.03f, r, by + h * 0.03f, h * 0.03f, 0xFF243040.toInt())
    val size = if (after) 0.9f else 0.34f
    rr(c, l, by - h * 0.03f, l + (r - l) * size, by + h * 0.03f, h * 0.03f, if (after) TEAL else AMBER)
    label(c, if (after) "PNG" else "JPEG", (l + r) / 2f, h * 0.92f, h * 0.075f, MUTED, Paint.Align.CENTER)
}

/**
 * The four developer log switches in one drawing: a log window whose lines stay empty when the switch is off and
 * fill up when it is on. [kind] picks the icon in the corner: 0 validation, 1 shaders, 2 warnings, 3 archive.
 */
internal fun vpLogDrawer(kind: Int) = PreviewDrawer { c, w, h, t, after, _, d ->
    AudioAppKit.backdrop(c, w, h, d)
    val l = w * 0.1f
    val r = w * 0.9f
    VitaKit.card(c, l, h * 0.12f, r, h * 0.86f, d)
    val u = h * 0.074f
    // Icon.
    val ix = l + u * 1.7f
    val iy = h * 0.24f
    val col = if (after) when (kind) { 0 -> GREEN; 1 -> TEAL; 2 -> AMBER; else -> BLUE } else FAINT
    when (kind) {
        0 -> {
            val p = AudioAppKit.path
            p.reset()
            p.moveTo(ix, iy - u * 0.8f)
            p.lineTo(ix + u * 0.7f, iy - u * 0.5f)
            p.lineTo(ix + u * 0.6f, iy + u * 0.3f)
            p.lineTo(ix, iy + u * 0.85f)
            p.lineTo(ix - u * 0.6f, iy + u * 0.3f)
            p.lineTo(ix - u * 0.7f, iy - u * 0.5f)
            p.close()
            fill.color = col
            c.drawPath(p, fill)
            AudioAppKit.check(c, ix, iy, u * 0.9f, if (after) BLACK else MUTED)
        }
        1 -> label(c, "{ }", ix, iy, u * 1.6f, col)
        2 -> {
            val p = AudioAppKit.path
            p.reset()
            p.moveTo(ix, iy - u * 0.8f)
            p.lineTo(ix + u * 0.85f, iy + u * 0.65f)
            p.lineTo(ix - u * 0.85f, iy + u * 0.65f)
            p.close()
            fill.color = col
            c.drawPath(p, fill)
            label(c, "!", ix, iy + u * 0.1f, u * 1.1f, if (after) BLACK else MUTED)
        }
        else -> AudioAppKit.folder(c, ix, iy, u * 2.2f, col)
    }
    // Log lines scroll upwards while the switch is on.
    val rows = 6
    val top = h * 0.36f
    val step = (h * 0.84f - top) / rows
    val shift = if (after) frac(t * 0.8f) * step else 0f
    val first = if (after) (t * 0.8f).toInt() else 0
    c.save()
    c.clipRect(l, top - step * 0.2f, r, h * 0.84f)
    for (i in 0..rows) {
        val n = first + (rows - i)
        val y = top + (i + 0.5f) * step - shift + step * 0.0f
        val lineCol = if (!after) alpha(FAINT, 0.7f) else when ((n * 3) % 4) {
            0 -> alpha(GREEN, 0.9f)
            1 -> alpha(INK, 0.8f)
            2 -> alpha(AMBER, 0.85f)
            else -> alpha(TEAL, 0.85f)
        }
        val ww = (r - l) * (0.35f + 0.5f * VitaKit.noise(n + kind * 13)) * (if (after) 1f else 0.5f)
        dot(c, l + u * 0.8f, y, u * 0.16f, lineCol)
        bar(c, l + u * 1.3f, y, ww, u * 0.3f, lineCol)
    }
    c.restore()
    if (!after) AudioAppKit.cross(c, r - u * 1.2f, iy, u * 1.1f, mix(RED, MUTED, 0.3f))
}
