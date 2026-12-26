// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.ColorMatrix
import android.graphics.ColorMatrixColorFilter
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.RectF
import kotlin.math.ceil
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.pow
import kotlin.math.roundToInt

/**
 * Draws one [HelpPreviewKind] as "before" and "after" on the [MiniScene]. Everything is code-drawn;
 * small offscreen bitmaps stand in for low render resolutions, and are reused between frames.
 */
internal class HelpPreviewRenderer(private val kind: HelpPreviewKind?, private val custom: CustomPreview?) {
    private val scene = MiniScene()
    private val bitmaps = HashMap<String, Bitmap>()
    private val smooth = Paint(Paint.FILTER_BITMAP_FLAG or Paint.ANTI_ALIAS_FLAG)
    private val nearest = Paint().apply { isFilterBitmap = false; isAntiAlias = false }
    private val divider = Paint(Paint.ANTI_ALIAS_FLAG)
    private val layerPaint = Paint()
    private val src = Rect()
    private val dst = RectF()
    private var gammaPixels = IntArray(0)

    fun setStyle(style: SceneStyle) {
        scene.style = style
    }

    private var density = 1f

    fun sideLabels(): Pair<String, String>? = when (kind) {
        HelpPreviewKind.AspectRatio -> "4:3" to "16:9"
        else -> null
    }

    fun drawSplit(c: Canvas, w: Float, h: Float, t: Float, split: Float, density: Float) {
        this.density = density
        val x = w * split
        c.save()
        c.clipRect(0f, 0f, x, h)
        drawVariant(c, w, h, t, after = false)
        c.restore()
        c.save()
        c.clipRect(x, 0f, w, h)
        drawVariant(c, w, h, t, after = true)
        c.restore()

        divider.color = 0x66000000
        divider.strokeWidth = 4f * density
        c.drawLine(x, 0f, x, h, divider)
        // On the light stage a white line would vanish, so it turns slate there; the grip stays white.
        val light = PreviewTone.light
        divider.color = if (light) 0xFF64748B.toInt() else 0xFFFFFFFF.toInt()
        divider.strokeWidth = 2f * density
        c.drawLine(x, 0f, x, h, divider)
        // Grip in the middle of the divider.
        divider.style = Paint.Style.FILL
        divider.color = 0xFFFFFFFF.toInt()
        c.drawCircle(x, h / 2f, 11f * density, divider)
        if (light) {
            divider.style = Paint.Style.STROKE
            divider.strokeWidth = 1.5f * density
            divider.color = 0xFF64748B.toInt()
            c.drawCircle(x, h / 2f, 11f * density, divider)
            divider.style = Paint.Style.FILL
        }
        divider.color = 0xFF1B2330.toInt()
        val a = 4f * density
        val gy = h / 2f
        c.drawLine(x - a, gy - a * 0.8f, x - a, gy + a * 0.8f, divider.apply { strokeWidth = 1.6f * density })
        c.drawLine(x + a, gy - a * 0.8f, x + a, gy + a * 0.8f, divider)
        divider.style = Paint.Style.STROKE
    }

    fun drawSide(c: Canvas, w: Float, h: Float, t: Float, second: Boolean, density: Float) {
        this.density = density
        c.drawColor(0xFF000000.toInt())
        if (custom != null) {
            custom.drawer.draw(c, w, h, t, second, scene, density)
            return
        }
        when (kind) {
            HelpPreviewKind.AspectRatio -> {
                val bw = h * 4f / 3f
                val bmp = render("ar", bw, h, t, SceneOptions())
                src.set(0, 0, bmp.width, bmp.height)
                if (second) dst.set(0f, 0f, w, h) else dst.set((w - bw) / 2f, 0f, (w + bw) / 2f, h)
                c.drawBitmap(bmp, src, dst, smooth)
            }
            HelpPreviewKind.Widescreen -> if (second) {
                scene.draw(c, w, h, t, SceneOptions())
            } else {
                // A 4:3 picture stretched to the wide screen: everything is wider than it should be.
                val bmp = render("ws", h * 4f / 3f, h, t, SceneOptions())
                src.set(0, 0, bmp.width, bmp.height)
                dst.set(0f, 0f, w, h)
                c.drawBitmap(bmp, src, dst, smooth)
            }
            else -> drawVariant(c, w, h, t, second)
        }
    }

