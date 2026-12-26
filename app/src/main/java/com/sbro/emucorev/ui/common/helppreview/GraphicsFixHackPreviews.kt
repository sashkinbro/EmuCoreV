// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import com.sbro.emucorev.ui.common.helppreview.GfxKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.GfxKit.BLUE
import com.sbro.emucorev.ui.common.helppreview.GfxKit.CORAL
import com.sbro.emucorev.ui.common.helppreview.GfxKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.GfxKit.INK
import com.sbro.emucorev.ui.common.helppreview.GfxKit.MUTED
import com.sbro.emucorev.ui.common.helppreview.GfxKit.PLAIN
import com.sbro.emucorev.ui.common.helppreview.GfxKit.TEAL
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.sin

// Hardware renderer fixes: what each glitch looks like before the fix and the clean picture after it.

/** A badge plate in this side's corner; returns its centre x (centre y is [badgeY]). */
private fun badge(c: Canvas, w: Float, d: Float, after: Boolean, hw: Float, hh: Float): Float {
    val cx = GfxKit.badgeX(after, w, hw, d)
    GfxIcons.plate(c, cx, GfxKit.badgeTop(d) + hh, hw, hh, d)
    return cx
}

private fun badgeY(d: Float, hh: Float) = GfxKit.badgeTop(d) + hh

/** A processor badge with a load meter: the cost of moving work to the CPU. */
private fun cpuLoadBadge(c: Canvas, w: Float, t: Float, d: Float, after: Boolean, load: Float) {
    val hw = 32f * d
    val hh = 12f * d
    val cx = badge(c, w, d, after, hw, hh)
    val cy = badgeY(d, hh)
    GfxIcons.chip(c, cx - hw + 12f * d, cy, 11f * d, AMBER, gpu = false)
    val v = load + 0.04f * sin(t * 3.1f)
    GfxIcons.meter(c, cx - hw + 25f * d, cy - 2.5f * d, hw * 2f - 32f * d, 5f * d, v, if (v > 0.65f) CORAL else GREEN)
}

/** Auto hardware fixes: off shows seams and a shifted glow; on, the database's fixes give a clean picture. */
internal val gfxAutoHwFixes = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    if (after) {
        GfxPost.bloom(c, scene, w, h, t, 0.45f)
        val hh = 16f * d
        val cx = badge(c, w, d, true, 16f * d, hh)
        GfxIcons.database(c, cx, badgeY(d, hh) - 1f * d, 18f * d, TEAL)
        GfxIcons.check(c, cx + 8f * d, badgeY(d, hh) + 7f * d, 5.5f * d, GREEN)
    } else {
        GfxPost.bloom(c, scene, w, h, t, 0.6f, dx = w * 0.03f, dy = h * 0.035f)
        GfxGlitch.seams(c, w, h, t, d, 12, 7, 0.55f)
    }
}

/** Render fixes off: the core's own per-game fixes are active and the picture is clean; disabling them brings the glitches back. */
internal val gfxDisableRenderFixes = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    val hh = 15f * d
    if (!after) {
        GfxPost.bloom(c, scene, w, h, t, 0.45f)
        val cx = badge(c, w, d, false, 15f * d, hh)
        GfxIcons.wrench(c, cx - 1f * d, badgeY(d, hh), 20f * d, INK)
        GfxIcons.check(c, cx + 8f * d, badgeY(d, hh) + 7f * d, 5.5f * d, GREEN)
        return@PreviewDrawer
    }
    GfxPost.bloom(c, scene, w, h, t, 0.6f, dx = -w * 0.03f, dy = h * 0.03f)
    GfxGlitch.seams(c, w, h, t, d, 10, 6, 0.5f)
    // A flickering black box: a broken effect pass.
    if (floor(t * 8f).toInt() % 5 != 0) {
        GfxKit.fill.color = 0xF0050505.toInt()
        c.drawRect(w * 0.56f, h * 0.36f, w * 0.74f, h * 0.55f, GfxKit.fill)
    }
    val cx = badge(c, w, d, true, 15f * d, hh)
    GfxIcons.wrench(c, cx - 1f * d, badgeY(d, hh), 20f * d, MUTED)
    GfxIcons.cross(c, cx + 8f * d, badgeY(d, hh) + 7f * d, 5.5f * d, CORAL)
}

/**
 * Hardware download mode: the accurate mode copies frames back from the GPU (moving dots), so glow effects
 * work but the picture hitches; a fast mode skips the copy: smooth, but the glow is gone.
 */
