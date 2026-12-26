// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RadialGradient
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Shader
import kotlin.math.PI
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/** How far-away floor texture is filtered, the part of the scene texture-filtering settings change. */
internal enum class FloorBlur { None, Anisotropic, Bilinear, Trilinear }

/** Which miniature game the previews show; the user picks it under the preview. */
enum class SceneStyle(val key: String) {
    Race("race"), Shooter("shooter"), Rpg("rpg");

    companion object {
        fun fromKey(key: String?): SceneStyle = entries.firstOrNull { it.key == key } ?: Race
    }
}

internal data class SceneOptions(
    val antiAlias: Boolean = true,
    val floor: FloorBlur = FloorBlur.None,
    /** Sideways camera travel in pixels; moves the skyline with parallax. */
    val pan: Float = 0f,
    /** How quickly the car weaves from side to side. */
    val carSpeed: Float = 0.9f
)

/**
 * A small dusk racing scene drawn in code: sky, sun, mountains, a skyline with lit windows, a checker
 * floor in true perspective that rolls towards the viewer, a car seen from behind and a speedometer.
 * It has round shapes (aspect), diagonals (aliasing), far texture (filtering) and motion (frame pacing).
 */
internal class MiniScene {
    var style: SceneStyle = SceneStyle.Race
    internal val fill = Paint()
    internal val path = Path()
    internal val rect = RectF()
    private var skyShader: Shader? = null
    private var sunShader: Shader? = null
    private var glowShader: Shader? = null
    private var vignetteShader: Shader? = null
    private var shaderKey = 0L

    /**
     * When a preview moves the camera (a canvas transform around the whole scene), the player's car or
     * hero, the weapon and the HUD belong to the screen, not the world: they are drawn through this
     * inverse transform so they stay put and never slide off the edge.
     */
    internal val screenFixed = android.graphics.Matrix()
    internal var screenFixedActive = false

    internal inline fun screenSpace(c: Canvas, block: () -> Unit) {
        if (screenFixedActive) {
            c.save()
            c.concat(screenFixed)
            block()
            c.restore()
        } else {
            block()
        }
    }

    fun draw(c: Canvas, w: Float, h: Float, t: Float, o: SceneOptions) {
        fill.isAntiAlias = o.antiAlias
        fill.style = Paint.Style.FILL
        val horizon = h * 0.56f
        ensureShaders(w, h, horizon)
        when (style) {
            SceneStyle.Shooter -> drawShooter(c, w, h, t, o)
            SceneStyle.Rpg -> drawRpg(c, w, h, t, o)
            SceneStyle.Race -> drawRace(c, w, h, t, o, horizon)
        }
        fill.shader = vignetteShader
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = null
    }

    private fun drawRace(c: Canvas, w: Float, h: Float, t: Float, o: SceneOptions, horizon: Float) {

        fill.shader = skyShader
        c.drawRect(0f, 0f, w, horizon + 1f, fill)
        fill.shader = null
        drawStars(c, w, h, horizon, t, o.pan)

        val sunX = w * 0.7f - (o.pan * 0.05f) % (w * 1.4f)
        c.save()
        c.translate(sunX - w * 0.7f, 0f)
        fill.shader = glowShader
        c.drawCircle(w * 0.7f, horizon - h * 0.14f, h * 0.34f, fill)
        fill.shader = sunShader
        c.drawCircle(w * 0.7f, horizon - h * 0.14f, h * 0.105f, fill)
        c.restore()
        fill.shader = null

        drawMountains(c, w, h, horizon, o.pan)
        drawSkyline(c, w, h, horizon, o.pan, t)
        drawFloor(c, w, h, horizon, t, o.floor)
        screenSpace(c) {
            drawCar(c, w, h, t, o.carSpeed)
            drawSpeedometer(c, w, h, t)
        }
    }

    internal fun drawStars(c: Canvas, w: Float, h: Float, horizon: Float, t: Float, pan: Float) {
        for (i in 0 until 28) {
            // Fixed pseudo-random positions; each star twinkles at its own pace.
            val fx = frac(sin(i * 12.9898f) * 43758.547f)
            val fy = frac(sin(i * 78.233f) * 12543.21f)
            val x = ((fx * w * 1.3f - pan * 0.03f) % (w * 1.3f) + w * 1.3f) % (w * 1.3f) - w * 0.15f
            val y = fy * horizon * 0.62f
            val twinkle = 0.45f + 0.55f * (0.5f + 0.5f * sin(t * (1.3f + fx * 2.2f) + i))
            fill.color = ((twinkle * 210).toInt() shl 24) or 0xFFF4E9
            c.drawCircle(x, y, h * (0.0035f + 0.004f * fy), fill)
        }
    }

