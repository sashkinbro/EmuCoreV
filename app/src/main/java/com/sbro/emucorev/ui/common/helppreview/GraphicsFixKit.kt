// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Bitmap
import android.graphics.BitmapShader
import android.graphics.Canvas
import android.graphics.ColorMatrix
import android.graphics.ColorMatrixColorFilter
import android.graphics.LinearGradient
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PorterDuff
import android.graphics.PorterDuffXfermode
import android.graphics.RadialGradient
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import kotlin.math.PI
import kotlin.math.ceil
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.sin

/**
 * Shared drawing state for the graphics-fix previews. Every preview draws on the main thread and only one
 * help dialog is open at a time, so the paints, paths and offscreen pictures here are reused by all of them.
 */
internal object GfxKit {
    val fill = TonedPaint(Paint.ANTI_ALIAS_FLAG)
    val stroke = TonedPaint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    val text = TonedPaint(Paint.ANTI_ALIAS_FLAG).apply { typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD) }
    val smooth = Paint(Paint.FILTER_BITMAP_FLAG or Paint.ANTI_ALIAS_FLAG)
    val nearest = Paint().apply { isFilterBitmap = false; isAntiAlias = false }

    /** Bitmap paint for colour filters and blend modes; [fxDone] puts it back to plain. */
    val fx = Paint(Paint.FILTER_BITMAP_FLAG)
    /** Paint for colour-filtered layers; set its filter right before each saveLayer and leave it. */
    val layer = Paint()

    /** Draws the following content through [filter] until the matching restore. */
    fun saveFiltered(c: Canvas, w: Float, h: Float, filter: android.graphics.ColorFilter) {
        layer.colorFilter = filter
        c.saveLayer(0f, 0f, w, h, layer)
    }

    val path = Path()
    val path2 = Path()
    val rect = RectF()
    val rect2 = RectF()
    val src = Rect()
    val dst = RectF()

    val PLAIN = SceneOptions()
    val NO_AA = SceneOptions(antiAlias = false)
    val TRILINEAR = SceneOptions(floor = FloorBlur.Trilinear)

    const val TEAL = 0xFF5FD0C5.toInt()
    const val GREEN = 0xFF62D98A.toInt()
    const val AMBER = 0xFFF2B33D.toInt()
    const val CORAL = 0xFFFF6B5B.toInt()
    const val BLUE = 0xFF4EA8FF.toInt()
    const val INK = 0xFFE9EEF4.toInt()
    const val MUTED = 0xFF8A94A3.toInt()
    const val PLATE = 0xC00E141C.toInt()

    val addMode = PorterDuffXfermode(PorterDuff.Mode.ADD)
    val multiplyMode = PorterDuffXfermode(PorterDuff.Mode.MULTIPLY)

    fun fxDone() {
        fx.colorFilter = null
        fx.xfermode = null
        fx.shader = null
        fx.alpha = 255
        fx.isFilterBitmap = true
    }

    /** Where a game's horizon sits in each scene style, as a share of the height. */
    fun horizon(scene: MiniScene, h: Float): Float = h * when (scene.style) {
        SceneStyle.Race -> 0.56f
        SceneStyle.Shooter -> 0.5f
        SceneStyle.Rpg -> 0.55f
    }

    /** A stable pseudo-random value in 0..1 for an integer seed. */
    fun hash(i: Int): Float {
        val v = sin(i * 12.9898f + 4.1414f) * 43758.547f
        return v - floor(v)
    }

    fun withAlpha(color: Int, alpha: Float): Int =
        ((alpha.coerceIn(0f, 1f) * ((color ushr 24) and 0xFF)).toInt() shl 24) or (color and 0xFFFFFF)

    /** Top of the space under the "Before"/"After" chips in the panel corners. */
    fun badgeTop(d: Float) = 36f * d

    /** Centre x for a corner badge: left on the "before" side, right on the "after" side. */
    fun badgeX(after: Boolean, w: Float, halfWidth: Float, d: Float) =
        if (after) w - 12f * d - halfWidth else 12f * d + halfWidth

    fun colorMatrix(vararg m: Float) = ColorMatrixColorFilter(ColorMatrix(m))

    fun combined(vararg parts: ColorMatrix): ColorMatrixColorFilter {
        val out = ColorMatrix()
        for (p in parts) out.postConcat(p)
        return ColorMatrixColorFilter(out)
    }

    fun contrast(k: Float, offset: Float = 0f): ColorMatrix {
        val o = 128f * (1f - k) + offset
        return ColorMatrix(floatArrayOf(k, 0f, 0f, 0f, o, 0f, k, 0f, 0f, o, 0f, 0f, k, 0f, o, 0f, 0f, 0f, 1f, 0f))
    }

    fun saturation(s: Float) = ColorMatrix().apply { setSaturation(s) }

    fun tint(r: Float, g: Float, b: Float) =
        ColorMatrix(floatArrayOf(r, 0f, 0f, 0f, 0f, 0f, g, 0f, 0f, 0f, 0f, 0f, b, 0f, 0f, 0f, 0f, 0f, 1f, 0f))

    /** Colours turned inside out: the look of a palette read from the wrong place. */
    val wrongPalette = colorMatrix(
        -1.1f, 0f, 0f, 0f, 270f,
        0f, -1f, 0.15f, 0f, 250f,
        0f, 0.1f, -1.05f, 0f, 250f,
        0f, 0f, 0f, 1f, 0f
    )

    /** Keeps only the brightest parts of a picture: the source of a bloom glow. */
    val brightPass = colorMatrix(
        2.4f, 0f, 0f, 0f, -380f,
        0f, 2.4f, 0f, 0f, -380f,
        0f, 0f, 2.4f, 0f, -380f,
        0f, 0f, 0f, 1f, 0f
    )
}