internal val gfxDownloadMode = PreviewDrawer { c, w, h, t, after, scene, d ->
    val cycle = t % 1.7f
    val shown = if (!after && cycle > 1.45f) t - (cycle - 1.45f) else t
    scene.draw(c, w, h, shown, PLAIN)
    if (!after) GfxPost.bloom(c, scene, w, h, shown, 0.55f)
    val hw = 36f * d
    val hh = 13f * d
    val cx = badge(c, w, d, after, hw, hh)
    val cy = badgeY(d, hh)
    val gx = cx - hw + 13f * d
    val px = cx + hw - 11f * d
    GfxIcons.chip(c, gx, cy, 10f * d, BLUE, gpu = true, spin = t * 6f)
    GfxIcons.chip(c, px, cy, 10f * d, AMBER, gpu = false)
    val x0 = gx + 11f * d
    val x1 = px - 10f * d
    GfxKit.stroke.color = if (after) 0x33FFFFFF else 0x66FFFFFF
    GfxKit.stroke.strokeWidth = 1.5f * d
    c.drawLine(x0, cy, x1, cy, GfxKit.stroke)
    if (after) {
        GfxIcons.cross(c, (x0 + x1) / 2f, cy, 5f * d, MUTED)
    } else {
        for (k in 0 until 3) {
            val f = ((t * 1.2f + k / 3f) % 1f)
            GfxKit.fill.color = TEAL
            c.drawCircle(x0 + (x1 - x0) * f, cy, 2.2f * d, GfxKit.fill)
        }
    }
}

/**
 * CPU sprite render size/level: a glow effect built from sprites breaks into shifted tiles when upscaled.
 * More of it is fixed (moved to the CPU) as the size threshold or level rises, at a CPU cost.
 */
private fun cpuSprites(level: Boolean) = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    GfxPost.bloomTiles(c, scene, w, h, t, 0.85f, 8, 5, d, if (after) 0.08f else 0.75f, 17)
    cpuLoadBadge(c, w, t, d, after, if (after) 0.78f else 0.3f)
    // What is being raised: the size threshold (a square) or the level (pips).
    val cx = GfxKit.badgeX(after, w, 32f * d, d)
    val cy = GfxKit.badgeTop(d) + 24f * d + 14f * d
    GfxIcons.plate(c, cx, cy, 16f * d, 10f * d, d)
    if (level) {
        for (i in 0 until 3) {
            val on = if (after) i < 3 else i < 1
            GfxKit.fill.color = if (on) AMBER else 0x44FFFFFF
            c.drawCircle(cx - 8f * d + i * 8f * d, cy, 2.8f * d, GfxKit.fill)
        }
    } else {
        val s = if (after) 6.5f * d else 3f * d
        GfxKit.stroke.color = AMBER
        GfxKit.stroke.strokeWidth = 1.5f * d
        c.drawRect(cx - s, cy - s, cx + s, cy + s, GfxKit.stroke)
    }
}

internal val gfxCpuSpriteSize = cpuSprites(level = false)
internal val gfxCpuSpriteLevel = cpuSprites(level = true)

private val PALETTE = intArrayOf(
    0xFF0D1B2A.toInt(), 0xFF1F3550.toInt(), 0xFF3A4E6B.toInt(), 0xFF6C6A78.toInt(),
    0xFFA9786A.toInt(), 0xFFD88E5C.toInt(), 0xFFF2A65A.toInt(), 0xFFFFD79A.toInt()
)
private val SCRAMBLED = intArrayOf(5, 0, 7, 2, 6, 1, 3, 4)

/** A palette strip badge in this side's corner. */
private fun paletteBadge(c: Canvas, w: Float, d: Float, after: Boolean, order: IntArray?, filled: Float, chip: Int, gpu: Boolean, t: Float) {
    val hw = 40f * d
    val hh = 11f * d
    val cx = badge(c, w, d, after, hw, hh)
    val cy = badgeY(d, hh)
    if (chip != 0) GfxIcons.chip(c, cx - hw + 12f * d, cy, if (gpu) 8f * d else 10f * d, chip, gpu, spin = t * 6f)
    val px = cx - hw + (if (chip != 0) 24f else 8f) * d
    GfxIcons.palette(c, px, cy - 5f * d, cx + hw - 7f * d - px, 10f * d, PALETTE, order, filled)
}

/** Software CLUT: the GPU path reads palettes wrongly (scrambled colours); the software path gets them right. */
internal val gfxSoftwareClut = PreviewDrawer { c, w, h, t, after, scene, d ->
    if (after) {
        scene.draw(c, w, h, t, PLAIN)
        paletteBadge(c, w, d, true, null, 1f, AMBER, gpu = false, t)
        return@PreviewDrawer
    }
    scene.draw(c, w, h, t, PLAIN)
    // The sky and the HUD come out in the wrong colours.
    GfxKit.saveFiltered(c, w, h, GfxKit.wrongPalette)
    c.clipRect(0f, 0f, w, GfxKit.horizon(scene, h))
    scene.draw(c, w, h, t, PLAIN)
    c.restore()
    paletteBadge(c, w, d, false, SCRAMBLED, 1f, 0, gpu = true, t)
}

private val gradedWarm = GfxKit.combined(GfxKit.saturation(1.25f), GfxKit.tint(1.08f, 0.98f, 0.86f), GfxKit.contrast(1.06f))
private val ungraded = GfxKit.combined(GfxKit.saturation(0.55f), GfxKit.contrast(0.92f, 6f))

/**
 * GPU target CLUT: the game paints its palette on the GPU first and then grades the picture with it. Off,
 * the palette is never picked up (empty strip, flat colours); on, it fills and the grade appears.
 */
