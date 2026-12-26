// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Shader
import com.sbro.emucorev.ui.common.helppreview.MiniScene.Companion.frac
import com.sbro.emucorev.ui.common.helppreview.MiniScene.Companion.mix
import com.sbro.emucorev.ui.common.helppreview.MiniScene.Companion.smooth
import kotlin.math.abs
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.sin

private const val PATH_EDGE = 1.3f
private const val DIRT = 0.4f
private const val COBBLE_A = 0xFFB9A98B.toInt()
private const val COBBLE_B = 0xFF9D8F75.toInt()
private const val DIRT_COLOR = 0xFF8C7457.toInt()
private const val MEADOW_A = 0xFF6C9A47.toInt()
private const val MEADOW_B = 0xFF638F41.toInt()
private const val RPG_HAZE = 0xFFCAD5C2.toInt()
private const val STEEL = 0xFFC3CAD3.toInt()

/**
 * A third-person fantasy scene at golden hour: drifting clouds, a castle on a hill, a cobbled path
 * through mown meadows lined with trees, and a hero walking away from the camera, with a small HUD.
 */
internal fun MiniScene.drawRpg(c: Canvas, w: Float, h: Float, t: Float, o: SceneOptions) {
    val horizon = h * 0.55f
    fill.shader = LinearGradient(
        0f, 0f, 0f, horizon,
        intArrayOf(0xFF3D6FA8.toInt(), 0xFF9CC3E3.toInt(), 0xFFF5DAA8.toInt()), floatArrayOf(0f, 0.6f, 1f),
        Shader.TileMode.CLAMP
    )
    c.drawRect(0f, 0f, w, horizon + 1f, fill)
    fill.shader = null

    // Low sun with a soft halo.
    val sx = w * 0.2f
    val sy = horizon - h * 0.2f
    fill.color = 0x40FFF3C8
    c.drawCircle(sx, sy, h * 0.2f, fill)
    fill.color = 0x80FFF3C8.toInt()
    c.drawCircle(sx, sy, h * 0.11f, fill)
    fill.color = 0xFFFFF8E2.toInt()
    c.drawCircle(sx, sy, h * 0.07f, fill)

    drawClouds(c, w, h, t + o.pan * 0.002f)
    ridge(c, w, h, horizon, o.pan * 0.15f, 0.13f, 0.06f, 6.0f, 0xFF7F98B4.toInt())
    drawCastle(c, w, h, horizon, t)
    ridge(c, w, h, horizon, o.pan * 0.3f + w * 0.4f, 0.045f, 0.025f, 9.0f, 0xFF5E8452.toInt())
    drawMeadow(c, w, h, horizon, t, o)
    drawMotes(c, w, h, t)
    screenSpace(c) {
        drawHero(c, w, h, t)
        drawRpgHud(c, w, h, t)
    }
}

private fun MiniScene.drawClouds(c: Canvas, w: Float, h: Float, t: Float) {
    val span = w * 1.4f
    for (i in 0 until 4) {
        val x = ((w * (0.15f + i * 0.37f) + t * w * 0.02f * (1f + i * 0.3f)) % span) - w * 0.2f
        val y = h * (0.1f + 0.07f * ((i * 7) % 3))
        val s = h * (0.05f + 0.012f * (i % 2))
        fill.color = 0xD9FFFFFF.toInt()
        rect.set(x - s * 2.2f, y - s * 0.55f, x + s * 2.2f, y + s * 0.55f)
        c.drawOval(rect, fill)
        c.drawCircle(x - s * 0.7f, y - s * 0.35f, s * 0.8f, fill)
        c.drawCircle(x + s * 0.55f, y - s * 0.5f, s, fill)
    }
}