/**
 * The game scene rendered into an offscreen bitmap at [factor] of the panel size, for post effects. It is
 * re-rendered only when the time, scene or options change, so both halves of a split share one render.
 */
internal class GfxShot(private val factor: Float) {
    private var bitmap: Bitmap? = null
    private var canvas: Canvas? = null
    private var lastT = Float.NaN
    private var lastScene: MiniScene? = null
    private var lastStyle: SceneStyle? = null
    private var lastOptions: SceneOptions? = null

    fun get(scene: MiniScene, w: Float, h: Float, t: Float, o: SceneOptions = GfxKit.PLAIN): Bitmap {
        val bw = max(8, ceil(w * factor).toInt())
        val bh = max(8, ceil(h * factor).toInt())
        var b = bitmap
        if (b == null || b.width != bw || b.height != bh) {
            b = Bitmap.createBitmap(bw, bh, Bitmap.Config.ARGB_8888)
            bitmap = b
            canvas = Canvas(b)
            lastT = Float.NaN
        }
        if (t != lastT || scene !== lastScene || scene.style != lastStyle || o != lastOptions) {
            val bc = canvas!!
            bc.drawColor(0xFF000000.toInt())
            scene.draw(bc, bw.toFloat(), bh.toFloat(), t, o)
            lastT = t
            lastScene = scene
            lastStyle = scene.style
            lastOptions = o
        }
        return b
    }

    /** Draws the shot stretched over the panel, offset by [dx]/[dy] and scaled by [scale] around the centre. */
    fun draw(
        c: Canvas, scene: MiniScene, w: Float, h: Float, t: Float,
        o: SceneOptions = GfxKit.PLAIN, paint: Paint = GfxKit.smooth,
        dx: Float = 0f, dy: Float = 0f, scale: Float = 1f
    ) {
        val b = get(scene, w, h, t, o)
        GfxKit.src.set(0, 0, b.width, b.height)
        val hw = w * scale / 2f
        val hh = h * scale / 2f
        GfxKit.dst.set(w / 2f - hw + dx, h / 2f - hh + dy, w / 2f + hw + dx, h / 2f + hh + dy)
        c.drawBitmap(b, GfxKit.src, GfxKit.dst, paint)
    }
}

/** The offscreen scene pictures, by role. */
internal object GfxShots {
    val full = GfxShot(1f)
    val halfA = GfxShot(0.5f)
    val halfB = GfxShot(0.5f)
    val third = GfxShot(0.34f)
    val stale = GfxShot(0.5f)
    val small = GfxShot(0.25f)
    val tiny = GfxShot(0.125f)
    val micro = GfxShot(0.0625f)
}

/** Post-process layers: bloom, CRT scanlines and mask, screen curvature, vignette. */
internal object GfxPost {
    /**
     * A bloom glow from the bright parts of the scene, added on top. It can be shifted, scaled or drawn
     * with blocky (unfiltered) upscaling to show the bugs upscaling fixes deal with.
     */
    fun bloom(
        c: Canvas, scene: MiniScene, w: Float, h: Float, t: Float, alpha: Float,
        dx: Float = 0f, dy: Float = 0f, scale: Float = 1f, blocky: Boolean = false, o: SceneOptions = GfxKit.PLAIN
    ) {
        val b = GfxShots.tiny.get(scene, w, h, t, o)
        val p = GfxKit.fx
        p.colorFilter = GfxKit.brightPass
        p.xfermode = GfxKit.addMode
        p.isFilterBitmap = !blocky
        GfxKit.src.set(0, 0, b.width, b.height)
        // Two passes, the second a little wider, for a soft falloff.
        for (pass in 0..1) {
            val grow = if (pass == 0 || blocky) 1f else 1.07f
            p.alpha = ((if (pass == 0) alpha else alpha * 0.55f).coerceIn(0f, 1f) * 255).toInt()
            val hw = w * scale * grow / 2f
            val hh = h * scale * grow / 2f
            GfxKit.dst.set(w / 2f - hw + dx, h / 2f - hh + dy, w / 2f + hw + dx, h / 2f + hh + dy)
            c.drawBitmap(b, GfxKit.src, GfxKit.dst, p)
            if (blocky) break
        }
        GfxKit.fxDone()
    }

    /**
     * Bloom drawn as a grid of sprites. Tiles marked broken by [broken] are drawn shifted with a seam, the
     * way split post-process sprites look when upscaled.
     */
    fun bloomTiles(
        c: Canvas, scene: MiniScene, w: Float, h: Float, t: Float, alpha: Float,
        cols: Int, rows: Int, d: Float, brokenShare: Float, seed: Int
    ) {
        val b = GfxShots.tiny.get(scene, w, h, t)
        val p = GfxKit.fx
        p.colorFilter = GfxKit.brightPass
        p.xfermode = GfxKit.addMode
        p.alpha = (alpha * 255).toInt()
        val flick = floor(t * 12f).toInt()
        for (j in 0 until rows) for (i in 0 until cols) {
            val sx0 = b.width * i / cols
            val sx1 = b.width * (i + 1) / cols
            val sy0 = b.height * j / rows
            val sy1 = b.height * (j + 1) / rows
            val x0 = w * i / cols
            val x1 = w * (i + 1) / cols
            val y0 = h * j / rows
            val y1 = h * (j + 1) / rows
            val broken = GfxKit.hash(seed + j * cols + i) < brokenShare
            if (broken) {
                // The sprite samples a little past its edge and lands a little off: a duplicated strip and a gap.
                val sh = (if ((flick + i + j) % 2 == 0) 2.5f else 1.5f) * d
                GfxKit.src.set(max(0, sx0 - 1), sy0, sx1, sy1)
                GfxKit.dst.set(x0 + sh, y0 + sh * 0.6f, x1 + sh * 0.4f, y1 + sh * 0.3f)
            } else {
                GfxKit.src.set(sx0, sy0, sx1, sy1)
                GfxKit.dst.set(x0, y0, x1, y1)
            }
            c.drawBitmap(b, GfxKit.src, GfxKit.dst, p)
        }
        GfxKit.fxDone()
        // Seams around the broken tiles.
        val s = GfxKit.stroke
        s.strokeCap = Paint.Cap.BUTT
        s.strokeWidth = 1.2f * d
        for (j in 0 until rows) for (i in 0 until cols) {
            if (GfxKit.hash(seed + j * cols + i) >= brokenShare) continue
            val x0 = w * i / cols
            val x1 = w * (i + 1) / cols
            val y0 = h * j / rows
            val y1 = h * (j + 1) / rows
            s.color = if ((flick + i) % 3 == 0) 0x70FFFFFF else 0x60000000
            c.drawLine(x1, y0, x1, y1, s)
            c.drawLine(x0, y1, x1, y1, s)
        }
        s.strokeCap = Paint.Cap.ROUND
    }