internal val gfxGpuTargetClut = PreviewDrawer { c, w, h, t, after, scene, d ->
    GfxKit.saveFiltered(c, w, h, if (after) gradedWarm else ungraded)
    scene.draw(c, w, h, t, PLAIN)
    c.restore()
    val fill = if (after) MiniScene.smooth(0f, 1.2f, t % 4f) else 0f
    paletteBadge(c, w, d, after, null, if (after) max(0.13f, fill) else 0f, BLUE, gpu = true, t)
}

/**
 * GPU palette conversion: palettes converted on the CPU keep it busy and the game stutters; on the GPU the
 * same work is cheap and motion is smooth.
 */
internal val gfxGpuPaletteConversion = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, if (after) t else floor(t * 20f) / 20f, PLAIN)
    paletteBadge(c, w, d, after, null, 1f, if (after) BLUE else AMBER, gpu = after, t)
    val hw = 40f * d
    val cx = GfxKit.badgeX(after, w, hw, d)
    val y = GfxKit.badgeTop(d) + 26f * d
    GfxIcons.plate(c, cx, y + 6f * d, hw, 7f * d, d)
    GfxIcons.chip(c, cx - hw + 10f * d, y + 6f * d, 7f * d, AMBER, gpu = false)
    val v = (if (after) 0.3f else 0.88f) + 0.04f * sin(t * 3f)
    GfxIcons.meter(c, cx - hw + 20f * d, y + 3.5f * d, hw * 2f - 27f * d, 5f * d, v, if (after) GREEN else CORAL)
}

private val NEON = intArrayOf(0xFF3FE0C8.toInt(), 0xFFFFB347.toInt(), 0xFF4EA8FF.toInt(), 0xFFFF6B5B.toInt(), 0xFF62D98A.toInt())
private val WRONG_NEON = intArrayOf(0xFFB8FF2D.toInt(), 0xFF3AE85A.toInt(), 0xFFE8E23A.toInt(), 0xFF2DE8FF.toInt(), 0xFFFF2D55.toInt())
private var emblemBitmap: Bitmap? = null
private var emblemCanvas: Canvas? = null

/** A palette-cycling neon emblem: hexagon ring and diamond. */
private fun drawEmblem(c: Canvas, cx: Float, cy: Float, r: Float, t: Float, wrong: Boolean, d: Float) {
    val p = GfxKit.path
    val st = GfxKit.stroke
    for (ring in 0..1) {
        p.reset()
        val rr = if (ring == 0) r else r * 0.55f
        val sides = if (ring == 0) 6 else 4
        for (k in 0 until sides) {
            val a = (k * 2f * Math.PI / sides + if (ring == 0) Math.PI / 6 else 0.0).toFloat() + t * (if (ring == 0) 0.3f else -0.5f)
            val x = cx + kotlin.math.cos(a) * rr
            val y = cy + sin(a) * rr
            if (k == 0) p.moveTo(x, y) else p.lineTo(x, y)
        }
        p.close()
        // The palette cycles; read wrongly, the colours come out garish and swapped.
        val idx = ((t * 1.5f).toInt() + ring * 2) % NEON.size
        val color = if (wrong) WRONG_NEON[idx] else NEON[idx]
        st.color = GfxKit.withAlpha(color, 0.35f)
        st.strokeWidth = r * 0.3f
        c.drawPath(p, st)
        st.color = color
        st.strokeWidth = r * 0.1f
        c.drawPath(p, st)
    }
}

/**
 * Native palette draw: upscaled, the palette-coloured emblem gets the wrong colours and speckled fringes;
 * drawn at native precision its colours are right, if a little blocky.
 */
internal val gfxNativePaletteDraw = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    val cx = w * 0.5f
    val cy = h * 0.3f
    val r = h * 0.16f
    if (!after) {
        drawEmblem(c, cx, cy, r, t, wrong = true, d = d)
        val frame = floor(t * 20f).toInt()
        for (i in 0 until 60) {
            val a = GfxKit.hash(i * 3 + frame * 7) * 6.283f
            val rr = r * (0.75f + 0.5f * GfxKit.hash(i * 5 + frame))
            GfxKit.fill.color = if (i % 3 == 0) 0xFFE8E23A.toInt() else if (i % 3 == 1) 0xFF23E6C8.toInt() else 0xFFFF4D4D.toInt()
            c.drawRect(cx + kotlin.math.cos(a) * rr, cy + sin(a) * rr, cx + kotlin.math.cos(a) * rr + 1.8f * d, cy + sin(a) * rr + 1.8f * d, GfxKit.fill)
        }
        return@PreviewDrawer
    }
    // Native precision: drawn small and scaled up without smoothing.
    val size = 40
    var b = emblemBitmap
    if (b == null) {
        b = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888)
        emblemBitmap = b
        emblemCanvas = Canvas(b)
    }
    val bc = emblemCanvas!!
    bc.drawColor(0, android.graphics.PorterDuff.Mode.CLEAR)
    GfxKit.stroke.isAntiAlias = false
    drawEmblem(bc, size / 2f, size / 2f, size * 0.36f, t, wrong = false, d = 1f)
    GfxKit.stroke.isAntiAlias = true
    GfxKit.src.set(0, 0, size, size)
    val half = r / 0.36f / 2f
    GfxKit.dst.set(cx - half, cy - half, cx + half, cy + half)
    c.drawBitmap(b, GfxKit.src, GfxKit.dst, GfxKit.nearest)
}