    fun drawMountains(c: Canvas, w: Float, h: Float, horizon: Float, pan: Float) {
        ridge(c, w, h, horizon, pan * 0.18f, 0.12f, 0.065f, 7.0f, 0xFF34475F.toInt())
        ridge(c, w, h, horizon, pan * 0.32f, 0.055f, 0.035f, 11.0f, 0xFF223247.toInt())
    }

    internal fun ridge(c: Canvas, w: Float, h: Float, horizon: Float, shift: Float, base: Float, amp: Float, freq: Float, color: Int) {
        path.reset()
        path.moveTo(0f, horizon + 1f)
        val steps = 40
        for (i in 0..steps) {
            val x = w * i / steps
            val p = (x + shift) / max(w, 1f)
            val y = horizon - h * (base + amp * sin(p * freq + 1.3f) + amp * 0.55f * sin(p * freq * 2.3f + 0.4f))
            path.lineTo(x, y)
        }
        path.lineTo(w, horizon + 1f)
        path.close()
        fill.color = color
        c.drawPath(path, fill)
    }

    private fun drawSkyline(c: Canvas, w: Float, h: Float, horizon: Float, pan: Float, t: Float) {
        val span = w * 1.5f
        // (x start, width, height, roof slope) in screen-width / height fractions.
        val towers = floatArrayOf(
            0.02f, 0.09f, 0.30f, 0.06f,
            0.12f, 0.07f, 0.22f, -0.05f,
            0.80f, 0.10f, 0.27f, -0.07f,
            0.91f, 0.07f, 0.19f, 0.04f
        )
        var i = 0
        while (i < towers.size) {
            val raw = towers[i] * w - pan * 0.55f
            val x0 = (((raw + w * 0.25f) % span) + span) % span - w * 0.25f
            val tw = towers[i + 1] * w
            val top = horizon - towers[i + 2] * h
            val slope = towers[i + 3] * h
            path.reset()
            path.moveTo(x0, horizon + 1f)
            path.lineTo(x0, top + max(0f, slope))
            path.lineTo(x0 + tw, top + max(0f, -slope))
            path.lineTo(x0 + tw, horizon + 1f)
            path.close()
            fill.color = 0xFF19222F.toInt()
            c.drawPath(path, fill)
            // Lit windows: a few blink slowly.
            val cols = 3
            val rows = ((towers[i + 2] * h) / (h * 0.05f)).toInt().coerceAtMost(6)
            for (r in 1 until rows) for (k in 0 until cols) {
                val on = sin(r * 3.1f + k * 1.7f + i + floor(t * 0.7f) * 0.9f) > -0.2f
                if (!on) continue
                val wx = x0 + tw * (0.18f + k * 0.28f)
                val wy = horizon - r * h * 0.045f
                fill.color = 0xFFF2C86B.toInt()
                c.drawRect(wx, wy - h * 0.018f, wx + tw * 0.13f, wy, fill)
            }
            i += 4
        }
    }

