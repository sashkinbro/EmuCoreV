// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader
import android.graphics.Typeface
import com.sbro.emucorev.ui.common.helppreview.MiniScene.Companion.frac
import com.sbro.emucorev.ui.common.helppreview.MiniScene.Companion.mix
import com.sbro.emucorev.ui.common.helppreview.MiniScene.Companion.smooth
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.sin

private const val WALL_X = 3.4f
private const val FIRE_PERIOD = 1.4f
private const val DUST_A = 0xFF9C8D73.toInt()
private const val DUST_B = 0xFF8F8169.toInt()
private const val TRACK = 0xFF7A6D58.toInt()
private const val WALL_A = 0xFFAB9D82.toInt()
private const val WALL_B = 0xFF9F9178.toInt()
private const val WINDOW = 0xFF2A2C2E.toInt()
private const val SANDBAG = 0xFF857A5C.toInt()
private const val SANDBAG_DARK = 0xFF6E6449.toInt()
private const val HAZE = 0xFFCDB894.toInt()
private const val OLIVE = 0xFF5B5E3F.toInt()
private const val TAN = 0xFFA89670.toInt()
private const val GUNMETAL = 0xFF23262A.toInt()

private val hudText = Paint(Paint.ANTI_ALIAS_FLAG).apply {
    typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
    color = 0xFFF2F2EE.toInt()
}

/**
 * A first-person training course at dusk: a dusty lane between concrete walls with windows and sandbags,
 * pop-up targets, an assault rifle with a red-dot sight, hit markers, a minimap and an ammo counter.
 */
internal fun MiniScene.drawShooter(c: Canvas, w: Float, h: Float, t: Float, o: SceneOptions) {
    val horizon = h * 0.5f
    val a = (h - horizon) * 0.9f
    val k = w * 0.085f
    val cx = w / 2f
    val s = t * 1.3f
    val base = floor(s).toInt()
    val fs = s - base

    // Smoky dusk sky over the course.
    fill.shader = LinearGradient(
        0f, 0f, 0f, horizon,
        intArrayOf(0xFF3E4852.toInt(), 0xFF8C8478.toInt(), 0xFFE0B47E.toInt()), floatArrayOf(0f, 0.55f, 1f),
        Shader.TileMode.CLAMP
    )
    c.drawRect(0f, 0f, w, h, fill)
    fill.shader = null
    fill.color = 0x55FFD9A0
    c.drawCircle(cx + w * 0.05f, horizon - h * 0.05f, h * 0.12f, fill)
    fill.color = HAZE
    c.drawRect(0f, horizon, w, h, fill)

    fun floorY(d: Float) = horizon + a / d
    fun heightY(d: Float, hw: Float) = horizon + a / d - hw * k / d
    val wallHeight = 1.3f * a / k

    for (r in 17 downTo 0) {
        val d1 = max(r + 1f - fs, 0.5f)
        val d2 = r + 2f - fs
        if (d2 <= 0.5f) continue
        val mid = (d1 + d2) / 2f
        val blur = blurFor(o.floor, mid)
        val fog = smooth(4f, 17f, mid) * 0.9f
        val zi = r + base
        fun paint(color: Int, average: Int) {
            fill.color = mix(mix(color, average, blur), HAZE, fog)
        }
        val yn = floorY(d1)
        val yf = floorY(d2)

        // Dusty concrete slabs with tyre tracks worn into them.
        var x = -4
        while (x < 4) {
            paint(if ((x + zi) and 1 == 0) DUST_A else DUST_B, mix(DUST_A, DUST_B, 0.5f))
            quad(c, cx, k, max(x.toFloat(), -WALL_X), minOf(x + 1f, WALL_X), d1, d2, yn, yf)
            x++
        }
        paint(TRACK, mix(TRACK, DUST_A, 0.4f))
        quad(c, cx, k, -1.5f, -1.15f, d1, d2, yn, yf)
        quad(c, cx, k, 1.15f, 1.5f, d1, d2, yn, yf)
        // Painted lane marks every other row.
        if (zi and 1 == 0) {
            paint(0xFFE8E2CF.toInt(), mix(0xFFE8E2CF.toInt(), DUST_A, 0.5f))
            quad(c, cx, k, -0.05f, 0.05f, d1, d2, yn, yf)
        }

        for (side in intArrayOf(-1, 1)) {
            val wx = side * WALL_X
            // Concrete wall, darker window openings every other bay, sandbags along the bottom.
            paint(if ((zi shr 1) and 1 == 0) WALL_A else WALL_B, mix(WALL_A, WALL_B, 0.5f))
            wall(c, cx, k, wx, d1, d2, 0f, wallHeight, ::heightY)
            if (zi and 1 == 0) {
                paint(WINDOW, mix(WINDOW, WALL_A, 0.4f))
                wall(c, cx, k, wx, d1 + 0.15f, d2 - 0.15f, wallHeight * 0.45f, wallHeight * 0.72f, ::heightY)
            }
            paint(if (zi and 1 == 0) SANDBAG else SANDBAG_DARK, mix(SANDBAG, SANDBAG_DARK, 0.5f))
            wall(c, cx, k, wx - side * 0.25f, d1, d2, 0f, wallHeight * 0.16f, ::heightY)
            // Wall seam.
            paint(0xFF7E725E.toInt(), mix(0xFF7E725E.toInt(), WALL_A, 0.5f))
            wall(c, cx, k, wx, d1, d1 + 0.05f, 0f, wallHeight, ::heightY)
        }
    }

    val cycle = frac(t / FIRE_PERIOD)
    val firing = cycle < 0.06f
    val hit = cycle in 0.03f..0.3f
    drawTarget(c, cx, horizon, a, k, t, depth = 6.5f, lane = 2.0f, hit = false)
    drawTarget(c, cx, horizon, a, k, t, depth = 3.0f, lane = -1.9f, hit = hit)
    screenSpace(c) {
        drawCrosshair(c, cx, horizon, h, spread = if (firing) 1.8f else 1f)
        if (hit) drawHitMarker(c, cx, horizon, h, cycle)
        drawRifle(c, w, h, t, firing)
        drawShooterHud(c, w, h, t)
    }
}