    private var scanShader: Shader? = null
    private var scanKey = -1f

    /** Dark horizontal scanlines every [period] pixels. */
    fun scanlines(c: Canvas, w: Float, h: Float, period: Float, alpha: Float) {
        if (scanShader == null || scanKey != period) {
            scanKey = period
            scanShader = LinearGradient(
                0f, 0f, 0f, period,
                intArrayOf(0x00000000, 0x00000000, 0xFF000000.toInt(), 0x00000000),
                floatArrayOf(0f, 0.35f, 0.7f, 1f), Shader.TileMode.REPEAT
            )
        }
        val p = GfxKit.fill
        p.shader = scanShader
        p.alpha = (alpha * 255).toInt()
        c.drawRect(0f, 0f, w, h, p)
        p.shader = null
        p.alpha = 255
    }

    private var maskShader: BitmapShader? = null
    private var maskCell = -1f
    private val maskMatrix = Matrix()

    /** An RGB phosphor / aperture mask multiplied over the picture. */
    fun mask(c: Canvas, w: Float, h: Float, cell: Float) {
        if (maskShader == null) {
            val px = intArrayOf(
                0xFFFFA8A8.toInt(), 0xFFA8FFA8.toInt(), 0xFFA8A8FF.toInt(),
                0xFFFFA8A8.toInt(), 0xFFA8FFA8.toInt(), 0xFFA8A8FF.toInt()
            )
            val bmp = Bitmap.createBitmap(px, 3, 2, Bitmap.Config.ARGB_8888)
            maskShader = BitmapShader(bmp, Shader.TileMode.REPEAT, Shader.TileMode.REPEAT)
        }
        if (maskCell != cell) {
            maskCell = cell
            maskMatrix.setScale(cell, cell)
            maskShader!!.setLocalMatrix(maskMatrix)
        }
        val p = GfxKit.fill
        p.shader = maskShader
        p.xfermode = GfxKit.multiplyMode
        c.drawRect(0f, 0f, w, h, p)
        p.shader = null
        p.xfermode = null
    }

    private const val MESH_X = 18
    private const val MESH_Y = 10
    private val meshVerts = FloatArray((MESH_X + 1) * (MESH_Y + 1) * 2)
    private var meshKey = 0L
    private var meshBend = 0f

    /** Draws [b] over the panel bowed out like a curved CRT tube. */
    fun curved(c: Canvas, b: Bitmap, w: Float, h: Float, bend: Float) {
        val key = (w.toLong() shl 32) or h.toLong()
        if (key != meshKey || bend != meshBend) {
            meshKey = key
            meshBend = bend
            var i = 0
            val fit = 1f / (1f - bend * 0.9f)
            for (y in 0..MESH_Y) for (x in 0..MESH_X) {
                val u = x * 2f / MESH_X - 1f
                val v = y * 2f / MESH_Y - 1f
                val k = (1f - bend * (u * u * 0.6f + v * v * 0.9f)) * fit
                meshVerts[i++] = w / 2f + u * k * w / 2f
                meshVerts[i++] = h / 2f + v * k * h / 2f
            }
        }
        c.drawBitmapMesh(b, MESH_X, MESH_Y, meshVerts, 0, null, 0, GfxKit.smooth)
    }

    /**
     * Displaces [b] with a shimmering heat haze that grows towards the bottom of the panel.
     */
    fun heatHaze(c: Canvas, b: Bitmap, w: Float, h: Float, t: Float, amount: Float) {
        var i = 0
        for (y in 0..MESH_Y) for (x in 0..MESH_X) {
            val u = x.toFloat() / MESH_X
            val v = y.toFloat() / MESH_Y
            val edge = if (x == 0 || x == MESH_X || y == 0 || y == MESH_Y) 0f else 1f
            val strength = MiniScene.smooth(0.35f, 1f, v) * amount * edge
            meshVerts[i++] = u * w + sin(v * 23f - t * 7f + u * 5f) * strength * w
            meshVerts[i++] = v * h + sin(u * 19f + t * 5.3f) * strength * h * 0.6f
        }
        meshKey = 0L
        c.drawBitmapMesh(b, MESH_X, MESH_Y, meshVerts, 0, null, 0, GfxKit.smooth)
    }

    private var vignette: Shader? = null
    private var vignetteKey = 0L