    private fun drawFloor(c: Canvas, w: Float, h: Float, horizon: Float, t: Float, blur: FloorBlur) {
        val s = t * 2.2f
        val base = floor(s).toInt()
        val fs = s - base
        val k = w * 0.085f
        val cx = w / 2f
        val depthY = { d: Float -> horizon + (h - horizon) * (0.9f / d) }
        // Ground beyond the drawn rows: far, hazy grass.
        fill.color = mix(GRASS_AVERAGE, HAZE, 0.75f)
        c.drawRect(0f, horizon, w, h, fill)
        val halfWidthTiles = (w / 2f) / k
        for (r in 17 downTo 0) {
            val d1 = max(r + 1f - fs, 0.55f)
            val d2 = r + 2f - fs
            if (d2 <= 0.55f) continue
            val yNear = depthY(d1)
            val yFar = depthY(d2)
            val mid = (d1 + d2) / 2f
            val blurAmount = blurFor(blur, mid)
            val fog = smooth(5f, 18f, mid) * 0.8f
            val zi = r + base
            fun paint(color: Int, average: Int) {
                fill.color = mix(mix(color, average, blurAmount), HAZE, fog)
            }
            // Grass either side, mown in soft stripes that run across the view. Only the rows alternate,
            // and gently, so the stripes read as a lawn rather than a flickering checkerboard.
            val reach = (halfWidthTiles * d2 + 2f).coerceIn(6f, 60f)
            val stripe = if ((zi shr 1) and 1 == 0) GRASS_LIGHT else GRASS_DARK
            fill.color = mix(mix(stripe, GRASS_AVERAGE, max(blurAmount, smooth(4f, 10f, mid))), HAZE, fog)
            quad(c, cx, k, -reach, -ROAD_EDGE - SHOULDER, d1, d2, yNear, yFar)
            quad(c, cx, k, ROAD_EDGE + SHOULDER, reach, d1, d2, yNear, yFar)
            // Gravel shoulders.
            paint(if (zi and 1 == 0) GRAVEL else GRAVEL_2, GRAVEL)
            quad(c, cx, k, -ROAD_EDGE - SHOULDER, -ROAD_EDGE, d1, d2, yNear, yFar)
            quad(c, cx, k, ROAD_EDGE, ROAD_EDGE + SHOULDER, d1, d2, yNear, yFar)
            // Two lanes of asphalt.
            paint(if (zi and 1 == 0) ASPHALT else ASPHALT_2, ASPHALT)
            quad(c, cx, k, -ROAD_EDGE, ROAD_EDGE, d1, d2, yNear, yFar)
            // Solid edge lines and the dashed line between the lanes.
            paint(LINE, LINE)
            quad(c, cx, k, -ROAD_EDGE + 0.12f, -ROAD_EDGE + 0.26f, d1, d2, yNear, yFar)
            quad(c, cx, k, ROAD_EDGE - 0.26f, ROAD_EDGE - 0.12f, d1, d2, yNear, yFar)
            paint(if (zi and 1 == 0) LINE else ASPHALT, DASH_AVERAGE)
            quad(c, cx, k, -0.08f, 0.08f, d1, d2, yNear, yFar)
            // Street lamps every fourth row, on both sides.
            if (zi % 4 == 0 && d1 > 1.6f) {
                for (side in intArrayOf(-1, 1)) drawLamp(c, cx, k, side, d1, yNear, fog)
            }
        }
    }

    private fun drawLamp(c: Canvas, cx: Float, k: Float, side: Int, d: Float, ground: Float, fog: Float) {
        val x = cx + side * (ROAD_EDGE + SHOULDER + 0.5f) * k / d
        val height = 3.4f * k / d
        val reachIn = 1.1f * k / d
        val pole = max(1f, 0.09f * k / d)
        fill.color = mix(0xFF2A2F38.toInt(), HAZE, fog)
        c.drawRect(x - pole / 2f, ground - height, x + pole / 2f, ground, fill)
        c.drawRect(x - side * reachIn, ground - height - pole, x, ground - height + pole * 0.4f, fill)
        val lx = x - side * reachIn
        fill.color = (((1f - fog) * 0x55).toInt() shl 24) or 0xFFD28A
        c.drawCircle(lx, ground - height + pole * 1.2f, pole * 4.5f, fill)
        fill.color = mix(0xFFFFF0C8.toInt(), HAZE, fog * 0.6f)
        c.drawCircle(lx, ground - height + pole * 1.0f, pole * 1.3f, fill)
    }

    internal fun quad(c: Canvas, cx: Float, k: Float, x0: Float, x1: Float, d1: Float, d2: Float, yNear: Float, yFar: Float) {
        path.reset()
        path.moveTo(cx + x0 * k / d1, yNear)
        path.lineTo(cx + x1 * k / d1, yNear)
        path.lineTo(cx + x1 * k / d2, yFar)
        path.lineTo(cx + x0 * k / d2, yFar)
        path.close()
        c.drawPath(path, fill)
    }