private fun MiniScene.wall(
    c: Canvas, cx: Float, k: Float, x: Float, d1: Float, d2: Float, h0: Float, h1: Float,
    y: (Float, Float) -> Float
) {
    path.reset()
    path.moveTo(cx + x * k / d1, y(d1, h0))
    path.lineTo(cx + x * k / d1, y(d1, h1))
    path.lineTo(cx + x * k / d2, y(d2, h1))
    path.lineTo(cx + x * k / d2, y(d2, h0))
    path.close()
    c.drawPath(path, fill)
}

/** A pop-up silhouette target on a post; it rocks back when hit. */
private fun MiniScene.drawTarget(
    c: Canvas, cx: Float, horizon: Float, a: Float, k: Float, t: Float, depth: Float, lane: Float, hit: Boolean
) {
    val x = cx + (lane + sin(t * 0.7f + lane) * 0.3f) * k / depth
    // Board parts below are sized in this unit; the boards are life-size next to the walls.
    val unit = 1.7f * k / depth
    val ground = horizon + a / depth
    // Post.
    fill.color = 0xFF4B4335.toInt()
    c.drawRect(x - unit * 0.06f, ground - unit * 1.2f, x + unit * 0.06f, ground, fill)
    c.save()
    c.rotate(if (hit) -9f else 0f, x, ground - unit * 1.2f)
    val top = ground - unit * 3.6f
    // Board: head and shoulders.
    fill.color = if (hit) 0xFFFFF3D6.toInt() else 0xFFE4DCC6.toInt()
    c.drawCircle(x, top + unit * 0.55f, unit * 0.48f, fill)
    path.reset()
    path.moveTo(x - unit * 0.95f, ground - unit * 1.15f)
    path.lineTo(x - unit * 0.85f, top + unit * 1.35f)
    path.quadTo(x, top + unit * 0.95f, x + unit * 0.85f, top + unit * 1.35f)
    path.lineTo(x + unit * 0.95f, ground - unit * 1.15f)
    path.close()
    c.drawPath(path, fill)
    // Scoring rings.
    fill.style = Paint.Style.STROKE
    fill.strokeWidth = unit * 0.06f
    fill.color = 0xFF2B2B2B.toInt()
    c.drawCircle(x, top + unit * 1.85f, unit * 0.55f, fill)
    c.drawCircle(x, top + unit * 1.85f, unit * 0.3f, fill)
    c.drawCircle(x, top + unit * 0.55f, unit * 0.25f, fill)
    fill.style = Paint.Style.FILL
    fill.color = 0xFFD8433A.toInt()
    c.drawCircle(x, top + unit * 1.85f, unit * 0.1f, fill)
    c.restore()
}