/** CPU framebuffer conversion: on the GPU the 8-bit HUD comes out as colour garbage; converted on the CPU it is right, at a CPU cost. */
internal val gfxCpuFramebufferConversion = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    if (after) {
        cpuLoadBadge(c, w, t, d, true, 0.74f)
    } else {
        GfxKit.rect.set(w * 0.02f, h * 0.68f, w * 0.42f, h * 0.98f)
        GfxGlitch.garbage(c, GfxKit.rect, t, 14, 6, 41)
        cpuLoadBadge(c, w, t, d, false, 0.25f)
    }
}

/**
 * Auto flush: without flushing, a later pass reads a half-finished frame and the glow is cut off part way
 * down; flushing gives it the finished frame (at some cost, gauge).
 */
internal val gfxAutoFlush = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    if (after) {
        GfxPost.bloom(c, scene, w, h, t, 0.6f)
    } else {
        val cut = h * (0.2f + 0.55f * ((t * 0.6f) % 1f))
        c.save()
        c.clipRect(0f, 0f, w, cut)
        GfxPost.bloom(c, scene, w, h, t, 0.6f)
        c.restore()
        GfxKit.stroke.color = 0x55FFFFFF
        GfxKit.stroke.strokeWidth = 1f * d
        c.drawLine(0f, cut, w, cut, GfxKit.stroke)
    }
    val hw = 26f * d
    val hh = 14f * d
    val cx = badge(c, w, d, after, hw, hh)
    val cy = badgeY(d, hh)
    GfxIcons.layers(c, cx - hw + 13f * d, cy, 17f * d, if (after) TEAL else MUTED)
    GfxIcons.gauge(c, cx + hw - 12f * d, cy + 2f * d, 8f * d, if (after) 0.55f else 0.85f, if (after) AMBER else GREEN)
}

/**
 * Skip draw: a broken draw leaves a black box and a ghost layer over the game. A strip of the frame's draw
 * calls shows the chosen range being skipped; [start] or end marks which bound this help text is about.
 */
private fun skipDraw(start: Boolean) = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    if (!after) {
        GfxKit.fx.alpha = 80
        GfxShots.halfA.draw(c, scene, w, h, t, PLAIN, GfxKit.fx, dx = w * 0.06f, dy = -h * 0.04f)
        GfxKit.fxDone()
        GfxKit.fill.color = 0xF2030303.toInt()
        val j = GfxKit.hash(floor(t * 10f).toInt()) * 3f * d
        c.drawRect(w * 0.18f + j, h * 0.34f, w * 0.44f, h * 0.6f + j, GfxKit.fill)
    }
    val n = 18
    // The strip fits between the corner labels: at most 40% of the width.
    val bw = kotlin.math.min(6f * d, w * 0.4f / (n + (n - 1) * 0.5f))
    val gap = bw * 0.5f
    val total = n * bw + (n - 1) * gap
    val x0 = (w - total) / 2f
    val y0 = 12f * d
    val bh = 16f * d
    GfxIcons.plate(c, w / 2f, y0 + bh / 2f + 2f * d, total / 2f + 9f * d, bh / 2f + 7f * d, d)
    val first = 9
    val last = 12
    val head = (t * 7f) % (n + 4)
    for (i in 0 until n) {
        val x = x0 + i * (bw + gap)
        val bad = i in first..last
        val skipped = bad && after
        val tall = 0.45f + 0.55f * GfxKit.hash(i * 7)
        val top = y0 + 2f * d + bh * (1f - tall)
        val lit = i <= head
        GfxKit.fill.color = when {
            skipped -> 0x30FFFFFF
            bad -> GfxKit.withAlpha(CORAL, if (lit) 1f else 0.45f)
            else -> GfxKit.withAlpha(TEAL, if (lit) 1f else 0.45f)
        }
        GfxKit.rect.set(x, top, x + bw, y0 + 2f * d + bh)
        c.drawRoundRect(GfxKit.rect, 1.5f * d, 1.5f * d, GfxKit.fill)
    }
    if (after) {
        val pulse = 0.5f + 0.5f * sin(t * 4f)
        val lx = x0 + first * (bw + gap) - gap
        val rx = x0 + last * (bw + gap) + bw + gap
        val st = GfxKit.stroke
        st.strokeWidth = 1.8f * d
        for (side in 0..1) {
            val isStart = side == 0
            val focus = isStart == start
            st.color = if (focus) GfxKit.withAlpha(AMBER, 0.6f + 0.4f * pulse) else 0x99FFFFFF.toInt()
            val x = if (isStart) lx else rx
            val tick = if (isStart) 3f * d else -3f * d
            c.drawLine(x, y0, x, y0 + bh + 4f * d, st)
            c.drawLine(x, y0, x + tick, y0, st)
            c.drawLine(x, y0 + bh + 4f * d, x + tick, y0 + bh + 4f * d, st)
        }
    }
}