    /**
     * A silver street-racing coupe seen from behind: wide hips, a tall rear wing, quad exhausts and blue
     * livery swooshes. It changes lanes and leans into each move.
     */
    private fun drawCar(c: Canvas, w: Float, h: Float, t: Float, speed: Float) {
        val phase = sin(t * speed)
        val cx = w * 0.5f + phase * w * 0.12f
        val b = h * 0.93f
        val bw = h * 0.44f
        fun X(f: Float) = cx + f * bw
        fun Y(f: Float) = b - f * h

        // Shadow on the road.
        fill.color = 0x73000000
        rect.set(X(-0.6f), Y(0.02f), X(0.6f), Y(-0.03f))
        c.drawOval(rect, fill)

        c.save()
        c.rotate(-kotlin.math.cos(t * speed) * 2.2f, cx, b)

        // Tyres peeking out under the hips.
        fill.color = 0xFF0C0E12.toInt()
        rect.set(X(-0.52f), Y(0.085f), X(-0.30f), Y(0f))
        c.drawRoundRect(rect, h * 0.014f, h * 0.014f, fill)
        rect.set(X(0.30f), Y(0.085f), X(0.52f), Y(0f))
        c.drawRoundRect(rect, h * 0.014f, h * 0.014f, fill)

        // Body: wide rear haunches tapering to the deck lid.
        path.reset()
        path.moveTo(X(-0.50f), Y(0.025f))
        path.lineTo(X(-0.55f), Y(0.085f))
        path.quadTo(X(-0.56f), Y(0.135f), X(-0.47f), Y(0.165f))
        path.lineTo(X(0.47f), Y(0.165f))
        path.quadTo(X(0.56f), Y(0.135f), X(0.55f), Y(0.085f))
        path.lineTo(X(0.50f), Y(0.025f))
        path.close()
        fill.shader = LinearGradient(0f, Y(0.17f), 0f, Y(0.02f),
            intArrayOf(0xFFE9EDF2.toInt(), 0xFFB9C0CA.toInt(), 0xFF7E8691.toInt()), floatArrayOf(0f, 0.45f, 1f), Shader.TileMode.CLAMP)
        c.drawPath(path, fill)
        fill.shader = null

        // Blue livery swooshes, clipped to the body.
        c.save()
        c.clipPath(path)
        fill.color = 0xFF1F4FD1.toInt()
        val sw = Path()
        sw.moveTo(X(-0.62f), Y(0.06f)); sw.lineTo(X(-0.10f), Y(0.17f)); sw.lineTo(X(0.06f), Y(0.17f)); sw.lineTo(X(-0.50f), Y(0.02f)); sw.close()
        c.drawPath(sw, fill)
        sw.reset()
        sw.moveTo(X(0.62f), Y(0.06f)); sw.lineTo(X(0.10f), Y(0.17f)); sw.lineTo(X(-0.06f), Y(0.17f)); sw.lineTo(X(0.50f), Y(0.02f)); sw.close()
        c.drawPath(sw, fill)
        fill.color = 0xFF7FB2FF.toInt()
        rect.set(X(-0.56f), Y(0.098f), X(0.56f), Y(0.090f))
        c.drawRect(rect, fill)
        c.restore()

        // Deck-lid shut line.
        fill.color = 0x55000000
        rect.set(X(-0.28f), Y(0.154f), X(0.28f), Y(0.150f))
        c.drawRect(rect, fill)

        // Cabin and dark rear glass with a streak of reflection.
        path.reset()
        path.moveTo(X(-0.38f), Y(0.165f)); path.lineTo(X(-0.26f), Y(0.245f))
        path.lineTo(X(0.26f), Y(0.245f)); path.lineTo(X(0.38f), Y(0.165f)); path.close()
        fill.color = 0xFFA9B1BC.toInt()
        c.drawPath(path, fill)
        path.reset()
        path.moveTo(X(-0.32f), Y(0.170f)); path.lineTo(X(-0.23f), Y(0.236f))
        path.lineTo(X(0.23f), Y(0.236f)); path.lineTo(X(0.32f), Y(0.170f)); path.close()
        fill.color = 0xFF141B26.toInt()
        c.drawPath(path, fill)
        fill.color = 0x30FFFFFF
        path.reset()
        path.moveTo(X(-0.12f), Y(0.236f)); path.lineTo(X(-0.02f), Y(0.236f))
        path.lineTo(X(-0.16f), Y(0.170f)); path.lineTo(X(-0.26f), Y(0.170f)); path.close()
        c.drawPath(path, fill)

        // Tail lights: thin red bars that hook down at the corners, with a glow.
        fill.color = 0x45FF3B30
        rect.set(X(-0.54f), Y(0.150f), X(-0.18f), Y(0.105f)); c.drawRoundRect(rect, h * 0.02f, h * 0.02f, fill)
        rect.set(X(0.18f), Y(0.150f), X(0.54f), Y(0.105f)); c.drawRoundRect(rect, h * 0.02f, h * 0.02f, fill)
        fill.color = 0xFFFF3B30.toInt()
        rect.set(X(-0.49f), Y(0.138f), X(-0.22f), Y(0.124f)); c.drawRect(rect, fill)
        rect.set(X(-0.49f), Y(0.138f), X(-0.45f), Y(0.110f)); c.drawRect(rect, fill)
        rect.set(X(0.22f), Y(0.138f), X(0.49f), Y(0.124f)); c.drawRect(rect, fill)
        rect.set(X(0.45f), Y(0.138f), X(0.49f), Y(0.110f)); c.drawRect(rect, fill)

        // Blank plate, diffuser and four exhaust tips.
        fill.color = 0xFFF1EEE6.toInt()
        rect.set(X(-0.10f), Y(0.082f), X(0.10f), Y(0.058f)); c.drawRect(rect, fill)
        fill.color = 0xFF1A1D22.toInt()
        rect.set(X(-0.42f), Y(0.045f), X(0.42f), Y(0.018f)); c.drawRoundRect(rect, h * 0.008f, h * 0.008f, fill)
        for (f in floatArrayOf(-0.30f, -0.21f, 0.21f, 0.30f)) {
            fill.color = 0xFF9AA3AE.toInt(); c.drawCircle(X(f), Y(0.032f), h * 0.0135f, fill)
            fill.color = 0xFF050608.toInt(); c.drawCircle(X(f), Y(0.032f), h * 0.008f, fill)
        }

        // Tall rear wing on two uprights.
        fill.color = 0xFF1A1D22.toInt()
        rect.set(X(-0.25f), Y(0.215f), X(-0.21f), Y(0.160f)); c.drawRect(rect, fill)
        rect.set(X(0.21f), Y(0.215f), X(0.25f), Y(0.160f)); c.drawRect(rect, fill)
        rect.set(X(-0.53f), Y(0.232f), X(0.53f), Y(0.210f)); c.drawRoundRect(rect, h * 0.005f, h * 0.005f, fill)
        fill.color = 0xFFCDD3DB.toInt()
        rect.set(X(-0.53f), Y(0.232f), X(0.53f), Y(0.227f)); c.drawRect(rect, fill)
        fill.color = 0xFF1F4FD1.toInt()
        rect.set(X(-0.555f), Y(0.245f), X(-0.53f), Y(0.200f)); c.drawRect(rect, fill)
        rect.set(X(0.53f), Y(0.245f), X(0.555f), Y(0.200f)); c.drawRect(rect, fill)

        c.restore()
    }

