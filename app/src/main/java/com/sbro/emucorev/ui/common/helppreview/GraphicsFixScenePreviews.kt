// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RadialGradient
import android.graphics.Shader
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

// Scene-wide looks: renderer backend, upscaling, presentation shaders, interlacing, mipmaps, texture
// streaming, blending, colour boost, cropping and frame pacing.

private const val ICON_CPU = 0
private const val ICON_GPU = 1
private const val ICON_GAUGE_LOW = 2
private const val ICON_GAUGE_HIGH = 3

/** A small badge with an icon and a number, in the corner of its own side. */
private fun numberBadge(c: Canvas, w: Float, t: Float, d: Float, after: Boolean, value: String, color: Int, icon: Int) {
    val hw = 34f * d
    val hh = 15f * d
    val cx = GfxKit.badgeX(after, w, hw, d)
    val cy = GfxKit.badgeTop(d) + hh
    GfxIcons.plate(c, cx, cy, hw, hh, d)
    val ix = cx - hw + 15f * d
    val s = 15f * d
    when (icon) {
        ICON_CPU -> GfxIcons.chip(c, ix, cy, s * 0.95f, AMBER, gpu = false)
        ICON_GPU -> GfxIcons.chip(c, ix, cy, s * 0.78f, TEAL, gpu = true, spin = t * 8f)
        ICON_GAUGE_LOW -> GfxIcons.gauge(c, ix, cy + s * 0.1f, s * 0.55f, 0.5f, GREEN)
        else -> GfxIcons.gauge(c, ix, cy + s * 0.1f, s * 0.55f, 0.85f, AMBER)
    }
    val tp = GfxKit.text
    tp.textAlign = Paint.Align.RIGHT
    tp.textSize = 13f * d
    tp.color = color
    c.drawText(value, cx + hw - 8f * d, cy + 4.6f * d, tp)
}

/** Renderer: the software renderer draws a choppy native-resolution picture on the CPU; Vulkan is smooth on the GPU. */
internal val gfxRenderer = PreviewDrawer { c, w, h, t, after, scene, d ->
    if (after) {
        scene.draw(c, w, h, t, PLAIN)
        numberBadge(c, w, t, d, true, "60", GREEN, ICON_GPU)
    } else {
        val step = floor(t * 14f) / 14f
        GfxShots.third.draw(c, scene, w, h, step, PLAIN, GfxKit.nearest)
        numberBadge(c, w, t, d, false, "14", AMBER, ICON_CPU)
    }
}

/**
 * SGSR: the same internal resolution reconstructed to the screen. A loupe glides across the lower part
 * of the picture (road edges, the car, the HUD; below the divider's grip) and magnifies exactly what is
 * under it: soft, smeared edges before, crisp ones after. Crossing the divider, it shows both at once.
 */
internal val gfxSgsr = PreviewDrawer { c, w, h, t, after, scene, d ->
    val shot = if (after) GfxShots.full else GfxShots.halfA
    if (after) scene.draw(c, w, h, t, PLAIN) else shot.draw(c, scene, w, h, t)
    val b = shot.get(scene, w, h, t)
    val lr = h * 0.16f
    val lx = w * (0.5f + 0.3f * sin(t * 0.4f))
    val ly = h * 0.72f
    val sx = lx
    val sy = ly
    val zoom = 2.2f
    c.save()
    GfxKit.path.reset()
    GfxKit.path.addCircle(lx, ly, lr, android.graphics.Path.Direction.CW)
    c.clipPath(GfxKit.path)
    c.translate(lx, ly)
    c.scale(zoom, zoom)
    c.translate(-sx, -sy)
    GfxKit.src.set(0, 0, b.width, b.height)
    GfxKit.dst.set(0f, 0f, w, h)
    if (after) {
        GfxKit.fx.colorFilter = sharpLook
        c.drawBitmap(b, GfxKit.src, GfxKit.dst, GfxKit.fx)
        GfxKit.fxDone()
    } else {
        c.drawBitmap(b, GfxKit.src, GfxKit.dst, GfxKit.smooth)
    }
    c.restore()
    GfxKit.stroke.color = 0x66000000
    GfxKit.stroke.strokeWidth = 5f * d
    c.drawCircle(lx, ly, lr, GfxKit.stroke)
    GfxKit.stroke.color = if (after) TEAL else 0xFFE9EEF4.toInt()
    GfxKit.stroke.strokeWidth = 2f * d
    c.drawCircle(lx, ly, lr, GfxKit.stroke)
}