private fun MiniScene.drawCrosshair(c: Canvas, cx: Float, cy: Float, h: Float, spread: Float) {
    val gap = h * 0.022f * spread
    val len = h * 0.03f
    fill.style = Paint.Style.STROKE
    fill.strokeCap = Paint.Cap.ROUND
    for (pass in 0..1) {
        fill.color = if (pass == 0) 0x99000000.toInt() else 0xFFF2F2EE.toInt()
        fill.strokeWidth = h * if (pass == 0) 0.014f else 0.007f
        c.drawLine(cx - gap - len, cy, cx - gap, cy, fill)
        c.drawLine(cx + gap, cy, cx + gap + len, cy, fill)
        c.drawLine(cx, cy + gap, cx, cy + gap + len, fill)
    }
    fill.style = Paint.Style.FILL
    fill.strokeCap = Paint.Cap.BUTT
}

/** Four short diagonal strokes around the crosshair that fade out after a hit. */
private fun MiniScene.drawHitMarker(c: Canvas, cx: Float, cy: Float, h: Float, cycle: Float) {
    val fade = 1f - smooth(0.1f, 0.3f, cycle)
    val inner = h * 0.03f
    val outer = h * 0.058f
    fill.style = Paint.Style.STROKE
    fill.strokeCap = Paint.Cap.ROUND
    fill.strokeWidth = h * 0.009f
    fill.color = ((fade * 255).toInt() shl 24) or 0xFFFFFF
    for (sx in intArrayOf(-1, 1)) for (sy in intArrayOf(-1, 1)) {
        c.drawLine(cx + sx * inner * 0.7f, cy + sy * inner * 0.7f, cx + sx * outer * 0.7f, cy + sy * outer * 0.7f, fill)
    }
    fill.style = Paint.Style.FILL
    fill.strokeCap = Paint.Cap.BUTT
}