    fun vignette(c: Canvas, w: Float, h: Float, alpha: Float) {
        val key = (w.toLong() shl 32) or h.toLong()
        if (vignette == null || key != vignetteKey) {
            vignetteKey = key
            vignette = RadialGradient(
                w / 2f, h / 2f, max(w, h) * 0.62f,
                intArrayOf(0x00000000, 0x00000000, 0xFF000000.toInt()), floatArrayOf(0f, 0.55f, 1f),
                Shader.TileMode.CLAMP
            )
        }
        val p = GfxKit.fill
        p.shader = vignette
        p.alpha = (alpha * 255).toInt()
        c.drawRect(0f, 0f, w, h, p)
        p.shader = null
        p.alpha = 255
    }

    /** Black outside a rounded screen opening, like the bezel of a tube TV. */
    fun bezel(c: Canvas, w: Float, h: Float, inset: Float, radius: Float) {
        val p = GfxKit.path
        p.reset()
        p.fillType = Path.FillType.EVEN_ODD
        p.addRect(-2f, -2f, w + 2f, h + 2f, Path.Direction.CW)
        GfxKit.rect.set(inset, inset, w - inset, h - inset)
        p.addRoundRect(GfxKit.rect, radius, radius, Path.Direction.CW)
        GfxKit.fill.color = 0xFF050608.toInt()
        c.drawPath(p, GfxKit.fill)
        p.fillType = Path.FillType.WINDING
        GfxKit.stroke.color = 0x33FFFFFF
        GfxKit.stroke.strokeWidth = radius * 0.08f
        c.drawRoundRect(GfxKit.rect, radius, radius, GfxKit.stroke)
    }
}

/** Glitches drawn over the picture: seams between sprite tiles, garbage blocks, static noise. */
internal object GfxGlitch {
    /** Thin flickering seam lines across the picture where post-process sprites meet. */
    fun seams(c: Canvas, w: Float, h: Float, t: Float, d: Float, cols: Int, rows: Int, strength: Float) {
        val s = GfxKit.stroke
        s.strokeCap = Paint.Cap.BUTT
        s.strokeWidth = max(1f, 0.9f * d)
        val frame = floor(t * 15f).toInt()
        for (i in 1 until cols) {
            val x = w * i / cols
            val on = GfxKit.hash(i * 31 + frame)
            s.color = GfxKit.withAlpha(if (i % 2 == 0) 0xFFFFFFFF.toInt() else 0xFF000000.toInt(), strength * (0.35f + 0.65f * on))
            c.drawLine(x, 0f, x, h, s)
        }
        for (j in 1 until rows) {
            val y = h * j / rows
            val on = GfxKit.hash(j * 57 + frame)
            s.color = GfxKit.withAlpha(if (j % 2 == 0) 0xFF000000.toInt() else 0xFFFFFFFF.toInt(), strength * (0.35f + 0.65f * on))
            c.drawLine(0f, y, w, y, s)
        }
        s.strokeCap = Paint.Cap.ROUND
    }

    /** A flickering mosaic of wrong colours over [r]: data read in the wrong format. */
    fun garbage(c: Canvas, r: RectF, t: Float, cols: Int, rows: Int, seed: Int) {
        val frame = floor(t * 10f).toInt()
        val p = GfxKit.fill
        val cw = r.width() / cols
        val ch = r.height() / rows
        for (j in 0 until rows) for (i in 0 until cols) {
            val k = GfxKit.hash(seed + j * 37 + i * 11 + frame * 7)
            if (k < 0.12f) continue
            val hue = GfxKit.hash(seed + j * 13 + i * 5 + (frame / 2) * 3)
            p.color = when {
                hue < 0.2f -> 0xFFFF4D4D.toInt()
                hue < 0.4f -> 0xFF23E6C8.toInt()
                hue < 0.6f -> 0xFF1A1C22.toInt()
                hue < 0.8f -> 0xFFE8E23A.toInt()
                else -> 0xFF3A62F0.toInt()
            }
            p.alpha = (150 + 100 * k).toInt()
            c.drawRect(r.left + i * cw, r.top + j * ch, r.left + (i + 1) * cw, r.top + (j + 1) * ch, p)
        }
        p.alpha = 255
    }

    /** Grey static specks over [r]. */
    fun static(c: Canvas, r: RectF, t: Float, d: Float, count: Int) {
        val frame = floor(t * 24f).toInt()
        val p = GfxKit.fill
        val s = 1.6f * d
        for (i in 0 until count) {
            val x = r.left + GfxKit.hash(i * 7 + frame * 131) * r.width()
            val y = r.top + GfxKit.hash(i * 13 + frame * 71) * r.height()
            val v = (GfxKit.hash(i * 3 + frame) * 200).toInt() + 40
            p.color = (0xFF shl 24) or (v shl 16) or (v shl 8) or v
            c.drawRect(x, y, x + s, y + s, p)
        }
    }
}

/** Small code-drawn icons and HUD parts, all sized from their centre. */
internal object GfxIcons {
    /** A dark translucent rounded plate that badges sit on. */
    fun plate(c: Canvas, cx: Float, cy: Float, hw: Float, hh: Float, d: Float, border: Int = 0x30FFFFFF) {
        val r = GfxKit.rect
        r.set(cx - hw, cy - hh, cx + hw, cy + hh)
        GfxKit.fill.color = GfxKit.PLATE
        c.drawRoundRect(r, 9f * d, 9f * d, GfxKit.fill)
        GfxKit.stroke.color = border
        GfxKit.stroke.strokeWidth = 1f * d
        c.drawRoundRect(r, 9f * d, 9f * d, GfxKit.stroke)
    }