private fun MiniScene.drawCastle(c: Canvas, w: Float, h: Float, horizon: Float, t: Float) {
    val cx = w * 0.76f
    // The hill it stands on.
    fill.color = 0xFF6B9150.toInt()
    rect.set(cx - w * 0.2f, horizon - h * 0.1f, cx + w * 0.2f, horizon + h * 0.08f)
    c.drawOval(rect, fill)
    val ground = horizon - h * 0.085f
    val wall = 0xFF56627A.toInt()
    val roof = 0xFFB5523B.toInt()
    fill.color = wall
    c.drawRect(cx - w * 0.075f, ground - h * 0.085f, cx + w * 0.075f, ground + h * 0.01f, fill)
    // Battlements.
    var bx = cx - w * 0.075f
    while (bx < cx + w * 0.075f) {
        c.drawRect(bx, ground - h * 0.1f, bx + w * 0.009f, ground - h * 0.085f, fill)
        bx += w * 0.018f
    }
    for ((tx, th, tw) in listOf(Triple(-0.085f, 0.17f, 0.03f), Triple(0.085f, 0.15f, 0.03f), Triple(0f, 0.22f, 0.036f))) {
        val x0 = cx + w * tx
        fill.color = wall
        c.drawRect(x0 - w * tw / 2f, ground - h * th, x0 + w * tw / 2f, ground + h * 0.01f, fill)
        path.reset()
        path.moveTo(x0 - w * tw * 0.65f, ground - h * th)
        path.lineTo(x0, ground - h * (th + 0.075f))
        path.lineTo(x0 + w * tw * 0.65f, ground - h * th)
        path.close()
        fill.color = roof
        c.drawPath(path, fill)
        // A flag waving on the tallest tower.
        if (tx == 0f) {
            val top = ground - h * (th + 0.075f)
            fill.color = 0xFF3A3F48.toInt()
            c.drawRect(x0 - h * 0.003f, top - h * 0.06f, x0 + h * 0.003f, top, fill)
            path.reset()
            path.moveTo(x0, top - h * 0.06f)
            val wave = sin(t * 5f) * h * 0.008f
            path.quadTo(x0 + w * 0.02f, top - h * 0.055f + wave, x0 + w * 0.04f, top - h * 0.05f)
            path.quadTo(x0 + w * 0.02f, top - h * 0.035f - wave, x0, top - h * 0.035f)
            path.close()
            fill.color = 0xFFE8C547.toInt()
            c.drawPath(path, fill)
        }
        // A lit window.
        fill.color = 0xFFF6D57E.toInt()
        c.drawRect(x0 - w * 0.004f, ground - h * th * 0.6f, x0 + w * 0.004f, ground - h * th * 0.6f + h * 0.02f, fill)
    }
    // Gate.
    fill.color = 0xFF2E3542.toInt()
    rect.set(cx - w * 0.014f, ground - h * 0.045f, cx + w * 0.014f, ground + h * 0.01f + h * 0.02f)
    c.drawRoundRect(rect, w * 0.014f, w * 0.014f, fill)
}

