// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import android.graphics.DashPathEffect
import android.graphics.LinearGradient
import android.graphics.Shader
import com.sbro.emucorev.ui.common.helppreview.GfxKit.AMBER
import com.sbro.emucorev.ui.common.helppreview.GfxKit.BLUE
import com.sbro.emucorev.ui.common.helppreview.GfxKit.CORAL
import com.sbro.emucorev.ui.common.helppreview.GfxKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.GfxKit.INK
import com.sbro.emucorev.ui.common.helppreview.GfxKit.MUTED
import com.sbro.emucorev.ui.common.helppreview.GfxKit.TEAL
import kotlin.math.floor
import kotlin.math.sin

// Diagrams for settings with no picture of their own: GPU drivers, GPU paths, ANGLE, and per-game scope.

private var backdrop: Shader? = null
private var backdropKey = 0L
private var dash: DashPathEffect? = null
private var dashDensity = 0f

/** Dark blue-grey backdrop with a faint dot grid (a soft light grey one in a light theme). */
private fun drawBackdrop(c: Canvas, w: Float, h: Float, d: Float) {
    val key = ((w.toLong() shl 32) or h.toLong()) xor (if (PreviewTone.light) Long.MIN_VALUE else 0L)
    if (backdrop == null || key != backdropKey) {
        backdropKey = key
        backdrop = if (PreviewTone.light) {
            LinearGradient(0f, 0f, 0f, h, PreviewTone.STAGE_TOP, PreviewTone.STAGE_BOTTOM, Shader.TileMode.CLAMP)
        } else {
            LinearGradient(0f, 0f, 0f, h, 0xFF16212F.toInt(), 0xFF0A1018.toInt(), Shader.TileMode.CLAMP)
        }
    }
    // A shader is drawn with the paint's alpha, so start from an opaque colour.
    GfxKit.fill.color = 0xFF000000.toInt()
    GfxKit.fill.shader = backdrop
    c.drawRect(0f, 0f, w, h, GfxKit.fill)
    GfxKit.fill.shader = null
    GfxKit.fill.color = 0x14FFFFFF
    val step = 14f * d
    var y = step / 2f
    while (y < h) {
        var x = step / 2f
        while (x < w) {
            c.drawCircle(x, y, 0.9f * d, GfxKit.fill)
            x += step
        }
        y += step
    }
}

/** A link between two points; when [active] it is bright with dots travelling along it. */
private fun link(c: Canvas, x0: Float, y0: Float, x1: Float, y1: Float, t: Float, d: Float, active: Boolean, color: Int, cut: Boolean = false) {
    val st = GfxKit.stroke
    if (active) {
        st.color = GfxKit.withAlpha(color, 0.35f)
        st.strokeWidth = 5f * d
        c.drawLine(x0, y0, x1, y1, st)
        st.color = color
        st.strokeWidth = 2f * d
        c.drawLine(x0, y0, x1, y1, st)
        GfxKit.fill.color = INK
        for (k in 0 until 3) {
            val f = (t * 0.7f + k / 3f) % 1f
            c.drawCircle(x0 + (x1 - x0) * f, y0 + (y1 - y0) * f, 2.4f * d, GfxKit.fill)
        }
    } else {
        st.color = 0x40FFFFFF
        st.strokeWidth = 1.5f * d
        if (dash == null || dashDensity != d) {
            dashDensity = d
            dash = DashPathEffect(floatArrayOf(4f * d, 4f * d), 0f)
        }
        st.pathEffect = dash
        c.drawLine(x0, y0, x1, y1, st)
        st.pathEffect = null
    }
    if (cut) GfxIcons.cross(c, (x0 + x1) / 2f, (y0 + y1) / 2f, 5f * d, MUTED)
}

/** A driver package: a card with stacked layers, like a cartridge. */
private fun drawDriverPackage(c: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
    val r = GfxKit.rect
    r.set(cx - s * 0.7f, cy - s * 0.45f, cx + s * 0.7f, cy + s * 0.45f)
    GfxKit.fill.color = 0xFF1A2330.toInt()
    c.drawRoundRect(r, s * 0.16f, s * 0.16f, GfxKit.fill)
    GfxKit.stroke.color = color
    GfxKit.stroke.strokeWidth = s * 0.07f
    c.drawRoundRect(r, s * 0.16f, s * 0.16f, GfxKit.stroke)
    for (k in 0 until 3) {
        val y = cy - s * 0.2f + k * s * 0.2f
        GfxKit.rect2.set(cx - s * 0.45f, y - s * 0.055f, cx + s * (0.45f - k * 0.15f), y + s * 0.055f)
        GfxKit.fill.color = GfxKit.withAlpha(color, 0.9f - k * 0.2f)
        c.drawRoundRect(GfxKit.rect2, s * 0.05f, s * 0.05f, GfxKit.fill)
    }
}