    private fun drawSpeedometer(c: Canvas, w: Float, h: Float, t: Float) {
        val r = h * 0.13f
        val cx = w * 0.10f + r * 0.4f
        val cy = h * 0.86f
        fill.color = 0x99101822.toInt()
        c.drawCircle(cx, cy, r, fill)
        fill.style = Paint.Style.STROKE
        fill.strokeWidth = h * 0.012f
        fill.color = 0xFF5FD0C5.toInt()
        rect.set(cx - r * 0.78f, cy - r * 0.78f, cx + r * 0.78f, cy + r * 0.78f)
        c.drawArc(rect, 150f, 240f, false, fill)
        // The needle sweeps with the scene clock, so pacing changes are visible here too.
        val angle = (150f + 240f * (0.5f + 0.45f * sin(t * 1.6f))) * (PI.toFloat() / 180f)
        fill.color = 0xFFFF7A59.toInt()
        fill.strokeWidth = h * 0.016f
        c.drawLine(cx, cy, cx + r * 0.68f * kotlin.math.cos(angle), cy + r * 0.68f * sin(angle), fill)
        fill.style = Paint.Style.FILL
        fill.color = 0xFFE9E4D8.toInt()
        c.drawCircle(cx, cy, h * 0.018f, fill)
    }

    /** A brick wall with a hazard sign seen up close: a tiny texture magnified across the panel. */
    fun drawTextureCloseup(c: Canvas, w: Float, h: Float, t: Float, filtered: Boolean) {
        val tex = texture ?: buildTexture().also { texture = it }
        val zoom = 1.18f + 0.1f * sin(t * 0.45f)
        val dw = w * zoom
        val dh = dw * tex.height / tex.width
        val ox = (w - dw) / 2f + sin(t * 0.3f) * w * 0.05f
        val oy = (h - dh) / 2f + sin(t * 0.37f) * h * 0.05f
        texRect.set(ox, oy, ox + dw, oy + dh)
        texPaint.isFilterBitmap = filtered
        c.drawColor(0xFF000000.toInt())
        c.drawBitmap(tex, null, texRect, texPaint)
    }