private fun MiniScene.drawMeadow(c: Canvas, w: Float, h: Float, horizon: Float, t: Float, o: SceneOptions) {
    val s = t * 1.1f
    val base = floor(s).toInt()
    val fs = s - base
    val k = w * 0.085f
    val cx = w / 2f
    val a = (h - horizon) * 0.9f
    fun floorY(d: Float) = horizon + a / d
    fill.color = mix(mix(MEADOW_A, MEADOW_B, 0.5f), RPG_HAZE, 0.75f)
    c.drawRect(0f, horizon, w, h, fill)
    val halfWidthTiles = (w / 2f) / k
    for (r in 17 downTo 0) {
        val d1 = max(r + 1f - fs, 0.5f)
        val d2 = r + 2f - fs
        if (d2 <= 0.5f) continue
        val mid = (d1 + d2) / 2f
        val blur = blurFor(o.floor, mid)
        val fog = smooth(5f, 18f, mid) * 0.8f
        val zi = r + base
        val yn = floorY(d1)
        val yf = floorY(d2)
        fun paint(color: Int, average: Int, extra: Float = 0f) {
            fill.color = mix(mix(color, average, max(blur, extra)), RPG_HAZE, fog)
        }
        // Meadows in gentle mown bands.
        val reach = (halfWidthTiles * d2 + 2f).coerceIn(6f, 60f)
        paint(if ((zi shr 1) and 1 == 0) MEADOW_A else MEADOW_B, mix(MEADOW_A, MEADOW_B, 0.5f), smooth(4f, 10f, mid))
        quad(c, cx, k, -reach, -PATH_EDGE - DIRT, d1, d2, yn, yf)
        quad(c, cx, k, PATH_EDGE + DIRT, reach, d1, d2, yn, yf)
        // Dirt verges.
        paint(DIRT_COLOR, DIRT_COLOR)
        quad(c, cx, k, -PATH_EDGE - DIRT, -PATH_EDGE, d1, d2, yn, yf)
        quad(c, cx, k, PATH_EDGE, PATH_EDGE + DIRT, d1, d2, yn, yf)
        // Cobbles, offset every other row like laid stone.
        val stone = 0.65f
        val shift = if (zi and 1 == 0) 0f else stone / 2f
        var x = -PATH_EDGE - shift
        var i = 0
        while (x < PATH_EDGE) {
            val x0 = max(x, -PATH_EDGE)
            val x1 = minOf(x + stone, PATH_EDGE)
            paint(if ((i + zi) % 3 == 0) COBBLE_B else COBBLE_A, mix(COBBLE_A, COBBLE_B, 0.4f))
            quad(c, cx, k, x0 + 0.03f, x1 - 0.03f, d1 - 0.02f, d2 - 0.06f, floorY(d1 - 0.02f), floorY(d2 - 0.06f))
            x += stone
            i++
        }
        // Trees every third row on both sides.
        if (zi % 3 == 0) {
            for (side in intArrayOf(-1, 1)) drawTree(c, cx + side * (4.2f + (zi % 2) * 0.8f) * k / d1, yn, k / d1, fog, t + zi)
        }
    }
}

private fun MiniScene.drawTree(c: Canvas, x: Float, ground: Float, unit: Float, fog: Float, seed: Float) {
    fill.color = mix(0xFF5A4030.toInt(), RPG_HAZE, fog)
    c.drawRect(x - unit * 0.15f, ground - unit * 1.6f, x + unit * 0.15f, ground, fill)
    val sway = sin(seed * 1.3f) * unit * 0.06f
    fill.color = mix(0xFF2F5E35.toInt(), RPG_HAZE, fog)
    c.drawCircle(x + sway, ground - unit * 2.2f, unit * 1.0f, fill)
    c.drawCircle(x - unit * 0.6f + sway, ground - unit * 1.7f, unit * 0.7f, fill)
    c.drawCircle(x + unit * 0.6f + sway, ground - unit * 1.75f, unit * 0.72f, fill)
    fill.color = mix(0xFF4A8350.toInt(), RPG_HAZE, fog)
    c.drawCircle(x - unit * 0.25f + sway, ground - unit * 2.45f, unit * 0.45f, fill)
}

private fun MiniScene.drawMotes(c: Canvas, w: Float, h: Float, t: Float) {
    for (i in 0 until 12) {
        val fx = frac(sin(i * 91.7f) * 4373.5f)
        val fy = frac(sin(i * 17.3f) * 9137.1f)
        val x = (fx * w + sin(t * 0.6f + i) * w * 0.03f)
        val y = h * (0.35f + fy * 0.5f) - frac(t * 0.05f + fy) * h * 0.2f
        val glow = 0.4f + 0.6f * abs(sin(t * 1.5f + i))
        fill.color = ((glow * 200).toInt() shl 24) or 0xFFE79A
        c.drawCircle(x, y, h * 0.006f, fill)
    }
}

/**
 * The hero from behind: a white-haired monster hunter in a dark leather coat, walking, with two swords
 * crossed on the back.
 */