/**
 * Custom GPU driver: before, the system driver (grey package) feeds the GPU and the frame-rate dial sits low;
 * after, a custom driver package slides in and the dial climbs.
 */
private fun gpuDriver(accent: Int) = PreviewDrawer { c, w, h, t, after, _, d ->
    drawBackdrop(c, w, h, d)
    val chipX = w * 0.32f
    val chipY = h * 0.68f
    val s = h * 0.26f
    val p = (t / 4f) - floor(t / 4f)
    val slide = if (after) MiniScene.smooth(0f, 0.18f, p) else 1f
    val packY = -h * 0.25f + (h * 0.26f + h * 0.25f) * slide
    val docked = slide >= 1f
    link(c, chipX, packY + s * 0.45f, chipX, chipY - s * 0.6f, t, d, docked, if (after) accent else MUTED)
    drawDriverPackage(c, chipX, packY, s, if (after) accent else MUTED)
    GfxIcons.chip(c, chipX, chipY, s, if (after) accent else 0xFFB8C2D0.toInt(), gpu = true, spin = t * if (after) 9f else 5f)
    if (after && p in 0.18f..0.4f) {
        val k = (p - 0.18f) / 0.22f
        GfxKit.stroke.color = GfxKit.withAlpha(accent, 1f - k)
        GfxKit.stroke.strokeWidth = 2f * d
        c.drawCircle(chipX, chipY, s * (0.7f + 0.6f * k), GfxKit.stroke)
    }
    // Frame-rate dial and number.
    val gx = w * 0.74f
    val gy = h * 0.5f
    val rise = if (after) MiniScene.smooth(0.22f, 0.45f, p) else 0f
    val value = 0.42f + 0.4f * rise + 0.02f * sin(t * 5f)
    GfxIcons.gauge(c, gx, gy, h * 0.2f, value, if (rise > 0.5f) GREEN else AMBER)
    GfxKit.text.textAlign = android.graphics.Paint.Align.CENTER
    GfxKit.text.textSize = h * 0.11f
    GfxKit.text.color = if (rise > 0.5f) GREEN else INK
    c.drawText(if (rise > 0.5f) "60" else "42", gx, gy + h * 0.27f, GfxKit.text)
}

internal val gfxGpuDriverAdreno = gpuDriver(CORAL)
internal val gfxGpuDriverGeneric = gpuDriver(BLUE)

/**
 * GPU hardware profile: the renderer's path forks. Before it runs down the Snapdragon (Adreno) branch; after,
 * down the MediaTek branch to the Mali and PowerVR chips.
 */
internal val gfxGpuHardwareProfile = PreviewDrawer { c, w, h, t, after, _, d ->
    drawBackdrop(c, w, h, d)
    val cx = w * 0.14f
    val cy = h * 0.5f
    val fx = w * 0.42f
    val upY = h * 0.27f
    val downY = h * 0.73f
    val endX = w * 0.7f
    link(c, cx + h * 0.12f, cy, fx, cy, t, d, true, if (after) BLUE else CORAL)
    link(c, fx, cy, endX, upY, t, d, !after, CORAL)
    link(c, fx, cy, endX, downY, t, d, after, BLUE)
    GfxKit.fill.color = INK
    c.drawCircle(fx, cy, 3.5f * d, GfxKit.fill)
    GfxIcons.plate(c, cx, cy, h * 0.13f, h * 0.13f, d)
    GfxIcons.layers(c, cx, cy, h * 0.17f, TEAL)
    val s = h * 0.17f
    val glowUp = if (!after) 1f else 0.35f
    val glowDown = if (after) 1f else 0.35f
    c.saveLayerAlpha(0f, 0f, w, h, (glowUp * 255).toInt())
    GfxIcons.chip(c, endX + w * 0.13f, upY, s, CORAL, gpu = true, spin = t * 6f)
    c.restore()
    c.saveLayerAlpha(0f, 0f, w, h, (glowDown * 255).toInt())
    GfxIcons.chip(c, endX + w * 0.07f, downY, s * 0.85f, BLUE, gpu = true, spin = t * 6f)
    GfxIcons.chip(c, endX + w * 0.21f, downY, s * 0.85f, TEAL, gpu = true, spin = -t * 6f)
    c.restore()
}