private val sharpLook = GfxKit.combined(GfxKit.contrast(1.12f), GfxKit.saturation(1.08f))

/** TV shader: a soft, CRT-like triangular blend with scanlines, a faint phosphor mask and glow. */
internal val gfxTvShader = PreviewDrawer { c, w, h, t, after, scene, d ->
    if (!after) {
        scene.draw(c, w, h, t, PLAIN)
        return@PreviewDrawer
    }
    GfxKit.fx.colorFilter = tvBright
    GfxShots.halfA.draw(c, scene, w, h, t, PLAIN, GfxKit.fx)
    GfxKit.fxDone()
    GfxPost.bloom(c, scene, w, h, t, 0.35f)
    GfxPost.scanlines(c, w, h, 3f * d, 0.45f)
    GfxPost.mask(c, w, h, max(1f, d * 0.9f))
    GfxPost.vignette(c, w, h, 0.45f)
}

private val tvBright = GfxKit.combined(GfxKit.contrast(1.05f, 14f), GfxKit.saturation(1.1f))

/** The CRT slang preset: curved tube, scanlines, aperture mask, glow and bezel. */
private fun drawCrtPreset(c: Canvas, scene: MiniScene, w: Float, h: Float, t: Float, d: Float) {
    c.drawColor(0xFF000000.toInt())
    val b = GfxShots.halfA.get(scene, w, h, t)
    GfxPost.curved(c, b, w, h, 0.09f)
    GfxPost.bloom(c, scene, w, h, t, 0.4f, scale = 0.96f)
    GfxPost.scanlines(c, w, h, 3.2f * d, 0.5f)
    GfxPost.mask(c, w, h, max(1f, d))
    GfxPost.vignette(c, w, h, 0.55f)
    GfxPost.bezel(c, w, h, h * 0.03f, h * 0.1f)
}

/** A handheld LCD preset: chunky pixels with a visible pixel grid and a cool, flat tint. */
private fun drawLcdPreset(c: Canvas, scene: MiniScene, w: Float, h: Float, t: Float, d: Float) {
    GfxKit.nearest.colorFilter = lcdTint
    GfxShots.small.draw(c, scene, w, h, t, PLAIN, GfxKit.nearest)
    GfxKit.nearest.colorFilter = null
    val b = GfxShots.small.get(scene, w, h, t)
    val cell = w / b.width
    val s = GfxKit.stroke
    s.strokeCap = Paint.Cap.BUTT
    s.strokeWidth = max(1f, cell * 0.22f)
    s.color = 0x55000000
    var x = 0f
    while (x < w) { c.drawLine(x, 0f, x, h, s); x += cell }
    var y = 0f
    while (y < h) { c.drawLine(0f, y, w, y, s); y += cell }
    s.strokeCap = Paint.Cap.ROUND
}

private val lcdTint = GfxKit.combined(GfxKit.saturation(0.75f), GfxKit.contrast(0.9f, 10f), GfxKit.tint(0.95f, 1.02f, 1.05f))
private val redOnly = GfxKit.colorMatrix(1f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 1f, 0f)
private val greenBlueOnly = GfxKit.colorMatrix(0f, 0f, 0f, 0f, 0f, 0f, 1f, 0f, 0f, 0f, 0f, 0f, 1f, 0f, 0f, 0f, 0f, 0f, 1f, 0f)

/** A VHS preset: colour channels drift apart and a tracking band rolls down the picture. */
private fun drawVhsPreset(c: Canvas, scene: MiniScene, w: Float, h: Float, t: Float, d: Float) {
    c.drawColor(0xFF000000.toInt())
    val shift = (2.2f + 0.8f * sin(t * 3f)) * d
    GfxKit.fx.colorFilter = redOnly
    GfxShots.halfA.draw(c, scene, w, h, t, PLAIN, GfxKit.fx, dx = -shift)
    GfxKit.fx.colorFilter = greenBlueOnly
    GfxKit.fx.xfermode = GfxKit.addMode
    GfxShots.halfA.draw(c, scene, w, h, t, PLAIN, GfxKit.fx, dx = shift)
    GfxKit.fxDone()
    val band = h * ((t * 0.18f) - floor(t * 0.18f))
    GfxKit.rect.set(0f, band - h * 0.035f, w, band + h * 0.035f)
    GfxKit.fill.color = 0x33FFFFFF
    c.drawRect(GfxKit.rect, GfxKit.fill)
    GfxGlitch.static(c, GfxKit.rect, t, d, 40)
    GfxPost.scanlines(c, w, h, 2.5f * d, 0.25f)
}