    private var texture: Bitmap? = null
    private val texPaint = Paint()
    private val texRect = RectF()

    private fun buildTexture(): Bitmap {
        val tw = 40
        val th = 24
        val px = IntArray(tw * th)
        for (y in 0 until th) for (x in 0 until tw) {
            val row = y / 4
            val shift = if (row % 2 == 0) 0 else 4
            val mortar = y % 4 == 3 || (x + shift) % 8 == 7
            val tone = ((x + shift) / 8 * 7 + row * 13) % 3
            px[y * tw + x] = when {
                mortar -> 0xFF5C5650.toInt()
                tone == 0 -> 0xFF9A4B3A.toInt()
                tone == 1 -> 0xFF8A4233.toInt()
                else -> 0xFFA8553F.toInt()
            }
        }
        // A hazard sign: yellow plate with diagonal black stripes and a round lamp.
        for (y in 6..17) for (x in 12..27) {
            val stripe = ((x + y) / 3) % 2 == 0
            px[y * tw + x] = if (y == 6 || y == 17 || x == 12 || x == 27) 0xFF1E1E1E.toInt()
            else if (stripe) 0xFFF2C230.toInt() else 0xFF1E1E1E.toInt()
        }
        for (y in 0 until th) for (x in 0 until tw) {
            val dx = x - 33
            val dy = y - 6
            if (dx * dx + dy * dy <= 9) px[y * tw + x] = if (dx * dx + dy * dy <= 2) 0xFFFFF1B8.toInt() else 0xFF3FB6A8.toInt()
        }
        return Bitmap.createBitmap(px, tw, th, Bitmap.Config.ARGB_8888)
    }

    /** The dusk sky at a low colour depth: hard bands, or the same few colours spread by a dither pattern. */
    fun drawSkyCloseup(c: Canvas, w: Float, h: Float, t: Float, dithered: Boolean) {
        val bw = max(8, (w / 5f).toInt())
        val bh = max(8, (h / 5f).toInt())
        val key = (bw.toLong() shl 20) or (bh.toLong() shl 1) or (if (dithered) 1L else 0L)
        val bmp = if (skyKey[if (dithered) 1 else 0] == key) skyBitmaps[if (dithered) 1 else 0]!! else {
            buildSky(bw, bh, dithered).also {
                skyBitmaps[if (dithered) 1 else 0] = it
                skyKey[if (dithered) 1 else 0] = key
            }
        }
        skySrc.set(0, 0, bmp.width, bmp.height)
        texRect.set(0f, 0f, w, h)
        texPaint.isFilterBitmap = false
        c.drawBitmap(bmp, skySrc, texRect, texPaint)
        fill.isAntiAlias = true
        fill.style = Paint.Style.FILL
        drawMountains(c, w, h, h * 0.86f, t * w * 0.05f)
        fill.color = 0xFF19222F.toInt()
        c.drawRect(0f, h * 0.86f, w, h, fill)
    }

    private val skyBitmaps = arrayOfNulls<Bitmap>(2)
    private val skyKey = longArrayOf(-1L, -1L)
    private val skySrc = Rect()

    private fun buildSky(bw: Int, bh: Int, dithered: Boolean): Bitmap {
        val px = IntArray(bw * bh)
        val levels = 6f
        for (y in 0 until bh) {
            val v = y / (bh - 1f)
            for (x in 0 until bw) {
                val threshold = if (dithered) (BAYER[(y and 3) * 4 + (x and 3)] + 0.5f) / 16f else 0.5f
                val q = (floor(v * levels + threshold - 0.5f + 0.5f) / levels).coerceIn(0f, 1f)
                px[y * bw + x] = mix3(SKY_TOP, SKY_MID, SKY_LOW, q)
            }
        }
        return Bitmap.createBitmap(px, bw, bh, Bitmap.Config.ARGB_8888)
    }