/**
 * MediaTek ANGLE: before, OpenGL calls go straight to the GPU; after, they pass through ANGLE's translation
 * box (turning gears) and come out as Vulkan calls (colour change) on their way to the GPU.
 */
internal val gfxMediatekAngle = PreviewDrawer { c, w, h, t, after, _, d ->
    drawBackdrop(c, w, h, d)
    val y = h * 0.5f
    val ax = w * 0.14f
    val gx = w * 0.86f
    val s = h * 0.2f
    if (after) {
        val bx0 = w * 0.38f
        val bx1 = w * 0.62f
        link(c, ax + s * 0.8f, y, bx0, y, t, d, true, AMBER)
        link(c, bx1, y, gx - s * 0.9f, y, t + 0.4f, d, true, TEAL)
        GfxIcons.plate(c, w / 2f, y, (bx1 - bx0) / 2f, h * 0.2f, d, 0x665FD0C5)
        GfxIcons.gear(c, w / 2f - h * 0.065f, y - h * 0.03f, h * 0.075f, t * 1.6f, AMBER)
        GfxIcons.gear(c, w / 2f + h * 0.07f, y + h * 0.045f, h * 0.06f, -t * 2f + 0.3f, TEAL)
    } else {
        link(c, ax + s * 0.8f, y, gx - s * 0.9f, y, t, d, true, AMBER)
    }
    GfxIcons.plate(c, ax, y, s * 0.75f, s * 0.75f, d)
    drawCube(c, ax, y, s * 0.55f, AMBER)
    GfxIcons.chip(c, gx, y, s, if (after) TEAL else AMBER, gpu = true, spin = t * 6f)
}

/** An isometric cube: the game's OpenGL drawing. */
private fun drawCube(c: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
    val p = GfxKit.path
    val f = GfxKit.fill
    val hx = s * 0.87f
    val hy = s * 0.5f
    p.reset(); p.moveTo(cx, cy - s); p.lineTo(cx + hx, cy - hy); p.lineTo(cx, cy); p.lineTo(cx - hx, cy - hy); p.close()
    f.color = color; c.drawPath(p, f)
    p.reset(); p.moveTo(cx - hx, cy - hy); p.lineTo(cx, cy); p.lineTo(cx, cy + s); p.lineTo(cx - hx, cy + hy); p.close()
    f.color = GfxKit.withAlpha(color, 0.7f); c.drawPath(p, f)
    p.reset(); p.moveTo(cx + hx, cy - hy); p.lineTo(cx, cy); p.lineTo(cx, cy + s); p.lineTo(cx + hx, cy + hy); p.close()
    f.color = GfxKit.withAlpha(color, 0.45f); c.drawPath(p, f)
}

/** A tiny game screen on a card: dusk sky, sun and ground, optionally with a CRT look. */
private fun drawMiniScreen(c: Canvas, l: Float, tp: Float, r: Float, b: Float, crt: Boolean, d: Float) {
    val f = GfxKit.fill
    val h = b - tp
    c.save()
    GfxKit.rect.set(l, tp, r, b)
    GfxKit.path.reset()
    GfxKit.path.addRoundRect(GfxKit.rect, 4f * d, 4f * d, android.graphics.Path.Direction.CW)
    c.clipPath(GfxKit.path)
    f.color = 0xFF0D1B2A.toInt(); c.drawRect(l, tp, r, tp + h * 0.3f, f)
    f.color = 0xFF3A4E6B.toInt(); c.drawRect(l, tp + h * 0.3f, r, tp + h * 0.5f, f)
    f.color = 0xFFF2A65A.toInt(); c.drawRect(l, tp + h * 0.5f, r, tp + h * 0.62f, f)
    f.color = 0xFFFFE0A0.toInt(); c.drawCircle(l + (r - l) * 0.68f, tp + h * 0.48f, h * 0.12f, f)
    f.color = 0xFF2E3A2C.toInt(); c.drawRect(l, tp + h * 0.62f, r, b, f)
    if (crt) {
        f.color = 0x80000000.toInt()
        var y = tp + 1f * d
        while (y < b) { c.drawRect(l, y, r, y + 0.9f * d, f); y += 2.2f * d }
        GfxKit.stroke.color = 0x99000000.toInt()
        GfxKit.stroke.strokeWidth = 3f * d
        c.drawRoundRect(GfxKit.rect, 4f * d, 4f * d, GfxKit.stroke)
    }
    c.restore()
}