    /** A processor (square with pins on all sides) or a graphics card chip (wide, with a fan). */
    fun chip(c: Canvas, cx: Float, cy: Float, s: Float, color: Int, gpu: Boolean, spin: Float = 0f) {
        val f = GfxKit.fill
        val st = GfxKit.stroke
        val hw = if (gpu) s * 0.72f else s * 0.5f
        val hh = s * 0.5f
        st.strokeCap = Paint.Cap.BUTT
        st.strokeWidth = s * 0.08f
        st.color = GfxKit.withAlpha(color, 0.75f)
        if (gpu) {
            for (i in 0 until 6) {
                val x = cx - hw * 0.7f + i * hw * 0.28f
                c.drawLine(x, cy + hh, x, cy + hh + s * 0.14f, st)
            }
        } else {
            for (i in -1..1) {
                val o = i * s * 0.26f
                c.drawLine(cx + o, cy - hh, cx + o, cy - hh - s * 0.16f, st)
                c.drawLine(cx + o, cy + hh, cx + o, cy + hh + s * 0.16f, st)
                c.drawLine(cx - hw, cy + o, cx - hw - s * 0.16f, cy + o, st)
                c.drawLine(cx + hw, cy + o, cx + hw + s * 0.16f, cy + o, st)
            }
        }
        st.strokeCap = Paint.Cap.ROUND
        val r = GfxKit.rect
        r.set(cx - hw, cy - hh, cx + hw, cy + hh)
        f.color = 0xFF18202C.toInt()
        c.drawRoundRect(r, s * 0.14f, s * 0.14f, f)
        st.color = color
        st.strokeWidth = s * 0.07f
        c.drawRoundRect(r, s * 0.14f, s * 0.14f, st)
        if (gpu) {
            val fx = cx - hw * 0.38f
            val fr = hh * 0.62f
            st.strokeWidth = s * 0.05f
            c.drawCircle(fx, cy, fr, st)
            f.color = GfxKit.withAlpha(color, 0.85f)
            for (k in 0 until 3) {
                val a = spin + k * (2f * PI.toFloat() / 3f)
                c.drawLine(fx, cy, fx + cos(a) * fr * 0.8f, cy + sin(a) * fr * 0.8f, st)
            }
            c.drawCircle(fx, cy, fr * 0.22f, f)
            st.strokeWidth = s * 0.05f
            for (k in 0 until 3) {
                val x = cx + hw * (0.22f + k * 0.2f)
                c.drawLine(x, cy - hh * 0.55f, x, cy + hh * 0.55f, st)
            }
        } else {
            f.color = GfxKit.withAlpha(color, 0.9f)
            r.set(cx - s * 0.2f, cy - s * 0.2f, cx + s * 0.2f, cy + s * 0.2f)
            c.drawRoundRect(r, s * 0.06f, s * 0.06f, f)
        }
    }

    fun check(c: Canvas, cx: Float, cy: Float, r: Float, color: Int) {
        GfxKit.fill.color = color
        c.drawCircle(cx, cy, r, GfxKit.fill)
        val p = GfxKit.path
        p.reset()
        p.moveTo(cx - r * 0.45f, cy + r * 0.02f)
        p.lineTo(cx - r * 0.12f, cy + r * 0.36f)
        p.lineTo(cx + r * 0.48f, cy - r * 0.32f)
        GfxKit.stroke.color = 0xFF0E141C.toInt()
        GfxKit.stroke.strokeWidth = r * 0.26f
        c.drawPath(p, GfxKit.stroke)
    }

    fun cross(c: Canvas, cx: Float, cy: Float, r: Float, color: Int) {
        GfxKit.fill.color = color
        c.drawCircle(cx, cy, r, GfxKit.fill)
        GfxKit.stroke.color = 0xFF0E141C.toInt()
        GfxKit.stroke.strokeWidth = r * 0.26f
        val a = r * 0.38f
        c.drawLine(cx - a, cy - a, cx + a, cy + a, GfxKit.stroke)
        c.drawLine(cx - a, cy + a, cx + a, cy - a, GfxKit.stroke)
    }

    /** A toothed gear turned by [angle] radians. */
    fun gear(c: Canvas, cx: Float, cy: Float, r: Float, angle: Float, color: Int) {
        val f = GfxKit.fill
        f.color = color
        c.save()
        c.rotate(angle * 180f / PI.toFloat(), cx, cy)
        for (k in 0 until 8) {
            c.drawRect(cx - r * 0.17f, cy - r * 1.18f, cx + r * 0.17f, cy - r * 0.7f, f)
            c.rotate(45f, cx, cy)
        }
        c.restore()
        c.drawCircle(cx, cy, r * 0.86f, f)
        f.color = 0xFF18202C.toInt()
        c.drawCircle(cx, cy, r * 0.34f, f)
    }

    /** A game disc. */
    fun disc(c: Canvas, cx: Float, cy: Float, r: Float, color: Int) {
        val f = GfxKit.fill
        f.color = 0xFFD5DCE6.toInt()
        c.drawCircle(cx, cy, r, f)
        f.color = GfxKit.withAlpha(color, 0.75f)
        c.drawCircle(cx, cy, r * 0.82f, f)
        GfxKit.stroke.color = 0x66FFFFFF
        GfxKit.stroke.strokeWidth = r * 0.1f
        GfxKit.rect.set(cx - r * 0.62f, cy - r * 0.62f, cx + r * 0.62f, cy + r * 0.62f)
        c.drawArc(GfxKit.rect, 200f, 60f, false, GfxKit.stroke)
        f.color = 0xFF18202C.toInt()
        c.drawCircle(cx, cy, r * 0.22f, f)
    }