/** RetroArch shaders: plain picture before; after, the presets cycle (CRT tube, handheld LCD, VHS). */
internal val gfxRetroArch = PreviewDrawer { c, w, h, t, after, scene, d ->
    if (!after) {
        scene.draw(c, w, h, t, PLAIN)
        return@PreviewDrawer
    }
    val period = 3.2f
    val k = t / period
    val idx = floor(k).toInt() % 3
    val fade = MiniScene.smooth(0.82f, 1f, k - floor(k))
    drawPreset(c, scene, w, h, t, d, idx)
    if (fade > 0f) {
        c.saveLayerAlpha(0f, 0f, w, h, (fade * 255).toInt())
        drawPreset(c, scene, w, h, t, d, (idx + 1) % 3)
        c.restore()
    }
    // Which preset is showing.
    val cx = w - 12f * d - 26f * d
    val cy = h - 14f * d - 8f * d
    GfxIcons.plate(c, cx, cy, 26f * d, 9f * d, d)
    for (i in 0 until 3) {
        val on = if (fade > 0.5f) (idx + 1) % 3 == i else idx == i
        GfxKit.fill.color = if (on) TEAL else 0x55FFFFFF
        c.drawCircle(cx - 14f * d + i * 14f * d, cy, if (on) 3.6f * d else 2.8f * d, GfxKit.fill)
    }
}

private fun drawPreset(c: Canvas, scene: MiniScene, w: Float, h: Float, t: Float, d: Float, idx: Int) = when (idx) {
    0 -> drawCrtPreset(c, scene, w, h, t, d)
    1 -> drawLcdPreset(c, scene, w, h, t, d)
    else -> drawVhsPreset(c, scene, w, h, t, d)
}

/** Shader on/off for this game: the chosen slang preset (a curved CRT) over the final picture. */
internal val gfxShaderEnable = PreviewDrawer { c, w, h, t, after, scene, d ->
    if (after) drawCrtPreset(c, scene, w, h, t, d) else scene.draw(c, w, h, t, PLAIN)
}

/**
 * Shader preset: before, a shader pack waiting to be installed; after, the pack's presets listed beside the
 * picture, one picked and applied.
 */
internal val gfxShaderPreset = PreviewDrawer { c, w, h, t, after, scene, d ->
    if (!after) {
        scene.draw(c, w, h, t, PLAIN)
        val hw = 22f * d
        val cx = GfxKit.badgeX(false, w, hw, d)
        val cy = GfxKit.badgeTop(d) + hw
        GfxIcons.plate(c, cx, cy, hw, hw, d)
        drawPack(c, cx, cy + 3f * d, 22f * d, t)
        return@PreviewDrawer
    }
    drawCrtPreset(c, scene, w, h, t, d)
    // Three preset cards on the right; the CRT one is picked.
    val cw = 30f * d
    val gap = 6f * d
    val x = w - 14f * d - cw
    val top = h / 2f - (cw * 3f + gap * 2f) / 2f
    GfxIcons.plate(c, x + cw / 2f, h / 2f, cw / 2f + 6f * d, (cw * 3f + gap * 2f) / 2f + 6f * d, d)
    for (i in 0 until 3) {
        val y = top + i * (cw + gap)
        GfxKit.rect.set(x, y, x + cw, y + cw)
        GfxKit.fill.color = 0xFF1A2432.toInt()
        c.drawRoundRect(GfxKit.rect, 6f * d, 6f * d, GfxKit.fill)
        drawPresetGlyph(c, i, x, y, cw, d)
        if (i == 0) {
            GfxKit.stroke.color = TEAL
            GfxKit.stroke.strokeWidth = 2f * d
            c.drawRoundRect(GfxKit.rect, 6f * d, 6f * d, GfxKit.stroke)
            GfxIcons.check(c, x + cw - 2f * d, y + 2f * d, 6f * d, TEAL)
        }
    }
}