    private fun drawVariant(c: Canvas, w: Float, h: Float, t: Float, after: Boolean) {
        if (custom != null) {
            custom.drawer.draw(c, w, h, t, after, scene, density)
            return
        }
        val o = SceneOptions()
        when (kind!!) {
            HelpPreviewKind.Upscale ->
                if (after) scene.draw(c, w, h, t, o) else drawLow(c, "up", w, h, t, 0.25f, smoothScale = true, o)
            HelpPreviewKind.TextureFiltering -> scene.drawTextureCloseup(c, w, h, t, filtered = after)
            HelpPreviewKind.Anisotropic ->
                scene.draw(c, w, h, t, o.copy(floor = if (after) FloorBlur.None else FloorBlur.Anisotropic))
            HelpPreviewKind.Trilinear ->
                scene.draw(c, w, h, t, o.copy(floor = if (after) FloorBlur.Trilinear else FloorBlur.Bilinear))
            HelpPreviewKind.Fxaa ->
                drawLow(c, "aa", w, h, t, 0.34f, smoothScale = after, o.copy(antiAlias = after))
            HelpPreviewKind.Sharpening ->
                if (after) drawFiltered(c, w, h, t, o, sharpenMatrix) else drawLow(c, "cas", w, h, t, 0.45f, true, o)
            HelpPreviewKind.Deinterlacing -> drawInterlaced(c, w, h, t, combed = !after)
            HelpPreviewKind.Dithering -> scene.drawSkyCloseup(c, w, h, t, dithered = after)
            HelpPreviewKind.Brightness -> drawFiltered(c, w, h, t, o, if (after) brighter else darker)
            HelpPreviewKind.Contrast -> drawFiltered(c, w, h, t, o, if (after) moreContrast else lessContrast)
            HelpPreviewKind.Gamma -> drawGamma(c, w, h, t, if (after) 0.62f else 1.45f)
            HelpPreviewKind.Saturation -> drawFiltered(c, w, h, t, o, if (after) moreSaturation else lessSaturation)
            HelpPreviewKind.VSync -> {
                val fast = o.copy(pan = t * w * 0.75f, carSpeed = 3.2f)
                if (after) {
                    scene.draw(c, w, h, t, fast)
                } else {
                    // The new frame replaces the old one mid-scan: the picture is torn sideways.
                    val tear = h * (0.22f + 0.56f * frac(t * 0.83f))
                    c.save(); c.clipRect(0f, 0f, w, tear)
                    scene.draw(c, w, h, t, fast)
                    c.restore()
                    val old = t - 1f / 24f
                    c.save(); c.clipRect(0f, tear, w, h)
                    scene.draw(c, w, h, old, fast.copy(pan = old * w * 0.75f))
                    c.restore()
                }
            }
            HelpPreviewKind.FrameSkip -> {
                // Skipping frames: the picture only updates every few frames, so motion stutters.
                val shown = if (after) floor(t * 12f) / 12f else t
                scene.draw(c, w, h, shown, o.copy(carSpeed = 2.4f))
            }
            HelpPreviewKind.FrameLimiter ->
                // Without the limiter the game runs as fast as the device can: far too fast.
                scene.draw(c, w, h, if (after) t else t * 2.8f, o)
            HelpPreviewKind.AspectRatio, HelpPreviewKind.Widescreen -> scene.draw(c, w, h, t, o)
        }
    }

    /** Renders the scene at [factor] of the panel size and scales it up, like a lower internal resolution. */
    private fun drawLow(c: Canvas, key: String, w: Float, h: Float, t: Float, factor: Float, smoothScale: Boolean, o: SceneOptions) {
        val bmp = render(key, w * factor, h * factor, t, o)
        src.set(0, 0, bmp.width, bmp.height)
        dst.set(0f, 0f, w, h)
        c.drawBitmap(bmp, src, dst, if (smoothScale) smooth else nearest)
    }