    /** A globe: everything app-wide. */
    fun globe(c: Canvas, cx: Float, cy: Float, r: Float, color: Int) {
        val f = GfxKit.fill
        f.color = 0xFF18202C.toInt()
        c.drawCircle(cx, cy, r, f)
        val s = GfxKit.stroke
        s.color = color
        s.strokeWidth = r * 0.11f
        c.drawCircle(cx, cy, r, s)
        GfxKit.rect.set(cx - r * 0.45f, cy - r, cx + r * 0.45f, cy + r)
        c.drawOval(GfxKit.rect, s)
        c.drawLine(cx, cy - r, cx, cy + r, s)
        c.drawLine(cx - r, cy, cx + r, cy, s)
        s.strokeWidth = r * 0.07f
        c.drawLine(cx - r * 0.86f, cy - r * 0.5f, cx + r * 0.86f, cy - r * 0.5f, s)
        c.drawLine(cx - r * 0.86f, cy + r * 0.5f, cx + r * 0.86f, cy + r * 0.5f, s)
    }

    /** A database cylinder (the game database of fixes). */
    fun database(c: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
        val f = GfxKit.fill
        val hw = s * 0.42f
        val eh = s * 0.14f
        for (k in 2 downTo 0) {
            val y = cy - s * 0.32f + k * s * 0.3f
            f.color = GfxKit.withAlpha(color, 0.55f + 0.15f * (2 - k))
            GfxKit.rect.set(cx - hw, y, cx + hw, y + s * 0.26f)
            c.drawRect(GfxKit.rect, f)
            GfxKit.rect.set(cx - hw, y + s * 0.26f - eh, cx + hw, y + s * 0.26f + eh)
            c.drawOval(GfxKit.rect, f)
        }
        f.color = color
        GfxKit.rect.set(cx - hw, cy - s * 0.32f - eh, cx + hw, cy - s * 0.32f + eh)
        c.drawOval(GfxKit.rect, f)
    }

    /** A wrench. */
    fun wrench(c: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
        c.save()
        c.rotate(-45f, cx, cy)
        val f = GfxKit.fill
        f.color = color
        GfxKit.rect.set(cx - s * 0.09f, cy - s * 0.18f, cx + s * 0.09f, cy + s * 0.5f)
        c.drawRoundRect(GfxKit.rect, s * 0.09f, s * 0.09f, f)
        c.drawCircle(cx, cy - s * 0.3f, s * 0.24f, f)
        f.color = 0xFF18202C.toInt()
        c.drawRect(cx - s * 0.08f, cy - s * 0.58f, cx + s * 0.08f, cy - s * 0.3f, f)
        c.restore()
    }

    /** A horizontal meter with a rounded track. */
    fun meter(c: Canvas, x: Float, y: Float, w: Float, h: Float, value: Float, color: Int) {
        val r = GfxKit.rect
        r.set(x, y, x + w, y + h)
        GfxKit.fill.color = 0x40FFFFFF
        c.drawRoundRect(r, h / 2f, h / 2f, GfxKit.fill)
        r.set(x, y, x + w * value.coerceIn(0.04f, 1f), y + h)
        GfxKit.fill.color = color
        c.drawRoundRect(r, h / 2f, h / 2f, GfxKit.fill)
    }

    /** A gauge dial with its needle at [value] (0..1). */
    fun gauge(c: Canvas, cx: Float, cy: Float, r: Float, value: Float, color: Int) {
        val s = GfxKit.stroke
        GfxKit.rect.set(cx - r, cy - r, cx + r, cy + r)
        s.strokeWidth = r * 0.16f
        s.color = 0x33FFFFFF
        c.drawArc(GfxKit.rect, 150f, 240f, false, s)
        s.color = color
        c.drawArc(GfxKit.rect, 150f, 240f * value.coerceIn(0f, 1f), false, s)
        val a = (150f + 240f * value.coerceIn(0f, 1f)) * PI.toFloat() / 180f
        s.strokeWidth = r * 0.1f
        s.color = GfxKit.INK
        c.drawLine(cx, cy, cx + cos(a) * r * 0.72f, cy + sin(a) * r * 0.72f, s)
        GfxKit.fill.color = GfxKit.INK
        c.drawCircle(cx, cy, r * 0.12f, GfxKit.fill)
    }

    /** A strip of palette swatches; [order] picks which colour goes in each slot (null = in order). */
    fun palette(c: Canvas, x: Float, y: Float, w: Float, h: Float, colors: IntArray, order: IntArray?, filled: Float = 1f) {
        val n = colors.size
        val sw = w / n
        val f = GfxKit.fill
        for (i in 0 until n) {
            if (i >= n * filled) {
                f.color = 0x22FFFFFF
            } else {
                f.color = colors[order?.get(i) ?: i]
            }
            GfxKit.rect.set(x + i * sw + sw * 0.08f, y, x + (i + 1) * sw - sw * 0.08f, y + h)
            c.drawRoundRect(GfxKit.rect, sw * 0.2f, sw * 0.2f, f)
        }
    }

    /** Arrow from (x0,y0) to (x1,y1) with a head. */
    fun arrow(c: Canvas, x0: Float, y0: Float, x1: Float, y1: Float, width: Float, color: Int) {
        val s = GfxKit.stroke
        s.color = color
        s.strokeWidth = width
        c.drawLine(x0, y0, x1, y1, s)
        val a = kotlin.math.atan2(y1 - y0, x1 - x0)
        val hl = width * 2.6f
        c.drawLine(x1, y1, x1 - cos(a - 0.6f) * hl, y1 - sin(a - 0.6f) * hl, s)
        c.drawLine(x1, y1, x1 - cos(a + 0.6f) * hl, y1 - sin(a + 0.6f) * hl, s)
    }