/** A closed shader pack: a box with an arrow going in. */
private fun drawPack(c: Canvas, cx: Float, cy: Float, s: Float, t: Float) {
    val f = GfxKit.fill
    f.color = 0xFF9A7A4E.toInt()
    GfxKit.rect.set(cx - s * 0.55f, cy - s * 0.1f, cx + s * 0.55f, cy + s * 0.5f)
    c.drawRoundRect(GfxKit.rect, s * 0.08f, s * 0.08f, f)
    f.color = 0xFFC49A60.toInt()
    GfxKit.rect.set(cx - s * 0.62f, cy - s * 0.24f, cx + s * 0.62f, cy - s * 0.04f)
    c.drawRoundRect(GfxKit.rect, s * 0.06f, s * 0.06f, f)
    val bob = (sin(t * 3f) * 0.5f + 0.5f) * s * 0.12f
    GfxIcons.arrow(c, cx, cy - s * 0.72f + bob, cx, cy - s * 0.3f + bob, s * 0.12f, TEAL)
}

/** Tiny pictures of each preset's look, for the preset cards. */
private fun drawPresetGlyph(c: Canvas, i: Int, x: Float, y: Float, s: Float, d: Float) {
    val f = GfxKit.fill
    val m = s * 0.18f
    GfxKit.rect2.set(x + m, y + m, x + s - m, y + s - m)
    when (i) {
        0 -> {
            f.color = 0xFF3A4E6B.toInt()
            c.drawRoundRect(GfxKit.rect2, s * 0.14f, s * 0.14f, f)
            f.color = 0x88000000.toInt()
            var yy = GfxKit.rect2.top + 2f * d
            while (yy < GfxKit.rect2.bottom) { c.drawRect(GfxKit.rect2.left, yy, GfxKit.rect2.right, yy + 0.9f * d, f); yy += 2.4f * d }
            f.color = 0xFFF2A65A.toInt()
            c.drawCircle(GfxKit.rect2.centerX(), GfxKit.rect2.centerY(), s * 0.12f, f)
        }
        1 -> {
            val n = 4
            val cs = GfxKit.rect2.width() / n
            for (a in 0 until n) for (b in 0 until n) {
                f.color = if ((a + b) % 2 == 0) 0xFF8FB08A.toInt() else 0xFF5E7E5A.toInt()
                c.drawRect(GfxKit.rect2.left + a * cs + 0.5f * d, GfxKit.rect2.top + b * cs + 0.5f * d,
                    GfxKit.rect2.left + (a + 1) * cs - 0.5f * d, GfxKit.rect2.top + (b + 1) * cs - 0.5f * d, f)
            }
        }
        else -> {
            val cx = GfxKit.rect2.centerX()
            val cy = GfxKit.rect2.centerY()
            val r = s * 0.2f
            f.color = 0xC0FF4040.toInt(); c.drawCircle(cx - r * 0.35f, cy, r, f)
            f.color = 0xC040D0FF.toInt(); c.drawCircle(cx + r * 0.35f, cy, r, f)
        }
    }
}

/**
 * No-interlacing patches: before, the game's interlaced output combs on moving edges and its lines twitter;
 * after, the patched game draws whole progressive frames.
 */
internal val gfxNoInterlacing = PreviewDrawer { c, w, h, t, after, scene, d ->
    if (after) {
        scene.draw(c, w, h, t, SceneOptions(carSpeed = 3.6f, pan = t * w * 0.35f))
        val hw = 18f * d
        val cx = GfxKit.badgeX(true, w, hw, d)
        val cy = GfxKit.badgeTop(d) + hw
        GfxIcons.plate(c, cx, cy, hw, hw, d)
        drawBandage(c, cx, cy, 24f * d)
        return@PreviewDrawer
    }
    drawCombed(c, scene, w, h, t, 1f / 20f)
    // Field twitter: every other line dims on alternate fields.
    val odd = floor(t * 30f).toInt() % 2
    val f = GfxKit.fill
    f.color = 0x2E000000
    val row = max(2f, 1.5f * d)
    var y = odd * row
    while (y < h) { c.drawRect(0f, y, w, y + row, f); y += row * 2f }
}