internal val gfxSkipDrawStart = skipDraw(start = true)
internal val gfxSkipDrawEnd = skipDraw(start = false)

/**
 * Texture inside render target: the rear-view mirror is the game's own picture used as a texture. Missed,
 * it is black static; detected, it shows the live view behind.
 */
internal val gfxTextureInsideRt = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    val mw = w * 0.36f
    val mh = h * 0.16f
    val r = GfxKit.rect2
    r.set((w - mw) / 2f, h * 0.05f, (w + mw) / 2f, h * 0.05f + mh)
    GfxKit.fill.color = 0xFF14181E.toInt()
    GfxKit.rect.set(r.left - 4f * d, r.top - 4f * d, r.right + 4f * d, r.bottom + 4f * d)
    c.drawRoundRect(GfxKit.rect, mh * 0.5f, mh * 0.5f, GfxKit.fill)
    c.save()
    GfxKit.path.reset()
    GfxKit.path.addRoundRect(r, mh * 0.42f, mh * 0.42f, android.graphics.Path.Direction.CW)
    c.clipPath(GfxKit.path)
    if (after) {
        val b = GfxShots.small.get(scene, w, h, t + 3.7f)
        // The middle band of the view, flipped left to right like a mirror.
        GfxKit.src.set(0, (b.height * 0.32f).toInt(), b.width, (b.height * 0.68f).toInt())
        c.save()
        c.scale(-1f, 1f, w / 2f, 0f)
        c.drawBitmap(b, GfxKit.src, r, GfxKit.smooth)
        c.restore()
        GfxKit.fill.color = 0x22FFFFFF
        c.drawRect(r.left, r.top, r.right, r.top + mh * 0.35f, GfxKit.fill)
    } else {
        c.drawColor(0xFF07090C.toInt())
        GfxGlitch.static(c, r, t, d, 120)
    }
    c.restore()
    GfxKit.stroke.color = 0xFF8C97A6.toInt()
    GfxKit.stroke.strokeWidth = 1.6f * d
    GfxKit.rect.set(r.left - 1f * d, r.top - 1f * d, r.right + 1f * d, r.bottom + 1f * d)
    c.drawRoundRect(GfxKit.rect, mh * 0.45f, mh * 0.45f, GfxKit.stroke)
}

/** Half-pixel offset: upscaled, the glow lands down and to the side with a faint double image; the offset puts it back in place. */
internal val gfxHalfPixelOffset = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    if (after) {
        GfxPost.bloom(c, scene, w, h, t, 0.55f)
    } else {
        GfxKit.fx.alpha = 85
        GfxShots.halfA.draw(c, scene, w, h, t, PLAIN, GfxKit.fx, dx = w * 0.012f, dy = h * 0.018f)
        GfxKit.fxDone()
        GfxPost.bloom(c, scene, w, h, t, 0.7f, dx = w * 0.035f, dy = h * 0.05f)
    }
}

private var hudBitmap: Bitmap? = null
private var hudCanvas: Canvas? = null

/**
 * Native scaling: upscaled, the HUD panel is drawn blurry, too big and off its frame; native scaling keeps
 * it sharp and in place.
 */
internal val gfxNativeScaling = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    val r = GfxKit.rect2
    GfxHud.bounds(w, h, r)
    if (after) {
        GfxHud.draw(c, r, t, 1.4f * d)
        return@PreviewDrawer
    }
    // Rendered small, then stretched from the wrong origin.
    val bw = max(16, (r.width() * 0.3f).toInt())
    val bh = max(8, (r.height() * 0.3f).toInt())
    var b = hudBitmap
    if (b == null || b.width != bw || b.height != bh) {
        b = Bitmap.createBitmap(bw, bh, Bitmap.Config.ARGB_8888)
        hudBitmap = b
        hudCanvas = Canvas(b)
    }
    val bc = hudCanvas!!
    bc.drawColor(0, android.graphics.PorterDuff.Mode.CLEAR)
    GfxKit.rect.set(0f, 0f, bw.toFloat(), bh.toFloat())
    GfxHud.draw(bc, GfxKit.rect, t, 1f)
    GfxKit.stroke.color = 0x885FD0C5.toInt()
    GfxKit.stroke.strokeWidth = 1.4f * d
    c.drawRoundRect(r, r.height() * 0.28f, r.height() * 0.28f, GfxKit.stroke)
    val grow = 1.28f
    GfxKit.src.set(0, 0, bw, bh)
    GfxKit.dst.set(r.left + r.width() * 0.08f, r.top + r.height() * 0.2f, r.left + r.width() * (0.08f + grow), r.top + r.height() * (0.2f + grow))
    c.drawBitmap(b, GfxKit.src, GfxKit.dst, GfxKit.smooth)
}

/**
 * Draws the HUD panel cut into sprite tiles. [mode]: 0 clean, 1 grid seams (round sprite), 2 vertical
 * seams (align sprite), 3 shimmering gaps (odd sprite positions).
 */