    /** Three stacked layers (render passes). */
    fun layers(c: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
        val p = GfxKit.path
        val f = GfxKit.fill
        for (k in 2 downTo 0) {
            val y = cy + (k - 1) * s * 0.24f
            p.reset()
            p.moveTo(cx, y - s * 0.22f)
            p.lineTo(cx + s * 0.48f, y)
            p.lineTo(cx, y + s * 0.22f)
            p.lineTo(cx - s * 0.48f, y)
            p.close()
            f.color = GfxKit.withAlpha(color, 0.45f + 0.27f * (2 - k))
            c.drawPath(p, f)
        }
    }
}

/**
 * A lap/quest timer HUD panel at the top centre, built like a game HUD from sprite tiles: the sprite fixes
 * show their seams and gaps on it.
 */
internal object GfxHud {
    private val chars = CharArray(7)

    fun bounds(w: Float, h: Float, out: RectF) {
        val pw = w * 0.36f
        val ph = h * 0.17f
        out.set((w - pw) / 2f, h * 0.05f, (w + pw) / 2f, h * 0.05f + ph)
    }

    /** Draws the panel in [r] (normally [bounds]); [outline] is the frame stroke width. */
    fun draw(c: Canvas, r: RectF, t: Float, outline: Float) {
        val f = GfxKit.fill
        val ph = r.height()
        val rad = ph * 0.28f
        f.color = 0xD90E1621.toInt()
        c.drawRoundRect(r, rad, rad, f)
        GfxKit.stroke.color = 0xCC5FD0C5.toInt()
        GfxKit.stroke.strokeWidth = outline
        c.drawRoundRect(r, rad, rad, GfxKit.stroke)
        // Stopwatch with a sweeping hand.
        val sx = r.left + ph * 0.5f
        val sy = r.top + ph * 0.5f
        val sr = ph * 0.26f
        GfxKit.stroke.strokeWidth = ph * 0.06f
        GfxKit.stroke.color = GfxKit.AMBER
        c.drawCircle(sx, sy, sr, GfxKit.stroke)
        c.drawLine(sx, sy - sr * 1.15f, sx, sy - sr * 1.4f, GfxKit.stroke)
        val a = t * 2.4f
        c.drawLine(sx, sy, sx + sin(a) * sr * 0.75f, sy - cos(a) * sr * 0.75f, GfxKit.stroke)
        // Running time m:ss.cc.
        val total = 84.37f + t
        val m = (total / 60f).toInt() % 10
        val sec = (total % 60f).toInt()
        val cs = ((total - floor(total)) * 100f).toInt()
        chars[0] = '0' + m
        chars[1] = ':'
        chars[2] = '0' + sec / 10
        chars[3] = '0' + sec % 10
        chars[4] = '.'
        chars[5] = '0' + cs / 10
        chars[6] = '0' + cs % 10
        val tp = GfxKit.text
        tp.textAlign = Paint.Align.LEFT
        tp.textSize = ph * 0.4f
        tp.color = GfxKit.INK
        c.drawText(chars, 0, 7, r.left + ph * 0.95f, r.top + ph * 0.52f, tp)
        // Progress bar with checkpoints.
        val bx = r.left + ph * 0.95f
        val bw = r.right - ph * 0.3f - bx
        val by = r.top + ph * 0.7f
        val prog = (t / 6f) - floor(t / 6f)
        GfxIcons.meter(c, bx, by, bw, ph * 0.1f, prog, GfxKit.TEAL)
        for (k in 1..4) {
            val x = bx + bw * k / 5f
            f.color = if (prog * 5f >= k) GfxKit.INK else 0xFF3A4656.toInt()
            c.drawCircle(x, by + ph * 0.05f, ph * 0.065f, f)
        }
    }
}

/** The performance overlay as the app draws it: a compact FPS counter or a detailed stats panel. */
internal object GfxFps {
    private val FPS = arrayOf("59", "60", "60", "58", "60", "59")
    private val MS = arrayOf("16.8 ms", "16.7 ms", "16.6 ms", "17.1 ms", "16.7 ms", "16.9 ms")
    private val CPU = arrayOf("41%", "44%", "39%", "47%", "42%", "40%")
    private val GPU = arrayOf("33%", "31%", "35%", "38%", "32%", "34%")

    private fun idx(t: Float) = ((t * 2f).toInt() % 6 + 6) % 6

    /** The compact counter; ([x],[y]) is the corner it hugs. */
    fun compact(c: Canvas, x: Float, y: Float, right: Boolean, bottom: Boolean, scale: Float, t: Float, h: Float, d: Float) {
        val tp = GfxKit.text
        val ts = h * 0.075f * scale
        tp.textSize = ts
        tp.textAlign = Paint.Align.LEFT
        val s = FPS[idx(t)]
        val tw = tp.measureText(s)
        val pad = ts * 0.5f
        val dot = ts * 0.2f
        val bw = pad + dot * 2f + pad * 0.6f + tw + pad
        val bh = ts * 1.5f
        val left = if (right) x - bw else x
        val top = if (bottom) y - bh else y
        GfxKit.rect.set(left, top, left + bw, top + bh)
        GfxKit.fill.color = 0xC00A0F16.toInt()
        c.drawRoundRect(GfxKit.rect, bh * 0.3f, bh * 0.3f, GfxKit.fill)
        GfxKit.fill.color = GfxKit.withAlpha(GfxKit.GREEN, 0.6f + 0.4f * (0.5f + 0.5f * sin(t * 4f)))
        c.drawCircle(left + pad + dot, top + bh / 2f, dot, GfxKit.fill)
        tp.color = GfxKit.GREEN
        c.drawText(s, left + pad + dot * 2f + pad * 0.6f, top + bh / 2f + ts * 0.36f, tp)
    }