/** Interleaves lines from two moments of a moving scene, the comb of interlaced video. */
private fun drawCombed(c: Canvas, scene: MiniScene, w: Float, h: Float, t: Float, lag: Float) {
    val now = GfxShots.halfA.get(scene, w, h, t, SceneOptions(carSpeed = 3.6f, pan = t * w * 0.35f))
    val prev = t - lag
    val old = GfxShots.halfB.get(scene, w, h, prev, SceneOptions(carSpeed = 3.6f, pan = prev * w * 0.35f))
    val rowH = h / now.height
    var y = 0
    while (y < now.height) {
        val b = if (y % 2 == 0) now else old
        GfxKit.src.set(0, y, b.width, y + 1)
        GfxKit.dst.set(0f, y * rowH, w, (y + 1) * rowH + 0.5f)
        c.drawBitmap(b, GfxKit.src, GfxKit.dst, GfxKit.smooth)
        y++
    }
}

/** A sticking-plaster: the "patch". */
private fun drawBandage(c: Canvas, cx: Float, cy: Float, s: Float) {
    c.save()
    c.rotate(-40f, cx, cy)
    GfxKit.rect.set(cx - s * 0.55f, cy - s * 0.2f, cx + s * 0.55f, cy + s * 0.2f)
    GfxKit.fill.color = 0xFFE7B98A.toInt()
    c.drawRoundRect(GfxKit.rect, s * 0.2f, s * 0.2f, GfxKit.fill)
    GfxKit.rect.set(cx - s * 0.18f, cy - s * 0.2f, cx + s * 0.18f, cy + s * 0.2f)
    GfxKit.fill.color = 0xFFF5DCC0.toInt()
    c.drawRect(GfxKit.rect, GfxKit.fill)
    GfxKit.fill.color = 0x66A0704A
    for (i in -1..1) for (j in -1..1 step 2) c.drawCircle(cx + i * s * 0.08f, cy + j * s * 0.07f, s * 0.025f, GfxKit.fill)
    c.restore()
}

/**
 * Anti-blur: alternating PS2 fields make the picture soft and bob up and down by a line; the anti-blur
 * handling gives one steady, sharp frame.
 */
internal val gfxAntiBlur = PreviewDrawer { c, w, h, t, after, scene, d ->
    if (after) {
        scene.draw(c, w, h, t, PLAIN)
        return@PreviewDrawer
    }
    val field = if (floor(t * 30f).toInt() % 2 == 0) 1f else -1f
    val bob = field * max(1.5f, h * 0.006f)
    GfxShots.halfA.draw(c, scene, w, h, t, PLAIN, GfxKit.smooth, dy = bob, scale = 1.03f)
    GfxKit.fx.alpha = 120
    GfxShots.halfA.draw(c, scene, w, h, t, PLAIN, GfxKit.fx, dy = -bob * 2.2f, scale = 1.03f)
    GfxKit.fxDone()
}

/**
 * Mipmapping: without mipmaps the far ground sparkles and crawls with aliasing; with them the distance is
 * calm and stable.
 */
internal val gfxMipmapping = PreviewDrawer { c, w, h, t, after, scene, d ->
    if (after) {
        scene.draw(c, w, h, t, GfxKit.TRILINEAR)
        return@PreviewDrawer
    }
    scene.draw(c, w, h, t, GfxKit.NO_AA)
    val horizon = GfxKit.horizon(scene, h)
    val frame = floor(t * 24f).toInt()
    val f = GfxKit.fill
    val s = max(1.5f, 1.4f * d)
    for (i in 0 until 90) {
        val x = GfxKit.hash(i * 7 + frame * 131) * w
        val depth = GfxKit.hash(i * 13 + frame * 71)
        val y = horizon + depth * depth * h * 0.2f + s
        val bright = GfxKit.hash(i + frame * 17) > 0.45f
        f.color = if (bright) 0xD0FFF6E0.toInt() else 0xB0000000.toInt()
        c.drawRect(x, y, x + s * (1.5f - depth), y + s * 0.8f, f)
    }
    // A few short crawling dashes: moiré on the far rows of the ground (not full-width lines, which
    // would read as a rendering bug through trees and buildings).
    val st = GfxKit.stroke
    st.strokeCap = Paint.Cap.BUTT
    st.strokeWidth = max(1f, 0.8f * d)
    for (k in 0 until 6) {
        val y = horizon + h * (0.014f + 0.018f * k) + (frame % 3) * 0.7f
        st.color = if ((k + frame) % 2 == 0) 0x55FFFFFF else 0x50000000
        for (j in 0 until 5) {
            val x0 = GfxKit.hash(k * 31 + j * 7 + frame * 13) * w
            val len = w * (0.03f + 0.05f * GfxKit.hash(k * 17 + j * 11 + frame * 5))
            c.drawLine(x0, y, x0 + len, y, st)
        }
    }
    st.strokeCap = Paint.Cap.ROUND
}