/** Shared layout for the scope diagrams: the app-wide node on top and four game cards below. */
private fun scopeLayout(w: Float, h: Float, i: Int, out: android.graphics.RectF) {
    val cw = w * 0.2f
    val ch = h * 0.42f
    val cx = w * (0.14f + i * 0.24f)
    val top = h * 0.5f
    out.set(cx - cw / 2f, top, cx + cw / 2f, top + ch)
}

/**
 * Shader scope (per game): before, the app-wide shader applies to every game; after, this game (lit card)
 * keeps its own CRT shader while the app-wide one and the other games stay as they were.
 */
internal val gfxShaderScope = PreviewDrawer { c, w, h, t, after, _, d ->
    drawBackdrop(c, w, h, d)
    val gx = w / 2f
    val gy = h * 0.2f
    val card = GfxKit.rect2
    for (i in 0 until 4) {
        scopeLayout(w, h, i, card)
        val own = after && i == 1
        link(c, gx, gy + h * 0.1f, card.centerX(), card.top, t, d, !own, TEAL, cut = own)
    }
    for (i in 0 until 4) {
        scopeLayout(w, h, i, card)
        val own = after && i == 1
        GfxKit.fill.color = 0xFF1A2330.toInt()
        c.drawRoundRect(card, 7f * d, 7f * d, GfxKit.fill)
        GfxKit.stroke.color = if (own) GfxKit.withAlpha(AMBER, 0.6f + 0.4f * (0.5f + 0.5f * sin(t * 3f))) else 0x40FFFFFF
        GfxKit.stroke.strokeWidth = if (own) 2.2f * d else 1f * d
        c.drawRoundRect(card, 7f * d, 7f * d, GfxKit.stroke)
        val m = card.width() * 0.1f
        drawMiniScreen(c, card.left + m, card.top + m, card.right - m, card.top + card.height() * 0.55f, own, d)
        GfxIcons.disc(c, card.centerX(), card.top + card.height() * 0.76f, card.height() * 0.15f, if (own) AMBER else BLUE)
    }
    GfxIcons.globe(c, gx, gy, h * 0.1f, TEAL)
}

/**
 * Driver scope: with less (this game), only the chosen game gets the custom driver; with more (global),
 * the default driver changes for every game except one that keeps its own.
 */
internal val gfxDriverScope = PreviewDrawer { c, w, h, t, after, _, d ->
    drawBackdrop(c, w, h, d)
    val gx = w / 2f
    val gy = h * 0.2f
    val card = GfxKit.rect2
    for (i in 0 until 4) {
        scopeLayout(w, h, i, card)
        val keepsOwn = (after && i == 3) || (!after && i == 1)
        link(c, gx, gy + h * 0.1f, card.centerX(), card.top, t, d, after && !keepsOwn, CORAL, cut = keepsOwn)
    }
    for (i in 0 until 4) {
        scopeLayout(w, h, i, card)
        val custom = if (after) i != 3 else i == 1
        val own = (!after && i == 1) || (after && i == 3)
        GfxKit.fill.color = 0xFF1A2330.toInt()
        c.drawRoundRect(card, 7f * d, 7f * d, GfxKit.fill)
        GfxKit.stroke.color = if (own) GfxKit.withAlpha(AMBER, 0.6f + 0.4f * (0.5f + 0.5f * sin(t * 3f))) else 0x40FFFFFF
        GfxKit.stroke.strokeWidth = if (own) 2.2f * d else 1f * d
        c.drawRoundRect(card, 7f * d, 7f * d, GfxKit.stroke)
        val chipColor = when {
            custom -> CORAL
            after && i == 3 -> BLUE
            else -> MUTED
        }
        GfxIcons.chip(c, card.centerX(), card.top + card.height() * 0.32f, card.width() * 0.32f, chipColor, gpu = true, spin = t * 5f)
        GfxIcons.disc(c, card.centerX(), card.top + card.height() * 0.76f, card.height() * 0.15f, TEAL)
    }
    GfxIcons.globe(c, gx, gy, h * 0.1f, if (after) CORAL else MUTED)
}