private fun MiniScene.drawHero(c: Canvas, w: Float, h: Float, t: Float) {
    val step = t * 4.4f
    val bob = abs(sin(step)) * h * 0.012f
    val cx = w * 0.47f
    val feet = h * 0.985f
    fun X(f: Float) = cx + f * h
    fun Y(f: Float) = feet - f * h - bob

    // Shadow.
    fill.color = 0x55000000
    rect.set(X(-0.09f), feet - h * 0.02f, X(0.09f), feet + h * 0.015f)
    c.drawOval(rect, fill)
    // Legs in boots: one steps forward (shorter, higher) while the other pushes back.
    val swing = sin(step)
    fill.color = 0xFF2A2520.toInt()
    rect.set(X(-0.055f), Y(0.19f), X(-0.012f), Y(0.0f) - swing.coerceAtLeast(0f) * h * 0.03f)
    c.drawRoundRect(rect, h * 0.01f, h * 0.01f, fill)
    rect.set(X(0.012f), Y(0.19f), X(0.055f), Y(0.0f) - (-swing).coerceAtLeast(0f) * h * 0.03f)
    c.drawRoundRect(rect, h * 0.01f, h * 0.01f, fill)

    // Two swords crossed on the back: blades first, so the body covers their lower half.
    drawSword(c, X(-0.13f), Y(0.53f), X(0.09f), Y(0.17f), h, 0xFFD9DEE4.toInt(), 0xFF2B2B2E.toInt())
    drawSword(c, X(0.14f), Y(0.55f), X(-0.08f), Y(0.17f), h, 0xFF9EA6B0.toInt(), 0xFF6B4A2E.toInt())

    // Long leather coat; its tails swing with the walk.
    val sway = sin(step + 0.8f) * h * 0.012f
    path.reset()
    path.moveTo(X(-0.07f), Y(0.40f))
    path.lineTo(X(0.07f), Y(0.40f))
    path.lineTo(X(0.085f), Y(0.22f))
    path.lineTo(X(0.095f) + sway, Y(0.10f))
    path.lineTo(X(0.006f) + sway * 0.6f, Y(0.12f))
    path.lineTo(X(-0.006f) - sway * 0.6f, Y(0.12f))
    path.lineTo(X(-0.095f) - sway, Y(0.10f))
    path.lineTo(X(-0.085f), Y(0.22f))
    path.close()
    fill.color = 0xFF3A2E25.toInt()
    c.drawPath(path, fill)
    // Seams and the belt with its studs.
    fill.color = 0xFF2A211B.toInt()
    c.drawRect(X(-0.003f), Y(0.38f), X(0.003f), Y(0.12f), fill)
    rect.set(X(-0.085f), Y(0.245f), X(0.085f), Y(0.215f)); c.drawRect(rect, fill)
    fill.color = 0xFFB9A27A.toInt()
    for (f in floatArrayOf(-0.06f, -0.03f, 0.03f, 0.06f)) c.drawCircle(X(f), Y(0.23f), h * 0.005f, fill)
    // Diagonal sword straps.
    fill.color = 0xFF5B4330.toInt()
    path.reset()
    path.moveTo(X(-0.07f), Y(0.39f)); path.lineTo(X(-0.05f), Y(0.40f))
    path.lineTo(X(0.075f), Y(0.25f)); path.lineTo(X(0.06f), Y(0.24f)); path.close()
    c.drawPath(path, fill)
    // Shoulder pads.
    fill.color = 0xFF4A3B2F.toInt()
    rect.set(X(-0.1f), Y(0.42f), X(-0.03f), Y(0.36f)); c.drawOval(rect, fill)
    rect.set(X(0.03f), Y(0.42f), X(0.1f), Y(0.36f)); c.drawOval(rect, fill)
    // Head from behind: white hair tied into a short ponytail.
    fill.color = 0xFFC9A98C.toInt()
    c.drawRect(X(-0.018f), Y(0.43f), X(0.018f), Y(0.40f), fill)
    fill.color = 0xFFE9E9E6.toInt()
    c.drawCircle(X(0f), Y(0.465f), h * 0.046f, fill)
    fill.color = 0xFFCFD1D0.toInt()
    c.drawCircle(X(0.012f), Y(0.452f), h * 0.03f, fill)
    val tail = sin(step + 1.4f) * h * 0.006f
    path.reset()
    path.moveTo(X(-0.012f), Y(0.44f)); path.lineTo(X(0.012f), Y(0.44f))
    path.lineTo(X(0.006f) + tail, Y(0.385f)); path.lineTo(X(-0.006f) + tail, Y(0.385f)); path.close()
    fill.color = 0xFFE2E2DF.toInt()
    c.drawPath(path, fill)
    fill.color = 0xFF3A2E25.toInt()
    c.drawRect(X(-0.012f), Y(0.44f), X(0.012f), Y(0.43f), fill)
}