    /**
     * The detailed panel with [rows] metrics (1..5): fps, frame time, CPU, GPU and a frame-time graph.
     * Rows from [newFrom] on glow briefly, to show they were just switched on.
     */
    fun extended(
        c: Canvas, x: Float, y: Float, right: Boolean, bottom: Boolean, scale: Float, rows: Int,
        t: Float, h: Float, d: Float, newFrom: Int = 99
    ) {
        val tp = GfxKit.text
        val ts = h * 0.062f * scale
        tp.textSize = ts
        tp.textAlign = Paint.Align.LEFT
        val rowH = ts * 1.55f
        val pad = ts * 0.55f
        val bw = ts * 6.6f
        val bh = pad * 2f + rowH * rows - ts * 0.3f
        val left = if (right) x - bw else x
        val top = if (bottom) y - bh else y
        GfxKit.rect.set(left, top, left + bw, top + bh)
        GfxKit.fill.color = 0xC80A0F16.toInt()
        c.drawRoundRect(GfxKit.rect, ts * 0.5f, ts * 0.5f, GfxKit.fill)
        GfxKit.stroke.color = 0x26FFFFFF
        GfxKit.stroke.strokeWidth = d
        c.drawRoundRect(GfxKit.rect, ts * 0.5f, ts * 0.5f, GfxKit.stroke)
        val i = idx(t)
        val ix = left + pad + ts * 0.45f
        val vx = left + pad + ts * 1.3f
        for (row in 0 until rows) {
            val cy = top + pad + rowH * row + ts * 0.6f
            if (row >= newFrom) {
                val glow = 0.5f + 0.5f * sin(t * 3f)
                GfxKit.rect.set(left + pad * 0.4f, cy - rowH * 0.5f, left + bw - pad * 0.4f, cy + rowH * 0.5f)
                GfxKit.fill.color = GfxKit.withAlpha(GfxKit.TEAL, 0.1f + 0.14f * glow)
                c.drawRoundRect(GfxKit.rect, ts * 0.3f, ts * 0.3f, GfxKit.fill)
            }
            when (row) {
                0 -> {
                    monitor(c, ix, cy, ts * 0.85f, GfxKit.GREEN)
                    tp.color = GfxKit.GREEN
                    c.drawText(FPS[i], vx, cy + ts * 0.36f, tp)
                }
                1 -> {
                    clock(c, ix, cy, ts * 0.42f, GfxKit.TEAL, t)
                    tp.color = GfxKit.INK
                    c.drawText(MS[i], vx, cy + ts * 0.36f, tp)
                }
                2 -> {
                    GfxIcons.chip(c, ix, cy, ts * 0.62f, GfxKit.AMBER, gpu = false)
                    tp.color = GfxKit.INK
                    c.drawText(CPU[i], vx, cy + ts * 0.36f, tp)
                    GfxIcons.meter(c, vx + ts * 2.2f, cy - ts * 0.12f, bw - (vx - left) - ts * 2.2f - pad, ts * 0.24f, 0.42f + 0.05f * sin(t * 2f), GfxKit.AMBER)
                }
                3 -> {
                    GfxIcons.chip(c, ix, cy, ts * 0.52f, GfxKit.BLUE, gpu = true, spin = t * 6f)
                    tp.color = GfxKit.INK
                    c.drawText(GPU[i], vx, cy + ts * 0.36f, tp)
                    GfxIcons.meter(c, vx + ts * 2.2f, cy - ts * 0.12f, bw - (vx - left) - ts * 2.2f - pad, ts * 0.24f, 0.33f + 0.05f * sin(t * 1.7f + 1f), GfxKit.BLUE)
                }
                else -> graph(c, left + pad, cy - rowH * 0.42f, bw - pad * 2f, rowH * 0.8f, t)
            }
        }
    }

    /** A scrolling frame-time graph with one taller spike. */
    private fun graph(c: Canvas, x: Float, y: Float, w: Float, h: Float, t: Float) {
        val n = 26
        val bw = w / n
        val shift = floor(t * 12f).toInt()
        for (k in 0 until n) {
            val seed = k + shift
            val spike = seed % 17 == 0
            val v = if (spike) 0.95f else 0.3f + 0.25f * GfxKit.hash(seed)
            GfxKit.fill.color = if (spike) GfxKit.AMBER else GfxKit.withAlpha(GfxKit.GREEN, 0.85f)
            c.drawRect(x + k * bw + bw * 0.15f, y + h * (1f - v), x + (k + 1) * bw - bw * 0.15f, y + h, GfxKit.fill)
        }
    }

    fun monitor(c: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
        val st = GfxKit.stroke
        st.color = color
        st.strokeWidth = s * 0.12f
        GfxKit.rect.set(cx - s * 0.5f, cy - s * 0.38f, cx + s * 0.5f, cy + s * 0.22f)
        c.drawRoundRect(GfxKit.rect, s * 0.1f, s * 0.1f, st)
        c.drawLine(cx, cy + s * 0.24f, cx, cy + s * 0.4f, st)
        c.drawLine(cx - s * 0.24f, cy + s * 0.42f, cx + s * 0.24f, cy + s * 0.42f, st)
    }

    fun clock(c: Canvas, cx: Float, cy: Float, r: Float, color: Int, t: Float) {
        val st = GfxKit.stroke
        st.color = color
        st.strokeWidth = r * 0.24f
        c.drawCircle(cx, cy, r, st)
        c.drawLine(cx, cy, cx, cy - r * 0.6f, st)
        val a = t * 3f
        c.drawLine(cx, cy, cx + sin(a) * r * 0.55f, cy - cos(a) * r * 0.55f, st)
    }
}