    private fun render(key: String, w: Float, h: Float, t: Float, o: SceneOptions): Bitmap {
        val bw = max(8, ceil(w).toInt())
        val bh = max(8, ceil(h).toInt())
        val bmp = bitmaps[key]?.takeIf { it.width == bw && it.height == bh }
            ?: Bitmap.createBitmap(bw, bh, Bitmap.Config.ARGB_8888).also { bitmaps[key] = it }
        val bc = Canvas(bmp)
        bc.drawColor(0xFF000000.toInt())
        scene.draw(bc, bw.toFloat(), bh.toFloat(), t, o)
        return bmp
    }

    private fun drawFiltered(c: Canvas, w: Float, h: Float, t: Float, o: SceneOptions, matrix: ColorMatrix) {
        layerPaint.colorFilter = ColorMatrixColorFilter(matrix)
        c.saveLayer(0f, 0f, w, h, layerPaint)
        scene.draw(c, w, h, t, o)
        c.restore()
    }

    /** Gamma bends the mid-tones only: blacks and whites stay where they are. */
    private fun drawGamma(c: Canvas, w: Float, h: Float, t: Float, gamma: Float) {
        val key = if (gamma < 1f) "gHi" else "gLo"
        val bmp = render(key, w * 0.5f, h * 0.5f, t, SceneOptions())
        val n = bmp.width * bmp.height
        if (gammaPixels.size < n) gammaPixels = IntArray(n)
        val lut = if (gamma < 1f) lutHigh else lutLow
        bmp.getPixels(gammaPixels, 0, bmp.width, 0, 0, bmp.width, bmp.height)
        for (i in 0 until n) {
            val p = gammaPixels[i]
            gammaPixels[i] = (p and 0xFF000000.toInt()) or
                (lut[(p shr 16) and 0xFF] shl 16) or (lut[(p shr 8) and 0xFF] shl 8) or lut[p and 0xFF]
        }
        bmp.setPixels(gammaPixels, 0, bmp.width, 0, 0, bmp.width, bmp.height)
        src.set(0, 0, bmp.width, bmp.height)
        dst.set(0f, 0f, w, h)
        c.drawBitmap(bmp, src, dst, smooth)
    }

    /** Interlaced video shows odd and even lines from two moments; moving edges comb. */
    private fun drawInterlaced(c: Canvas, w: Float, h: Float, t: Float, combed: Boolean) {
        val o = SceneOptions(carSpeed = 3.6f, pan = t * w * 0.35f)
        if (!combed) {
            drawLow(c, "di", w, h, t, 0.5f, smoothScale = true, o)
            return
        }
        val now = render("diA", w * 0.5f, h * 0.5f, t, o)
        val prev = t - 1f / 20f
        val old = render("diB", w * 0.5f, h * 0.5f, prev, o.copy(pan = prev * w * 0.35f))
        val rowH = h / now.height
        var y = 0
        while (y < now.height) {
            val bmp = if (y % 2 == 0) now else old
            src.set(0, y, bmp.width, y + 1)
            dst.set(0f, y * rowH, w, (y + 1) * rowH + 0.5f)
            c.drawBitmap(bmp, src, dst, smooth)
            y++
        }
    }

    private companion object {
        fun frac(v: Float) = v - floor(v)

        fun offset(v: Float) = ColorMatrix(floatArrayOf(1f, 0f, 0f, 0f, v, 0f, 1f, 0f, 0f, v, 0f, 0f, 1f, 0f, v, 0f, 0f, 0f, 1f, 0f))
        fun contrast(k: Float): ColorMatrix {
            val o = 128f * (1f - k)
            return ColorMatrix(floatArrayOf(k, 0f, 0f, 0f, o, 0f, k, 0f, 0f, o, 0f, 0f, k, 0f, o, 0f, 0f, 0f, 1f, 0f))
        }
        fun saturation(s: Float) = ColorMatrix().apply { setSaturation(s) }
        fun lut(gamma: Float) = IntArray(256) { (255f * (it / 255f).pow(gamma)).roundToInt().coerceIn(0, 255) }

        val darker = offset(-38f)
        val brighter = offset(38f)
        val lessContrast = contrast(0.68f)
        val moreContrast = contrast(1.42f)
        val lessSaturation = saturation(0.25f)
        val moreSaturation = saturation(1.75f)
        val sharpenMatrix = contrast(1.08f)
        val lutLow = lut(1.45f)
        val lutHigh = lut(0.62f)
    }
}