private fun MiniScene.drawSword(c: Canvas, hx: Float, hy: Float, tx: Float, ty: Float, h: Float, blade: Int, grip: Int) {
    val dx = tx - hx
    val dy = ty - hy
    val len = kotlin.math.sqrt(dx * dx + dy * dy)
    val ux = dx / len
    val uy = dy / len
    val nx = -uy
    val ny = ux
    val bw = h * 0.009f
    // Blade, from the guard down to the tip.
    val gx = hx + ux * h * 0.07f
    val gy = hy + uy * h * 0.07f
    path.reset()
    path.moveTo(gx + nx * bw, gy + ny * bw)
    path.lineTo(tx, ty)
    path.lineTo(gx - nx * bw, gy - ny * bw)
    path.close()
    fill.color = blade
    c.drawPath(path, fill)
    // Grip.
    fill.style = android.graphics.Paint.Style.STROKE
    fill.strokeCap = android.graphics.Paint.Cap.ROUND
    fill.strokeWidth = h * 0.016f
    fill.color = grip
    c.drawLine(hx, hy, gx, gy, fill)
    // Cross-guard.
    fill.strokeWidth = h * 0.011f
    fill.color = 0xFF8C8F94.toInt()
    c.drawLine(gx + nx * h * 0.03f, gy + ny * h * 0.03f, gx - nx * h * 0.03f, gy - ny * h * 0.03f, fill)
    fill.style = android.graphics.Paint.Style.FILL
    fill.strokeCap = android.graphics.Paint.Cap.BUTT
    // Pommel.
    c.drawCircle(hx - ux * h * 0.006f, hy - uy * h * 0.006f, h * 0.011f, fill)
}

private fun MiniScene.drawRpgHud(c: Canvas, w: Float, h: Float, t: Float) {
    val left = w * 0.045f
    val bottom = h * 0.93f
    val portrait = h * 0.075f
    fill.color = 0xAA101822.toInt()
    c.drawCircle(left + portrait, bottom - portrait, portrait, fill)
    fill.color = STEEL
    c.drawCircle(left + portrait, bottom - portrait * 1.05f, portrait * 0.55f, fill)
    fill.color = 0xFFE0B54A.toInt()
    fill.style = android.graphics.Paint.Style.STROKE
    fill.strokeWidth = h * 0.008f
    c.drawCircle(left + portrait, bottom - portrait, portrait, fill)
    fill.style = android.graphics.Paint.Style.FILL
    val barX = left + portrait * 2f + h * 0.02f
    val barW = w * 0.2f
    // Health drains and refills slowly; mana pulses.
    val hp = 0.55f + 0.3f * (0.5f + 0.5f * sin(t * 0.5f))
    val mp = 0.4f + 0.4f * (0.5f + 0.5f * sin(t * 0.8f + 1f))
    for ((i, pair) in listOf(hp to 0xFFD8433A.toInt(), mp to 0xFF3F7FD6.toInt()).withIndex()) {
        val top = bottom - portrait * 1.55f + i * h * 0.055f
        fill.color = 0xAA101822.toInt()
        rect.set(barX, top, barX + barW, top + h * 0.04f)
        c.drawRoundRect(rect, h * 0.02f, h * 0.02f, fill)
        fill.color = pair.second
        rect.set(barX + h * 0.006f, top + h * 0.006f, barX + h * 0.006f + (barW - h * 0.012f) * pair.first, top + h * 0.034f)
        c.drawRoundRect(rect, h * 0.016f, h * 0.016f, fill)
    }
}