/**
 * Texture preloading: entering a new area, tiles of the picture first show blurry stand-in textures and
 * pop in one by one before; with preloading everything is ready at once.
 */
internal val gfxTexturePreloading = PreviewDrawer { c, w, h, t, after, scene, d ->
    val cycle = 4.5f
    val k = t / cycle
    val local = (k - floor(k)) * cycle
    scene.draw(c, w, h, t, PLAIN)
    if (!after) {
        val cols = 8
        val rows = 4
        val b = GfxShots.micro.get(scene, w, h, t)
        for (j in 0 until rows) for (i in 0 until cols) {
            val ready = 0.3f + 2.6f * GfxKit.hash(j * cols + i + floor(k).toInt() * 3)
            val x0 = w * i / cols
            val x1 = w * (i + 1) / cols
            val y0 = h * j / rows
            val y1 = h * (j + 1) / rows
            if (local < ready) {
                GfxKit.src.set(b.width * i / cols, b.height * j / rows, b.width * (i + 1) / cols, b.height * (j + 1) / rows)
                GfxKit.dst.set(x0, y0, x1, y1)
                c.drawBitmap(b, GfxKit.src, GfxKit.dst, GfxKit.nearest)
            } else if (local < ready + 0.3f) {
                // The texture lands: a quick flash.
                GfxKit.fill.color = GfxKit.withAlpha(0xFFFFFFFF.toInt(), 0.35f * (1f - (local - ready) / 0.3f))
                c.drawRect(x0, y0, x1, y1, GfxKit.fill)
            }
        }
    }
    // Both sides: a quick fade in as the new area loads.
    if (local < 0.35f) {
        GfxKit.fill.color = GfxKit.withAlpha(0xFF000000.toInt(), 1f - local / 0.35f)
        c.drawRect(0f, 0f, w, h, GfxKit.fill)
    }
}

private var puffShader: Shader? = null

/** Smoke puffs drifting up across the picture; [accurate] decides whether they blend like real smoke. */
private fun drawSmoke(c: Canvas, w: Float, h: Float, t: Float, d: Float, accurate: Boolean) {
    if (puffShader == null) {
        puffShader = RadialGradient(
            0f, 0f, 1f,
            intArrayOf(0xB0F4EADC.toInt(), 0x60E8DCCB, 0x00E8DCCB), floatArrayOf(0f, 0.5f, 1f), Shader.TileMode.CLAMP
        )
    }
    val f = GfxKit.fill
    for (i in 0 until 9) {
        val life = 6f
        val phase = (t / life + GfxKit.hash(i * 5)) % 1f
        val x = w * (0.08f + 0.84f * GfxKit.hash(i * 11)) + sin(t * 0.6f + i) * w * 0.03f
        val y = h * (0.92f - 0.6f * phase)
        val r = h * (0.08f + 0.16f * phase)
        val a = MiniScene.smooth(0f, 0.15f, phase) * (1f - MiniScene.smooth(0.7f, 1f, phase))
        if (accurate) {
            c.save()
            c.translate(x, y)
            c.scale(r * 1.25f, r * 1.25f)
            f.shader = puffShader
            f.alpha = (a * 255).toInt()
            c.drawCircle(0f, 0f, 1f, f)
            f.shader = null
            f.alpha = 255
            c.restore()
        } else {
            // Wrong blending: hard, opaque grey discs with a dark halo where the alpha went wrong.
            f.color = GfxKit.withAlpha(0xFF8E8A86.toInt(), 0.9f * a)
            c.drawCircle(x, y, r, f)
            GfxKit.stroke.color = GfxKit.withAlpha(0xFF101010.toInt(), 0.75f * a)
            GfxKit.stroke.strokeWidth = 3f * d
            c.drawCircle(x, y, r, GfxKit.stroke)
            f.color = GfxKit.withAlpha(0xFFB5B0A8.toInt(), 0.6f * a)
            c.drawCircle(x - r * 0.25f, y - r * 0.25f, r * 0.45f, f)
        }
    }
}

/** Blending accuracy: low levels draw smoke as hard grey discs with dark halos; higher levels blend it softly. */
internal val gfxBlendingAccuracy = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    drawSmoke(c, w, h, t, d, accurate = after)
}