private fun MiniScene.drawRifle(c: Canvas, w: Float, h: Float, t: Float, firing: Boolean) {
    // Walking sway, plus a kick back when a shot goes off.
    val kick = if (firing) h * 0.03f else 0f
    val ox = sin(t * 4.2f) * w * 0.006f + kick * 0.6f
    val oy = abs(cos(t * 4.2f)) * h * 0.012f + kick
    fun X(f: Float) = w * f + ox
    fun Y(f: Float) = h * f + oy

    if (firing) {
        val mx = X(0.583f)
        val my = Y(0.672f)
        fill.color = 0x66FFC24A
        c.drawCircle(mx, my, h * 0.11f, fill)
        path.reset()
        val spikes = 7
        for (i in 0 until spikes * 2) {
            val ang = i * PI.toFloat() / spikes + t * 9f
            val rr = if (i % 2 == 0) h * 0.08f else h * 0.028f
            val px = mx + cos(ang) * rr
            val py = my + sin(ang) * rr
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        path.close()
        fill.color = 0xFFFFF1B8.toInt()
        c.drawPath(path, fill)
    }

    // Barrel with a flash hider.
    poly(c, GUNMETAL, X(0.598f), Y(0.662f), X(0.580f), Y(0.686f), X(0.655f), Y(0.80f), X(0.675f), Y(0.775f))
    // Tan handguard.
    poly(c, TAN, X(0.625f), Y(0.70f), X(0.66f), Y(0.68f), X(0.75f), Y(0.80f), X(0.71f), Y(0.83f))
    // Handguard slots.
    fill.color = 0xFF7F7052.toInt()
    for (i in 0 until 4) {
        val f = 0.2f + i * 0.17f
        val x0 = X(0.632f + 0.09f * f)
        val y0 = Y(0.705f + 0.11f * f)
        c.drawCircle(x0, y0, h * 0.006f, fill)
    }
    // Receiver and stock.
    poly(c, GUNMETAL, X(0.70f), Y(0.76f), X(0.735f), Y(0.735f), X(0.83f), Y(0.86f), X(0.93f), Y(1.03f), X(0.74f), Y(1.03f))
    poly(c, 0xFF3A3F45.toInt(), X(0.715f), Y(0.755f), X(0.735f), Y(0.742f), X(0.80f), Y(0.83f), X(0.78f), Y(0.845f))
    // Magazine.
    poly(c, 0xFF2E3236.toInt(), X(0.735f), Y(0.86f), X(0.775f), Y(0.835f), X(0.79f), Y(0.95f), X(0.755f), Y(0.975f))
    // Red-dot sight with its glowing dot.
    poly(c, GUNMETAL, X(0.69f), Y(0.70f), X(0.715f), Y(0.675f), X(0.765f), Y(0.73f), X(0.74f), Y(0.755f))
    fill.color = 0xFF55606A.toInt()
    c.drawCircle(X(0.70f), Y(0.69f), h * 0.016f, fill)
    fill.color = 0x66FF3B30
    c.drawCircle(X(0.70f), Y(0.69f), h * 0.012f, fill)
    fill.color = 0xFFFF3B30.toInt()
    c.drawCircle(X(0.70f), Y(0.69f), h * 0.005f, fill)
    // Gloved hand in olive with darker patches.
    fill.color = OLIVE
    rect.set(X(0.80f), Y(0.86f), X(0.94f), Y(1.06f))
    c.drawRoundRect(rect, h * 0.045f, h * 0.045f, fill)
    fill.color = 0xFF474A31.toInt()
    c.drawCircle(X(0.84f), Y(0.92f), h * 0.025f, fill)
    c.drawCircle(X(0.9f), Y(0.98f), h * 0.02f, fill)
    fill.color = 0xFF6E7150.toInt()
    c.drawCircle(X(0.87f), Y(0.9f), h * 0.016f, fill)
}

private fun MiniScene.poly(c: Canvas, color: Int, vararg p: Float) {
    path.reset()
    path.moveTo(p[0], p[1])
    var i = 2
    while (i < p.size) {
        path.lineTo(p[i], p[i + 1]); i += 2
    }
    path.close()
    fill.color = color
    c.drawPath(path, fill)
}

private fun MiniScene.drawShooterHud(c: Canvas, w: Float, h: Float, t: Float) {
    // Minimap with a sweeping radar line and two contacts.
    val r = h * 0.12f
    val mx = w * 0.04f + r
    val my = h * 0.95f - r
    fill.color = 0xAA101410.toInt()
    c.drawCircle(mx, my, r, fill)
    fill.style = Paint.Style.STROKE
    fill.strokeWidth = h * 0.005f
    fill.color = 0x806FBF73.toInt()
    c.drawCircle(mx, my, r * 0.55f, fill)
    c.drawCircle(mx, my, r, fill)
    val sweep = t * 2.2f
    fill.strokeWidth = h * 0.007f
    fill.color = 0xCC8FE08F.toInt()
    c.drawLine(mx, my, mx + cos(sweep) * r, my + sin(sweep) * r, fill)
    fill.style = Paint.Style.FILL
    fill.color = 0xFFD8433A.toInt()
    c.drawCircle(mx + r * 0.35f, my - r * 0.45f, h * 0.012f, fill)
    c.drawCircle(mx - r * 0.5f, my - r * 0.2f, h * 0.012f, fill)
    // The player's arrow.
    poly(c, 0xFFF2F2EE.toInt(), mx, my - r * 0.16f, mx + r * 0.1f, my + r * 0.1f, mx, my + r * 0.04f, mx - r * 0.1f, my + r * 0.1f)

    // Ammo counter: one round per shot.
    val ammo = 30 - (floor(t / FIRE_PERIOD).toInt() % 30)
    val ax = mx + r + w * 0.025f
    hudText.textSize = h * 0.085f
    c.drawText(ammo.toString(), ax, h * 0.92f, hudText)
    val ammoWidth = hudText.measureText(ammo.toString())
    hudText.textSize = h * 0.05f
    hudText.alpha = 170
    c.drawText("/ 90", ax + ammoWidth + h * 0.02f, h * 0.92f, hudText)
    hudText.alpha = 255
}