    /** How much a floor row at depth [mid] is washed out towards its average colour. */
    internal fun blurFor(blur: FloorBlur, mid: Float): Float = when (blur) {
        FloorBlur.None -> 0f
        FloorBlur.Anisotropic -> smooth(2.0f, 5.0f, mid) * 0.96f
        FloorBlur.Bilinear -> when {
            mid < 3f -> 0f
            mid < 6f -> 0.5f
            else -> 0.92f
        }
        FloorBlur.Trilinear -> smooth(2.0f, 9.0f, mid) * 0.92f
    }

    private fun ensureShaders(w: Float, h: Float, horizon: Float) {
        val key = (w.toLong() shl 32) or h.toLong()
        if (key == shaderKey && skyShader != null) return
        shaderKey = key
        skyShader = LinearGradient(
            0f, 0f, 0f, horizon,
            intArrayOf(SKY_TOP, SKY_MID, SKY_LOW), floatArrayOf(0f, 0.58f, 1f), Shader.TileMode.CLAMP
        )
        sunShader = RadialGradient(
            w * 0.7f, horizon - h * 0.14f, h * 0.105f,
            intArrayOf(0xFFFFF0B5.toInt(), 0xFFFFC266.toInt(), 0xFFF08A4B.toInt()), floatArrayOf(0f, 0.6f, 1f),
            Shader.TileMode.CLAMP
        )
        glowShader = RadialGradient(
            w * 0.7f, horizon - h * 0.14f, h * 0.34f,
            intArrayOf(0x66FFB45E, 0x22F08A4B, 0x00F08A4B), floatArrayOf(0f, 0.45f, 1f), Shader.TileMode.CLAMP
        )
        vignetteShader = RadialGradient(
            w / 2f, h * 0.55f, max(w, h) * 0.75f,
            intArrayOf(0x00000000, 0x00000000, 0x73000000), floatArrayOf(0f, 0.6f, 1f), Shader.TileMode.CLAMP
        )
    }

    internal companion object {
        const val ROAD_EDGE = 3.0f
        const val SHOULDER = 0.7f
        const val GRASS_LIGHT = 0xFF4E7B39.toInt()
        const val GRASS_DARK = 0xFF436E32.toInt()
        val GRASS_AVERAGE = mix(GRASS_LIGHT, GRASS_DARK, 0.5f)
        const val GRAVEL = 0xFF8E8676.toInt()
        const val GRAVEL_2 = 0xFF7F7869.toInt()
        val DASH_AVERAGE = mix(0xFFF4EFE3.toInt(), 0xFF3A3F48.toInt(), 0.5f)
        const val LIGHT = 0xFFCBBF9F.toInt()
        const val DARK = 0xFF2E3440.toInt()
        val AVERAGE = mix(LIGHT, DARK, 0.5f)
        const val HAZE = 0xFFB58C72.toInt()
        const val ASPHALT = 0xFF3A3F48.toInt()
        const val ASPHALT_2 = 0xFF353A42.toInt()
        const val KERB_RED = 0xFFD8433A.toInt()
        const val KERB_WHITE = 0xFFEDE7DA.toInt()
        val KERB_AVERAGE = mix(KERB_RED, KERB_WHITE, 0.5f)
        const val LINE = 0xFFF4EFE3.toInt()
        const val SKY_TOP = 0xFF0D1B2A.toInt()
        const val SKY_MID = 0xFF3A4E6B.toInt()
        const val SKY_LOW = 0xFFF2A65A.toInt()
        val BAYER = floatArrayOf(0f, 8f, 2f, 10f, 12f, 4f, 14f, 6f, 3f, 11f, 1f, 9f, 15f, 7f, 13f, 5f)

        fun frac(v: Float) = v - floor(v)

        fun smooth(a: Float, b: Float, x: Float): Float {
            val k = ((x - a) / (b - a)).coerceIn(0f, 1f)
            return k * k * (3f - 2f * k)
        }

        fun mix(a: Int, b: Int, f: Float): Int {
            val k = f.coerceIn(0f, 1f)
            fun ch(s: Int) = (((a shr s) and 0xFF) * (1f - k) + ((b shr s) and 0xFF) * k).toInt()
            return (0xFF shl 24) or (ch(16) shl 16) or (ch(8) shl 8) or ch(0)
        }

        fun mix3(a: Int, b: Int, c: Int, f: Float): Int =
            if (f < 0.58f) mix(a, b, f / 0.58f) else mix(b, c, min(1f, (f - 0.58f) / 0.42f))
    }
}