/**
 * ROV: overlapping glass panes. Without ordered blending the overlaps flicker between the wrong and right
 * colours; with ROV they are always right, at some cost in speed (gauge).
 */
internal val gfxRov = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, t, PLAIN)
    val swap = !after && floor(t * 14f).toInt() % 3 != 0
    // Far pane first, near pane last; when wrongly ordered the far ones land on top.
    for (n in 0 until 3) {
        val i = if (swap) n else 2 - n
        val cx = w * (0.38f + i * 0.12f) + sin(t * 0.7f + i * 2f) * w * 0.03f
        val cy = h * (0.42f + i * 0.08f) + sin(t * 0.9f + i) * h * 0.03f
        val hw = w * (0.11f + 0.025f * (2 - i))
        val hh = h * (0.17f + 0.03f * (2 - i))
        GfxKit.rect.set(cx - hw, cy - hh, cx + hw, cy + hh)
        GfxKit.fill.color = GfxKit.withAlpha(
            when (i) { 0 -> CORAL; 1 -> AMBER; else -> TEAL },
            if (swap) 0.8f else 0.5f
        )
        c.drawRoundRect(GfxKit.rect, 10f * d, 10f * d, GfxKit.fill)
        GfxKit.stroke.color = 0x88FFFFFF.toInt()
        GfxKit.stroke.strokeWidth = 1.2f * d
        c.drawRoundRect(GfxKit.rect, 10f * d, 10f * d, GfxKit.stroke)
    }
    val hw = 22f * d
    val cx = GfxKit.badgeX(after, w, hw, d)
    val cy = GfxKit.badgeTop(d) + 18f * d
    GfxIcons.plate(c, cx, cy, hw, 18f * d, d)
    GfxIcons.gauge(c, cx, cy + 3f * d, 11f * d, if (after) 0.55f else 0.88f, if (after) AMBER else GREEN)
}

private val washed = GfxKit.combined(GfxKit.contrast(0.8f, 12f), GfxKit.saturation(0.65f))
private val boosted = GfxKit.combined(GfxKit.contrast(1.18f, -4f), GfxKit.saturation(1.4f))

/** Shade boost: a flat, washed-out picture versus one with tuned contrast and colour (sliders badge). */
internal val gfxShadeBoost = PreviewDrawer { c, w, h, t, after, scene, d ->
    GfxKit.saveFiltered(c, w, h, if (after) boosted else washed)
    scene.draw(c, w, h, t, PLAIN)
    c.restore()
    val hw = 26f * d
    val hh = 18f * d
    val cx = GfxKit.badgeX(after, w, hw, d)
    val cy = GfxKit.badgeTop(d) + hh
    GfxIcons.plate(c, cx, cy, hw, hh, d)
    val colors = intArrayOf(0xFFFFE08A.toInt(), INK, CORAL, TEAL)
    for (i in 0 until 4) {
        val x = cx - hw + 10f * d + i * 10.5f * d
        GfxKit.stroke.color = 0x55FFFFFF
        GfxKit.stroke.strokeWidth = 2f * d
        c.drawLine(x, cy - 11f * d, x, cy + 11f * d, GfxKit.stroke)
        val v = if (after) 0.5f + 0.4f * sin(t * 1.3f + i * 1.7f) else 0f
        GfxKit.fill.color = if (after) colors[i] else MUTED
        c.drawCircle(x, cy - v * 9f * d, 3.4f * d, GfxKit.fill)
    }
}

/**
 * Display crop: the source has unstable garbage lines along its edges; cropping trims them and the clean
 * picture is scaled to fill (crop marks show the trimmed border).
 */