private fun drawTiledHud(c: Canvas, w: Float, h: Float, t: Float, d: Float, mode: Int) {
    val r = GfxKit.rect2
    GfxHud.bounds(w, h, r)
    val cols = if (mode == 2) 6 else 4
    val rows = if (mode == 2) 1 else 2
    val frame = floor(t * 15f).toInt()
    for (j in 0 until rows) for (i in 0 until cols) {
        val x0 = r.left + r.width() * i / cols
        val x1 = r.left + r.width() * (i + 1) / cols
        val y0 = r.top + r.height() * j / rows
        val y1 = r.top + r.height() * (j + 1) / rows
        c.save()
        c.clipRect(x0, y0, x1, y1)
        if (mode == 3) {
            val jx = if ((i + j + frame) % 2 == 0) 1.4f * d else -0.6f * d
            val jy = if ((i + frame) % 3 == 0) 1.2f * d else 0f
            c.clipRect(x0 + 1.2f * d, y0 + 1.2f * d, x1, y1)
            c.translate(jx, jy)
        }
        GfxHud.draw(c, r, t, 1.4f * d)
        c.restore()
    }
    if (mode == 1 || mode == 2) {
        val st = GfxKit.stroke
        st.strokeCap = Paint.Cap.BUTT
        st.strokeWidth = max(1f, 1.1f * d)
        for (i in 1 until cols) {
            val x = r.left + r.width() * i / cols
            st.color = if ((i + frame) % 3 == 0) 0xE0FFFFFF.toInt() else 0xB0FFE9B0.toInt()
            c.drawLine(x, r.top, x, r.bottom, st)
        }
        if (mode == 1) for (j in 1 until rows) {
            val y = r.top + r.height() * j / rows
            st.color = if (frame % 2 == 0) 0xE0FFFFFF.toInt() else 0x90FFFFFF.toInt()
            c.drawLine(r.left, y, r.right, y, st)
        }
        st.strokeCap = Paint.Cap.ROUND
    }
}

/** Round sprite: upscaled, the HUD and post layers show a grid of flickering seams; rounding closes them. */
internal val gfxRoundSprite = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    if (after) {
        drawTiledHud(c, w, h, t, d, 0)
    } else {
        GfxGlitch.seams(c, w, h, t, d, 10, 6, 0.3f)
        drawTiledHud(c, w, h, t, d, 1)
    }
}

/** Align sprite: thin vertical seams through the HUD and the picture; aligning hides them. */
internal val gfxAlignSprite = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    if (after) {
        drawTiledHud(c, w, h, t, d, 0)
    } else {
        GfxGlitch.seams(c, w, h, t, d, 14, 1, 0.4f)
        drawTiledHud(c, w, h, t, d, 2)
    }
}

/** Even sprite position: HUD tiles jitter by a pixel and tiny gaps shimmer between them; snapping steadies them. */
internal val gfxForceEvenSprite = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    drawTiledHud(c, w, h, t, d, if (after) 0 else 3)
}

/** Merge sprite: a fullscreen glow drawn as many sprites shows blocks, gaps and doubled strips; merged, it is one smooth glow. */
internal val gfxMergeSprite = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    if (after) GfxPost.bloom(c, scene, w, h, t, 0.75f) else GfxPost.bloomTiles(c, scene, w, h, t, 0.85f, 7, 4, d, 0.7f, 5)
}

/** Bilinear upscale: an upscaled glow pass in hard square blocks versus smoothly filtered. */
internal val gfxBilinearUpscale = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    GfxPost.bloom(c, scene, w, h, t, 0.8f, blocky = !after)
}

/**
 * Texture offset X/Y: the post layer and HUD land shifted sideways (or up/down) with a double image; the
 * offset lines them up. The badge arrow shows the direction.
 */
private fun textureOffset(vertical: Boolean) = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    val r = GfxKit.rect2
    GfxHud.bounds(w, h, r)
    if (after) {
        GfxPost.bloom(c, scene, w, h, t, 0.5f)
        GfxHud.draw(c, r, t, 1.4f * d)
    } else {
        val dx = if (vertical) 0f else w * 0.035f
        val dy = if (vertical) h * 0.05f else 0f
        GfxKit.fx.alpha = 90
        GfxShots.halfA.draw(c, scene, w, h, t, PLAIN, GfxKit.fx, dx = dx * 0.5f, dy = dy * 0.5f)
        GfxKit.fxDone()
        GfxPost.bloom(c, scene, w, h, t, 0.6f, dx = dx, dy = dy)
        GfxKit.stroke.color = 0x885FD0C5.toInt()
        GfxKit.stroke.strokeWidth = 1.4f * d
        c.drawRoundRect(r, r.height() * 0.28f, r.height() * 0.28f, GfxKit.stroke)
        r.offset(dx, dy)
        GfxHud.draw(c, r, t, 1.4f * d)
    }
    val hh = 13f * d
    val cx = badge(c, w, d, after, 13f * d, hh)
    val cy = badgeY(d, hh)
    val nudge = if (after) 0f else (0.5f + 0.5f * sin(t * 4f)) * 2.5f * d
    val a = 7f * d
    val color = if (after) TEAL else AMBER
    if (vertical) {
        GfxIcons.arrow(c, cx, cy - a + nudge, cx, cy + a + nudge, 1.8f * d, color)
    } else {
        GfxIcons.arrow(c, cx - a + nudge, cy, cx + a + nudge, cy, 1.8f * d, color)
    }
}