internal val gfxDisplayCrop = PreviewDrawer { c, w, h, t, after, scene, d ->
    if (after) {
        c.save()
        c.scale(1.07f, 1.07f, w / 2f, h / 2f)
        scene.draw(c, w, h, t, PLAIN)
        c.restore()
        // The crop line around the trimmed picture.
        val pulse = 0.5f + 0.5f * sin(t * 2.5f)
        val inset = 5f * d
        GfxKit.rect.set(inset, inset, w - inset, h - inset)
        GfxKit.stroke.color = GfxKit.withAlpha(TEAL, 0.35f + 0.45f * pulse)
        GfxKit.stroke.strokeWidth = 1.6f * d
        c.drawRoundRect(GfxKit.rect, 8f * d, 8f * d, GfxKit.stroke)
        return@PreviewDrawer
    }
    scene.draw(c, w, h, t, PLAIN)
    GfxKit.rect.set(0f, 0f, w * 0.035f, h)
    GfxGlitch.garbage(c, GfxKit.rect, t, 2, 40, 11)
    GfxKit.rect.set(0f, 0f, w, h * 0.03f)
    GfxGlitch.garbage(c, GfxKit.rect, t, 60, 1, 23)
    // A jittering black bar down the right edge.
    val jitter = GfxKit.hash(floor(t * 12f).toInt()) * w * 0.012f
    GfxKit.fill.color = 0xFF050505.toInt()
    c.drawRect(w - w * 0.022f - jitter, 0f, w, h, GfxKit.fill)
    GfxKit.rect.set(0f, h - h * 0.025f, w, h)
    GfxGlitch.static(c, GfxKit.rect, t, d, 70)
}

/** Target FPS: the limiter's target; a higher target runs the game faster (dial and number). */
internal val gfxTargetFps = PreviewDrawer { c, w, h, t, after, scene, d ->
    scene.draw(c, w, h, if (after) t * 1.5f else t, PLAIN)
    numberBadge(c, w, t, d, after, if (after) "90" else "60", if (after) AMBER else GREEN, if (after) ICON_GAUGE_HIGH else ICON_GAUGE_LOW)
}

/**
 * Skip duplicate frames: a 30 FPS game on a 60 Hz screen repeats every frame. A strip of display slots
 * shows each repeat presented again (more GPU work) before, and skipped after.
 */
internal val gfxSkipDuplicates = PreviewDrawer { c, w, h, t, after, scene, d ->
    val shown = floor(t * 30f) / 30f
    scene.draw(c, w, h, shown, PLAIN)
    val n = 12
    // The strip fits between the corner labels: at most 42% of the width.
    val sw = kotlin.math.min(14f * d, w * 0.42f / (n + (n - 1) * 0.3f))
    val gap = sw * 0.3f
    val total = n * sw + (n - 1) * gap
    val x0 = (w - total) / 2f
    val y0 = 12f * d
    GfxIcons.plate(c, w / 2f, y0 + 4f * d + sw / 2f + 2f * d, total / 2f + 8f * d, sw / 2f + 9f * d, d)
    val head = (t * 5f) % n
    val frameColors = intArrayOf(TEAL, AMBER, BLUE, CORAL, GREEN, 0xFFE9D27A.toInt())
    for (i in 0 until n) {
        val x = x0 + i * (sw + gap)
        GfxKit.rect.set(x, y0 + 4f * d, x + sw, y0 + 4f * d + sw)
        val color = frameColors[(i / 2) % frameColors.size]
        val repeat = i % 2 == 1
        val passed = i <= head
        if (repeat && after) {
            GfxKit.stroke.color = GfxKit.withAlpha(color, if (passed) 0.8f else 0.35f)
            GfxKit.stroke.strokeWidth = 1.3f * d
            c.drawRoundRect(GfxKit.rect, 3f * d, 3f * d, GfxKit.stroke)
        } else {
            GfxKit.fill.color = GfxKit.withAlpha(color, if (passed) 1f else 0.35f)
            c.drawRoundRect(GfxKit.rect, 3f * d, 3f * d, GfxKit.fill)
        }
    }
    // Playhead.
    val hx = x0 + floor(head) * (sw + gap) + sw / 2f
    GfxKit.fill.color = INK
    c.drawCircle(hx, y0 + 4f * d + sw + 4f * d, 2.2f * d, GfxKit.fill)
    // GPU work for this side.
    val hw = 30f * d
    val cx = GfxKit.badgeX(after, w, hw, d)
    val cy = GfxKit.badgeTop(d) + 12f * d + 10f * d
    GfxIcons.plate(c, cx, cy, hw, 11f * d, d)
    GfxIcons.chip(c, cx - hw + 12f * d, cy, 9f * d, BLUE, gpu = true, spin = t * 6f)
    GfxIcons.meter(c, cx - hw + 24f * d, cy - 2.5f * d, hw * 2f - 32f * d, 5f * d,
        if (after) 0.45f + 0.04f * sin(t * 3f) else 0.85f + 0.04f * sin(t * 3f), if (after) GREEN else AMBER)
}