internal val gfxTextureOffsetX = textureOffset(vertical = false)
internal val gfxTextureOffsetY = textureOffset(vertical = true)

private val DARK_SWATCH = intArrayOf(0xFF2A3140.toInt())
private val darkLighting = GfxKit.combined(GfxKit.contrast(1.1f, -70f), GfxKit.tint(0.78f, 0.84f, 1.05f))

/**
 * Disable depth conversion: with depth converted, some games light their scenes far too dark; turning it
 * off restores the light (depth layers badge with or without the conversion arrow).
 */
internal val gfxDisableDepthConversion = PreviewDrawer { c, w, h, t, after, scene, d ->
    if (after) {
        scene.draw(c, w, h, t, PLAIN)
    } else {
        GfxKit.saveFiltered(c, w, h, darkLighting)
        scene.draw(c, w, h, t, PLAIN)
        c.restore()
    }
    val hw = 24f * d
    val hh = 14f * d
    val cx = badge(c, w, d, after, hw, hh)
    val cy = badgeY(d, hh)
    GfxIcons.layers(c, cx - hw + 12f * d, cy, 16f * d, BLUE)
    val ax = cx + 2f * d
    GfxIcons.arrow(c, ax, cy, ax + 10f * d, cy, 1.6f * d, if (after) 0x55FFFFFF else INK)
    if (after) {
        GfxIcons.cross(c, ax + 15f * d, cy, 5f * d, MUTED)
    } else {
        GfxIcons.palette(c, ax + 12f * d, cy - 4f * d, 8f * d, 8f * d, DARK_SWATCH, null)
    }
}

/**
 * Disable safe features: with the safety checks on, some games draw an oversized glow and thick outlines;
 * without them the effect is the right size.
 */
internal val gfxDisableSafeFeatures = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    val r = GfxKit.rect2
    GfxHud.bounds(w, h, r)
    if (after) {
        GfxPost.bloom(c, scene, w, h, t, 0.5f)
        GfxHud.draw(c, r, t, 1.4f * d)
    } else {
        GfxPost.bloom(c, scene, w, h, t, 0.75f, scale = 1.45f)
        GfxKit.stroke.color = 0xFF020406.toInt()
        GfxKit.stroke.strokeWidth = 7f * d
        c.drawRoundRect(r, r.height() * 0.28f, r.height() * 0.28f, GfxKit.stroke)
        GfxHud.draw(c, r, t, 4.5f * d)
    }
}

/** Preload frame data: the heat haze effect needs frame data in advance; without it there is no haze, with it the air shimmers. */
internal val gfxPreloadFrameData = PreviewDrawer { c, w, h, t, after, scene, d ->
    val b = GfxShots.full.get(scene, w, h, t)
    if (!after) {
        GfxKit.src.set(0, 0, b.width, b.height)
        GfxKit.dst.set(0f, 0f, w, h)
        c.drawBitmap(b, GfxKit.src, GfxKit.dst, GfxKit.smooth)
        return@PreviewDrawer
    }
    GfxPost.heatHaze(c, b, w, h, t, 0.012f)
    // Warm glow rising from the hot ground.
    val glow = 0.18f + 0.06f * sin(t * 2.1f)
    for (k in 0 until 6) {
        val y = h * (0.62f + k * 0.065f)
        GfxKit.fill.color = GfxKit.withAlpha(0xFFFF8A3D.toInt(), glow * k / 6f)
        c.drawRect(0f, y, w, y + h * 0.066f, GfxKit.fill)
    }
}

/**
 * Partial invalidation: only part of a changed texture is refreshed, so a block of the picture shows a
 * stale frame that jumps; invalidating the whole region keeps it current.
 */
internal val gfxDisablePartialInvalidation = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    if (after) return@PreviewDrawer
    val stale = floor(t / 1.3f) * 1.3f
    val b = GfxShots.stale.get(scene, w, h, stale)
    val x0 = w * 0.3f
    val x1 = w * 0.7f
    val y0 = h * 0.4f
    val y1 = h * 0.78f
    GfxKit.src.set((b.width * 0.3f).toInt(), (b.height * 0.4f).toInt(), (b.width * 0.7f).toInt(), (b.height * 0.78f).toInt())
    GfxKit.dst.set(x0, y0, x1, y1)
    c.drawBitmap(b, GfxKit.src, GfxKit.dst, GfxKit.smooth)
    GfxKit.stroke.color = 0x40FFFFFF
    GfxKit.stroke.strokeWidth = 1f * d
    c.drawRect(GfxKit.dst, GfxKit.stroke)
}

/**
 * Read targets on close: the game opens a menu and closes it again. Before, the glow is lost after the
 * transition; with targets read back, it survives.
 */
internal val gfxReadTargetsOnClose = PreviewDrawer { c, w, h, t, after, scene, d ->
    val cycle = 5f
    val p = t % cycle
    scene.draw(c, w, h, t, PLAIN)
    val lost = !after && p > 2.4f
    if (!lost) GfxPost.bloom(c, scene, w, h, t, 0.6f)
    // Menu in and out between 1.7 s and 3.1 s.
    val menu = MiniScene.smooth(1.7f, 2.0f, p) * (1f - MiniScene.smooth(2.8f, 3.1f, p))
    if (menu > 0f) {
        GfxKit.fill.color = GfxKit.withAlpha(0xFF05070A.toInt(), 0.65f * menu)
        c.drawRect(0f, 0f, w, h, GfxKit.fill)
        val mw = w * 0.34f
        val mh = h * 0.5f
        val cx = w / 2f
        val cy = h / 2f + (1f - menu) * h * 0.06f
        c.saveLayerAlpha(0f, 0f, w, h, (menu * 255).toInt())
        GfxIcons.plate(c, cx, cy, mw / 2f, mh / 2f, d, 0x665FD0C5)
        for (i in 0 until 3) {
            val y = cy - mh * 0.28f + i * mh * 0.26f
            GfxKit.rect.set(cx - mw * 0.36f, y - mh * 0.08f, cx + mw * 0.36f, y + mh * 0.08f)
            GfxKit.fill.color = if (i == 1) 0xCC5FD0C5.toInt() else 0x33FFFFFF
            c.drawRoundRect(GfxKit.rect, mh * 0.08f, mh * 0.08f, GfxKit.fill)
        }
        c.restore()
    }
}

private var signBitmap: Bitmap? = null

/** A small billboard picture: a checkered flag on blue with a gold ring. */
private fun sign(): Bitmap {
    signBitmap?.let { return it }
    val sw = 48
    val sh = 24
    val px = IntArray(sw * sh)
    for (y in 0 until sh) for (x in 0 until sw) {
        val dx = x - 34
        val dy = y - 12
        val d2 = dx * dx + dy * dy
        px[y * sw + x] = when {
            x in 6..25 && y in 5..18 -> if (((x - 6) / 4 + (y - 5) / 4) % 2 == 0) 0xFFF4EFE3.toInt() else 0xFF15181D.toInt()
            d2 in 30..56 -> 0xFFF2C230.toInt()
            d2 < 30 -> 0xFFE0573E.toInt()
            else -> if (y < 3 || y > sh - 4) 0xFF0F2A4A.toInt() else 0xFF1F4FD1.toInt()
        }
    }
    return Bitmap.createBitmap(px, sw, sh, Bitmap.Config.ARGB_8888).also { signBitmap = it }
}

/**
 * Estimate texture region: the game gives no proper size for the billboard texture. Guessed wrong it is
 * stretched into streaks and garbage; estimated, the picture fits.
 */
internal val gfxEstimateTextureRegion = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    val bw = w * 0.38f
    val bh = bw / 2f
    val sway = sin(t * 0.8f) * h * 0.01f
    val r = GfxKit.rect2
    r.set((w - bw) / 2f, h * 0.1f + sway, (w + bw) / 2f, h * 0.1f + bh + sway)
    GfxKit.fill.color = 0xFF20252C.toInt()
    c.drawRect(r.left + bw * 0.12f, r.bottom, r.left + bw * 0.16f, r.bottom + h * 0.2f, GfxKit.fill)
    c.drawRect(r.right - bw * 0.16f, r.bottom, r.right - bw * 0.12f, r.bottom + h * 0.2f, GfxKit.fill)
    GfxKit.rect.set(r.left - 3f * d, r.top - 3f * d, r.right + 3f * d, r.bottom + 3f * d)
    c.drawRoundRect(GfxKit.rect, 3f * d, 3f * d, GfxKit.fill)
    val s = sign()
    if (after) {
        GfxKit.src.set(0, 0, s.width, s.height)
        c.drawBitmap(s, GfxKit.src, r, GfxKit.smooth)
        return@PreviewDrawer
    }
    // Wrong region: the top of the picture stretched far too wide, then one row smeared down the rest.
    c.save()
    c.clipRect(r)
    GfxKit.src.set(0, 0, s.width / 3, s.height / 2)
    GfxKit.dst.set(r.left, r.top, r.right, r.top + r.height() * 0.45f)
    c.drawBitmap(s, GfxKit.src, GfxKit.dst, GfxKit.smooth)
    val row = (floor(t * 2f).toInt() % 6) + 9
    GfxKit.src.set(0, row, s.width, row + 1)
    GfxKit.dst.set(r.left, r.top + r.height() * 0.45f, r.right, r.bottom)
    c.drawBitmap(s, GfxKit.src, GfxKit.dst, GfxKit.nearest)
    GfxKit.rect.set(r.left + r.width() * 0.55f, r.top + r.height() * 0.6f, r.right, r.bottom)
    GfxGlitch.garbage(c, GfxKit.rect, t, 9, 4, 77)
    c.restore()
}
