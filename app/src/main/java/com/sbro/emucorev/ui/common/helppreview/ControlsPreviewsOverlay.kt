// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * The on-screen PSP controls as the app lays them out over the game (L and R shoulders, D-pad, analog stick,
 * face buttons, Select and Start), with the state one frame shows. The optional right stick is off by default,
 * as in the app; previews about it switch it on with [rightStick].
 */
internal class OverlayLook {
    var scale = 1f
    var alpha = 0.85f
    var stickScale = 1f
    var compact = false
    var arcade = false

    /** Pressed buttons bounce and send out a ring (the press effect), instead of only lighting up. */
    var bounce = false
    val face = FloatArray(4)
    val faceRipple = FloatArray(4)
    var dpadDir = -1
    var dpadPress = 0f
    var dpadRipple = -1f
    var lx = 0f
    var ly = 0f
    var rx = 0f
    var ry = 0f
    var lActive = 0f
    var rActive = 0f
    var l1 = 0f
    var r1 = 0f
    var toggle = 0f

    /** The optional second (right) stick the app can show; hidden by default like the real layout. */
    var rightStick = false

    /** 0 = the left stick, 1 = the left stick swapped for a D-pad by the toggle button. */
    var leftDpad = 0f
    /** The same for the right stick. */
    var rightDpad = 0f

    // Layout, filled in by [layout].
    var u = 0f
    var btnR = 0f
    var gap = 0f
    var dpadX = 0f
    var dpadY = 0f
    var dpadS = 0f
    var faceCX = 0f
    var faceCY = 0f
    var lsX = 0f
    var lsY = 0f
    var rsX = 0f
    var rsY = 0f
    var stickR = 0f
    var shoulderW = 0f
    var shoulderH = 0f
    var margin = 0f
    var selectY = 0f

    fun reset() {
        scale = 1f; alpha = 0.85f; stickScale = 1f; compact = false; arcade = false; bounce = false
        for (i in 0 until 4) { face[i] = 0f; faceRipple[i] = -1f }
        dpadDir = -1; dpadPress = 0f; dpadRipple = -1f
        lx = 0f; ly = 0f; rx = 0f; ry = 0f; lActive = 0f; rActive = 0f
        l1 = 0f; r1 = 0f; toggle = 0f; leftDpad = 0f; rightDpad = 0f; rightStick = false
    }

    fun layout(w: Float, h: Float) {
        u = h * 0.112f * scale * (if (compact) 0.9f else 1f)
        margin = if (compact) h * 0.022f else h * 0.06f
        btnR = 0.5f * u
        gap = (if (compact) 0.92f else 1.04f) * u
        dpadS = 1.02f * u
        val clusterY = h - margin - (if (compact) 2.45f else 3.15f) * u
        dpadX = margin + (if (compact) 1.2f else 1.55f) * u
        dpadY = clusterY
        faceCX = w - dpadX
        faceCY = clusterY
        stickR = 0.98f * u * stickScale
        val reach = if (compact) 0.15f else 0.4f
        lsX = dpadX + dpadS + stickR * 0.85f + reach * u
        lsY = h - margin - stickR - 0.05f * u
        rsX = w - lsX
        rsY = lsY
        shoulderW = (if (compact) 1.6f else 1.9f) * u
        shoulderH = (if (compact) 0.6f else 0.72f) * u
        selectY = h - margin - 0.32f * u
    }

    fun faceX(kind: Int) = Ck.faceX(kind, faceCX, gap)
    fun faceY(kind: Int) = Ck.faceY(kind, faceCY, gap)
    fun r1X(w: Float) = w - margin - shoulderW / 2f
    fun r1Y() = margin + shoulderH / 2f
}

/** Draws the overlay described by [o] over whatever is already on the canvas. */
internal fun drawOverlay(c: Canvas, w: Float, h: Float, o: OverlayLook) {
    o.layout(w, h)
    val a = o.alpha
    if (a <= 0.01f) return
    Ck.arcade = o.arcade
    val sw = o.shoulderW
    val sh = o.shoulderH
    val m = o.margin
    // The PSP has one shoulder button per side.
    Ck.shoulder(c, m, m, m + sw, m + sh, "L", a, o.l1)
    Ck.shoulder(c, w - m - sw, m, w - m, m + sh, "R", a, o.r1)

    // D-pad, with an optional bounce and ring when pressed.
    val dBounce = if (o.bounce) 1f + 0.16f * o.dpadPress else 1f
    Ck.dpad(c, o.dpadX, o.dpadY, o.dpadS * dBounce, a, o.dpadDir, o.dpadPress)
    if (o.bounce && o.dpadRipple in 0f..1f) ring(c, o.dpadX, o.dpadY, o.dpadS * (0.9f + o.dpadRipple * 0.7f), Ck.TEAL, a * (1f - o.dpadRipple))

    for (k in 0 until 4) {
        val p = o.face[k]
        val r = o.btnR * (if (o.bounce) 1f + 0.24f * p else 1f)
        val x = o.faceX(k)
        val y = o.faceY(k)
        Ck.faceButton(c, x, y, r, k, a, p)
        val rp = o.faceRipple[k]
        if (o.bounce && rp in 0f..1f) ring(c, x, y, o.btnR * (1.05f + rp * 1.3f), Ck.GLYPH[k], a * (1f - rp))
    }

    // Left stick, or the D-pad that replaces it.
    val morph = o.leftDpad
    if (morph < 0.99f) {
        val k = 1f - 0.3f * morph
        Ck.stick(c, o.lsX, o.lsY, o.stickR * k, o.lx, o.ly, a * (1f - morph), o.lActive)
    }
    if (morph > 0.01f) {
        Ck.glow(c, o.lsX, o.lsY, o.stickR, Ck.AMBER, morph * 0.6f)
        Ck.dpad(c, o.lsX, o.lsY, o.stickR * (0.7f + 0.3f * morph), a * morph)
    }
    val rMorph = o.rightDpad
    if (o.rightStick && rMorph < 0.99f) {
        Ck.stick(c, o.rsX, o.rsY, o.stickR * (1f - 0.3f * rMorph), o.rx, o.ry, a * (1f - rMorph), o.rActive)
    }
    if (rMorph > 0.01f) {
        Ck.glow(c, o.rsX, o.rsY, o.stickR, Ck.AMBER, rMorph * 0.6f)
        Ck.dpad(c, o.rsX, o.rsY, o.stickR * (0.7f + 0.3f * rMorph), a * rMorph)
    }

    val ss = 0.52f * o.u
    Ck.smallButton(c, w / 2f - 1.05f * o.u, o.selectY, ss, 0, a)
    Ck.smallButton(c, w / 2f, o.selectY, ss * 0.95f, 2, a, o.toggle)
    Ck.smallButton(c, w / 2f + 1.05f * o.u, o.selectY, ss, 1, a)
    Ck.arcade = false
}

private fun ring(c: Canvas, x: Float, y: Float, r: Float, color: Int, a: Float) {
    Ck.stroke.color = Ck.alpha(color, a)
    Ck.stroke.strokeWidth = 3f * Ck.d
    c.drawCircle(x, y, r, Ck.stroke)
    Ck.glow(c, x, y, r * 0.7f, color, a * 0.6f)
}

/** Calm "someone is playing" motion: thumbs circling the sticks and a face button tapped now and then. */
internal fun idlePlay(o: OverlayLook, t: Float) {
    o.lx = 0.55f * sin(t * 1.1f)
    o.ly = -0.35f * cos(t * 0.8f)
    o.rx = 0.45f * cos(t * 0.9f + 1f)
    o.ry = 0.3f * sin(t * 1.3f)
    o.lActive = 0.6f
    o.rActive = 0.6f
    val p = Ck.frac(t / 2.4f) * 2.4f
    val kind = (t / 2.4f).toInt() % 4
    o.face[kind] = Ck.window(p, 0.2f, 0.65f, 0.12f)
    o.dpadDir = ((t / 3.1f).toInt() + 1) % 4
    o.dpadPress = Ck.window(Ck.frac(t / 3.1f) * 3.1f, 1.2f, 1.6f, 0.1f)
}

private val sceneOpts = SceneOptions()
private val camMatrix = android.graphics.Matrix()
private val look = OverlayLook()

/** Draws the scene with the camera turned by ([dx], [dy]) pixels, zoomed in a little so no edge shows. */
internal fun sceneCam(c: Canvas, scene: MiniScene, w: Float, h: Float, t: Float, dx: Float, dy: Float = 0f) {
    c.save()
    camMatrix.reset()
    camMatrix.postTranslate(-w / 2f, -h / 2f)
    camMatrix.postScale(1.14f, 1.14f)
    camMatrix.postTranslate(w / 2f - dx.coerceIn(-w * 0.065f, w * 0.065f), h / 2f - dy.coerceIn(-h * 0.065f, h * 0.065f))
    c.concat(camMatrix)
    // The car/hero, the weapon and the HUD stay fixed on screen while the world turns.
    camMatrix.invert(scene.screenFixed)
    scene.screenFixedActive = true
    scene.draw(c, w, h, t, sceneOpts)
    scene.screenFixedActive = false
    c.restore()
}

/** Overlay size: the same controls drawn smaller or bigger over the game. */
internal val overlayScaleDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    look.reset()
    look.scale = if (after) 1.2f else 0.78f
    idlePlay(look, t)
    drawOverlay(c, w, h, look)
}

/** Overlay opacity: faint controls that let the game through vs. solid ones. */
internal val overlayOpacityDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    look.reset()
    look.alpha = if (after) 0.95f else 0.3f
    idlePlay(look, t)
    drawOverlay(c, w, h, look)
}

/** Stick size: only the two analog sticks grow or shrink. */
internal val stickScaleDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    look.reset()
    look.stickScale = if (after) 1.32f else 0.72f
    idlePlay(look, t)
    drawOverlay(c, w, h, look)
}

/** Compact layout: the same controls pulled tighter into the corners, leaving more of the picture free. */
internal val compactDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    look.reset()
    look.compact = after
    idlePlay(look, t)
    drawOverlay(c, w, h, look)
}

/** Control design: the classic dark skin vs. another full skin (gold-rimmed arcade). */
internal val controlSkinDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    look.reset()
    look.arcade = after
    look.alpha = 0.92f
    idlePlay(look, t)
    drawOverlay(c, w, h, look)
}

/** Press effect: a tap only lights the button vs. the button bounces and sends out a ring. */
internal val pressEffectDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    look.reset()
    look.bounce = after
    look.alpha = 0.9f
    look.layout(w, h)
    // Fingers tap the D-pad and a face button in turn, so both halves show presses.
    val p = Ck.frac(t / 1.6f) * 1.6f
    val kind = (t / 1.6f).toInt() % 4
    val press = Ck.window(p, 0.15f, 0.55f, 0.08f)
    look.face[kind] = press
    look.faceRipple[kind] = if (p in 0.15f..0.85f) (p - 0.15f) / 0.7f else -1f
    val dp = Ck.frac((t + 0.8f) / 1.6f) * 1.6f
    look.dpadDir = ((t + 0.8f) / 1.6f).toInt() % 4
    look.dpadPress = Ck.window(dp, 0.15f, 0.55f, 0.08f)
    look.dpadRipple = if (dp in 0.15f..0.85f) (dp - 0.15f) / 0.7f else -1f
    drawOverlay(c, w, h, look)
    val fr = h * 0.06f
    Ck.finger(c, look.faceX(kind), look.faceY(kind), fr, press)
    val rad = Math.toRadians((look.dpadDir * 90 - 90).toDouble())
    Ck.finger(
        c, look.dpadX + cos(rad).toFloat() * look.dpadS * 0.62f,
        look.dpadY + sin(rad).toFloat() * look.dpadS * 0.62f, fr, look.dpadPress
    )
}

/** Auto-dim: after a while without touches the controls fade; a tap brings them back at once. */
internal val autoDimDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    look.reset()
    val cycle = 6f
    val p = Ck.frac(t / cycle) * cycle
    // A tap at 0.3 s; idle from 0.6 s; the fade starts at 3 s.
    val fade = if (after) Ck.ease((p - 3f) / 0.7f) else 0f
    look.alpha = 0.9f - 0.74f * fade
    look.layout(w, h)
    val tap = Ck.window(p, 0.2f, 0.55f, 0.08f)
    look.face[Ck.CROSS] = tap
    drawOverlay(c, w, h, look)
    if (p < 1.1f) {
        Ck.finger(c, look.faceX(Ck.CROSS), look.faceY(Ck.CROSS), h * 0.06f, tap, if (p in 0.2f..1f) (p - 0.2f) / 0.8f else -1f)
    }
    if (after) {
        // The idle timer counting down, top right.
        val tx = w - h * 0.1f
        val ty = h * 0.42f
        val r = h * 0.05f
        val left = (1f - ((p - 0.55f) / 2.45f).coerceIn(0f, 1f))
        Ck.fill.color = 0x990E151F.toInt()
        c.drawCircle(tx, ty, r * 1.25f, Ck.fill)
        Ck.stroke.color = Ck.alpha(Ck.TEAL, 0.9f * (1f - fade))
        Ck.stroke.strokeWidth = 2.4f * Ck.d
        Ck.rect.set(tx - r, ty - r, tx + r, ty + r)
        c.drawArc(Ck.rect, -90f, 360f * left, false, Ck.stroke)
        Ck.stroke.color = Ck.alpha(Ck.INK, 0.85f)
        Ck.stroke.strokeWidth = 1.6f * Ck.d
        c.drawLine(tx, ty, tx, ty - r * 0.55f, Ck.stroke)
        c.drawLine(tx, ty, tx + r * 0.4f, ty, Ck.stroke)
    }
}

/** Hide on gamepad: when a controller connects, the touch controls step aside. */
internal val hideOnGamepadDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    val cycle = 6f
    val p = Ck.frac(t / cycle) * cycle
    val connected = Ck.window(p, 1f, 5.2f, 0.45f)
    look.reset()
    idlePlay(look, t)
    look.alpha = 0.88f * (if (after) 1f - connected else 1f)
    drawOverlay(c, w, h, look)
    // "Controller connected" chip at the top centre, the same on both sides.
    val cx = w / 2f
    val cy = h * 0.13f
    val s = h * 0.075f
    val a = connected
    if (a > 0.02f) {
        Ck.card(c, cx - s * 2.2f, cy - s * 1.05f, cx + s * 2.2f, cy + s * 1.05f, s, a, Ck.TEAL)
        Ck.padAccent = Ck.TEAL
        Ck.gamepad(c, cx - s * 0.55f, cy + s * 0.08f, s * 0.95f, a)
        Ck.check(c, cx + s * 1.3f, cy, s * 0.42f, Ck.GREEN, a)
    }
}

/** Light-gun cursor: the app draws a reticle where the gun points, or nothing when it is off. */
internal val lightGunCursorDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    if (!after) return@PreviewDrawer
    val x = w * (0.5f + 0.36f * sin(t * 0.7f))
    val y = h * (0.42f + 0.2f * sin(t * 1.3f + 0.6f))
    val shot = Ck.frac(t / 1.4f)
    Ck.reticle(c, x, y, h * 0.075f, Ck.RED, 1f)
    if (shot < 0.25f) {
        Ck.stroke.color = Ck.alpha(Ck.GOLD, 1f - shot / 0.25f)
        Ck.stroke.strokeWidth = 2f * Ck.d
        c.drawCircle(x, y, h * (0.05f + shot * 0.4f), Ck.stroke)
    }
}

/** Edge handle: a small tab on the screen edge; pulling it brings the quick-actions panel in. */
internal val edgeHandleDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    if (!after) return@PreviewDrawer
    val cycle = 5f
    val p = Ck.frac(t / cycle) * cycle
    val pull = Ck.ease((p - 1.0f) / 0.6f) * (1f - Ck.ease((p - 1.6f) / 0.3f))
    val open = Ck.window(p, 1.45f, 4.2f, 0.35f)
    drawQuickPanel(c, w, h, open)
    val hx = w - pull * w * 0.08f
    drawHandle(c, hx, h * 0.5f, h, 1f - open * 0.6f)
    val fingerOn = Ck.window(p, 0.7f, 1.9f, 0.15f)
    if (fingerOn > 0f) Ck.finger(c, hx - h * 0.03f, h * 0.5f, h * 0.06f, if (p in 0.95f..1.65f) 1f else 0f)
}

/** The semi-transparent pill tab on the right edge. */
internal fun drawHandle(c: Canvas, x: Float, cy: Float, h: Float, a: Float) {
    val hw = h * 0.035f
    val hh = h * 0.16f
    Ck.rect.set(x - hw, cy - hh, x + hw * 0.6f, cy + hh)
    Ck.fill.color = Ck.alpha(0xFFFFFFFF.toInt(), 0.32f * a)
    c.drawRoundRect(Ck.rect, hw, hw, Ck.fill)
    Ck.stroke.color = Ck.alpha(Ck.WHITE, 0.6f * a)
    Ck.stroke.strokeWidth = 1.2f * Ck.d
    c.drawRoundRect(Ck.rect, hw, hw, Ck.stroke)
    Ck.stroke.color = Ck.alpha(Ck.WHITE, 0.8f * a)
    Ck.stroke.strokeWidth = 1.8f * Ck.d
    c.drawLine(x - hw * 0.2f, cy - hh * 0.35f, x - hw * 0.2f, cy + hh * 0.35f, Ck.stroke)
}

/** The quick-actions column: save, load, fast-forward, screenshot, menu. Slides in from the right. */
internal fun drawQuickPanel(c: Canvas, w: Float, h: Float, open: Float) {
    if (open <= 0.01f) return
    val pw = h * 0.16f
    val ph = h * 0.74f
    val x = w - h * 0.07f - pw * open
    val top = (h - ph) / 2f
    Ck.card(c, x, top, x + pw, top + ph, pw * 0.4f, open, Ck.TEAL)
    val icons = QUICK_ICONS
    for (i in icons.indices) {
        val iy = top + ph * (0.12f + i * 0.19f)
        val lit = if (i == 2) Ck.TEAL else Ck.INK
        Ck.icon(c, icons[i], x + pw / 2f, iy, pw * 0.26f, lit, open)
    }
}

private val QUICK_ICONS = intArrayOf(Ck.ICON_SAVE, Ck.ICON_LOAD, Ck.ICON_FF, Ck.ICON_SHOT, Ck.ICON_MENU)

/** The full game menu card: a column of rows with icons, as the pause menu looks. */
internal fun drawMenuCard(c: Canvas, l: Float, t: Float, r: Float, b: Float, a: Float) {
    val radius = (b - t) * 0.06f
    Ck.card(c, l, t, r, b, radius, a, Ck.TEAL)
    val rows = 5
    val rh = (b - t) / (rows + 0.6f)
    for (i in 0 until rows) {
        val y = t + rh * (0.8f + i)
        val sel = i == 0
        if (sel) {
            Ck.rect.set(l + rh * 0.2f, y - rh * 0.4f, r - rh * 0.2f, y + rh * 0.4f)
            Ck.fill.color = Ck.alpha(Ck.TEAL, 0.22f * a)
            c.drawRoundRect(Ck.rect, rh * 0.3f, rh * 0.3f, Ck.fill)
        }
        Ck.icon(c, MENU_ICONS[i], l + rh * 0.65f, y, rh * 0.24f, if (sel) Ck.TEAL else Ck.INK, a * 0.9f)
        Ck.rect.set(l + rh * 1.1f, y - rh * 0.07f, l + rh * 1.1f + (r - l - rh * 1.6f) * MENU_LEN[i], y + rh * 0.07f)
        Ck.fill.color = Ck.alpha(Ck.INK, (if (sel) 0.75f else 0.4f) * a)
        c.drawRoundRect(Ck.rect, rh * 0.07f, rh * 0.07f, Ck.fill)
    }
}

private val MENU_ICONS = intArrayOf(Ck.ICON_PLAY, Ck.ICON_SAVE, Ck.ICON_LOAD, Ck.ICON_SHOT, Ck.ICON_MENU)
private val MENU_LEN = floatArrayOf(0.62f, 0.5f, 0.56f, 0.44f, 0.38f)

/** Handle gestures: a tap opens the small quick-actions panel, a pull opens the full menu. */
internal val handleGesturesDrawer = PreviewDrawer { c, w, h, t, second, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    val cycle = 4.5f
    val p = Ck.frac(t / cycle) * cycle
    val cy = h * 0.5f
    if (!second) {
        // Tap: the finger touches the tab once and the column opens beside it.
        val tap = Ck.window(p, 0.7f, 1.0f, 0.06f)
        val open = Ck.window(p, 1.0f, 3.9f, 0.3f)
        drawQuickPanel(c, w, h, open)
        drawHandle(c, w, cy, h, 1f - open * 0.6f)
        val near = Ck.window(p, 0.3f, 1.4f, 0.2f)
        if (near > 0f) Ck.finger(c, w - h * 0.04f, cy, h * 0.065f, tap, if (p in 0.75f..1.4f) (p - 0.75f) / 0.65f else -1f)
    } else {
        // Pull: the tab is dragged inwards and the full menu slides in after it.
        val drag = Ck.ease((p - 0.6f) / 0.7f) * (1f - Ck.ease((p - 1.3f) / 0.2f))
        val open = Ck.window(p, 1.2f, 3.9f, 0.4f)
        if (open > 0f) {
            c.drawColor(Ck.alpha(Ck.BLACK, 0.45f * open))
            val mw = w * 0.42f
            val x = w - mw * open - h * 0.04f
            drawMenuCard(c, x, h * 0.1f, x + mw, h * 0.9f, open)
        }
        val hx = w - drag * w * 0.3f
        drawHandle(c, hx, cy, h, 1f - open)
        val near = Ck.window(p, 0.3f, 1.5f, 0.15f)
        if (near > 0f) {
            Ck.finger(c, hx - h * 0.03f, cy, h * 0.065f, if (p in 0.55f..1.35f) 1f else 0f)
            if (drag > 0.05f) Ck.arrow(c, w - h * 0.02f, cy + h * 0.14f, hx, cy + h * 0.14f, Ck.alpha(Ck.WHITE, 0.6f * drag), 2f * Ck.d)
        }
    }
}

/** Menu animation: the menu slides in from the side vs. springs in with a zoom and a small overshoot. */
internal val menuMotionDrawer = PreviewDrawer { c, w, h, t, second, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    val cycle = 2.6f
    val p = Ck.frac(t / cycle) * cycle
    // In from 0.4 s, out from 1.9 s.
    val inK = ((p - 0.4f) / (if (second) 0.42f else 0.3f)).coerceIn(0f, 1f)
    val outK = ((p - 1.9f) / 0.18f).coerceIn(0f, 1f)
    if (inK <= 0f || outK >= 1f) return@PreviewDrawer
    val shown = if (outK > 0f) 1f - outK else 1f
    c.drawColor(Ck.alpha(Ck.BLACK, 0.45f * min(inK * 2f, 1f) * shown))
    val mw = w * 0.44f
    val mh = h * 0.8f
    val l = (w - mw) / 2f
    val top = (h - mh) / 2f
    c.save()
    if (!second) {
        val e = 1f - (1f - inK) * (1f - inK) * (1f - inK)
        val x = -(w * 0.75f) * (1f - e) + (if (outK > 0f) -w * 0.75f * outK else 0f)
        c.translate(x, 0f)
        drawMenuCard(c, l, top, l + mw, top + mh, 1f)
    } else {
        // Damped spring: overshoots to ~1.08 and settles.
        val s = 1f - cos(inK * 7.5f) * kotlin.math.exp(-inK * 5.2f)
        val sc = (0.7f + 0.3f * s) * (1f - 0.08f * outK)
        c.scale(sc, sc, w / 2f, h / 2f)
        drawMenuCard(c, l, top, l + mw, top + mh, max(0f, min(1f, inK * 2.5f)) * shown)
    }
    c.restore()
}

/** Racing mode: one tap holds ✕ (the throttle) down until the next tap. */
internal val racingModeDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    latchDemo(c, w, h, t, after, scene, density, shoulder = false)
}

/** Sticky buttons: R1 stays held after a tap while the thumb moves on to other buttons. */
internal val stickyButtonsDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    latchDemo(c, w, h, t, after, scene, density, shoulder = true)
}

private fun latchDemo(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float, shoulder: Boolean) {
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    val cycle = 4.4f
    val p = Ck.frac(t / cycle) * cycle
    look.reset()
    look.alpha = 0.9f
    look.lx = 0.4f * sin(t * 1.2f)
    look.layout(w, h)
    val firstTap = Ck.window(p, 0.4f, 0.7f, 0.06f)
    val secondTap = Ck.window(p, 3.6f, 3.9f, 0.06f)
    val latched = if (after) Ck.window(p, 0.45f, 3.85f, 0.08f) else 0f
    val held = maxOf(firstTap, secondTap, latched)
    // Target of the latch and where the finger goes meanwhile.
    val tx: Float
    val ty: Float
    if (shoulder) {
        look.r1 = held
        tx = look.r1X(w); ty = look.r1Y()
    } else {
        look.face[Ck.CROSS] = held
        tx = look.faceX(Ck.CROSS); ty = look.faceY(Ck.CROSS)
    }
    var fx = tx
    var fy = ty
    var contact = maxOf(firstTap, secondTap)
    if (shoulder) {
        // Between the taps the thumb plays □ then ○.
        val sq = Ck.window(p, 1.4f, 1.8f, 0.06f)
        val ci = Ck.window(p, 2.3f, 2.7f, 0.06f)
        look.face[Ck.SQ] = sq
        look.face[Ck.CIR] = ci
        val toSq = Ck.ease((p - 0.9f) / 0.45f)
        val toCi = Ck.ease((p - 1.9f) / 0.35f)
        val back = Ck.ease((p - 3.0f) / 0.5f)
        fx = Ck.lerp(Ck.lerp(Ck.lerp(tx, look.faceX(Ck.SQ), toSq), look.faceX(Ck.CIR), toCi), tx, back)
        fy = Ck.lerp(Ck.lerp(Ck.lerp(ty, look.faceY(Ck.SQ), toSq), look.faceY(Ck.CIR), toCi), ty, back)
        contact = maxOf(contact, sq, ci)
    } else {
        // The thumb lifts away after the tap and comes back for the second one.
        val away = Ck.window(p, 0.8f, 3.4f, 0.4f)
        fx = tx + away * h * 0.06f
        fy = ty + away * h * 0.18f
    }
    drawOverlay(c, w, h, look)
    if (latched > 0f) {
        // A slowly turning dashed ring marks a latched button.
        val r = if (shoulder) look.shoulderH * 0.95f else look.btnR * 1.35f
        Ck.stroke.pathEffect = Ck.dashed()
        Ck.stroke.color = Ck.alpha(Ck.AMBER, latched)
        Ck.stroke.strokeWidth = 2f * Ck.d
        if (shoulder) {
            Ck.rect.set(tx - look.shoulderW / 2f - r * 0.25f, ty - r * 0.75f, tx + look.shoulderW / 2f + r * 0.25f, ty + r * 0.75f)
            c.drawRoundRect(Ck.rect, r * 0.7f, r * 0.7f, Ck.stroke)
        } else {
            c.save()
            c.rotate(t * 60f, tx, ty)
            c.drawCircle(tx, ty, r, Ck.stroke)
            c.restore()
        }
        Ck.stroke.pathEffect = null
    }
    Ck.finger(c, fx, fy, h * 0.06f, contact)

    // Throttle / button-held meter, top centre.
    val mx = w / 2f
    val my = h * 0.1f
    val mw = h * 0.5f
    val mh = h * 0.045f
    Ck.card(c, mx - mw / 2f - mh * 1.6f, my - mh * 1.1f, mx + mw / 2f + mh * 0.6f, my + mh * 1.1f, mh * 1.1f)
    if (shoulder) {
        Ck.label(c, "R", mx - mw / 2f - mh * 0.55f, my, mh * 1.2f, Ck.INK)
    } else {
        Ck.glyph(c, Ck.CROSS, mx - mw / 2f - mh * 0.55f, my, mh * 0.9f, Ck.GLYPH[Ck.CROSS], 1f)
    }
    Ck.rect.set(mx - mw / 2f + mh * 0.4f, my - mh * 0.4f, mx + mw / 2f, my + mh * 0.4f)
    Ck.fill.color = 0x33FFFFFF
    c.drawRoundRect(Ck.rect, mh * 0.4f, mh * 0.4f, Ck.fill)
    Ck.rect.right = Ck.rect.left + (Ck.rect.width()) * held
    Ck.fill.color = if (latched > 0f) Ck.AMBER else Ck.TEAL
    if (held > 0.01f) c.drawRoundRect(Ck.rect, mh * 0.4f, mh * 0.4f, Ck.fill)
}

/**
 * Stick toggle: tapping the button between Select and Start turns the chosen stick into a D-pad.
 * The left side shows the Left stick option, the right side the Right stick option.
 */
internal val stickToggleDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    look.reset()
    look.alpha = 0.9f
    val cycle = 4.4f
    val p = Ck.frac(t / cycle) * cycle
    val tap1 = Ck.window(p, 0.5f, 0.8f, 0.06f)
    val tap2 = Ck.window(p, 3.5f, 3.8f, 0.06f)
    look.toggle = maxOf(tap1, tap2, 0.35f)
    val morph = Ck.ease((p - 0.75f) / 0.4f) * (1f - Ck.ease((p - 3.75f) / 0.4f))
    // The stick that stays a stick keeps moving under the other thumb.
    // The right stick is optional on the PSP layout; it is shown when it is the one being toggled.
    look.rightStick = after
    if (after) {
        look.rightDpad = morph
        look.lx = 0.6f * sin(t * 1.4f); look.ly = -0.4f * cos(t * 1.1f); look.lActive = 0.6f
    } else {
        look.leftDpad = morph
        look.rx = 0.6f * sin(t * 1.4f); look.ry = -0.4f * cos(t * 1.1f); look.rActive = 0.6f
    }
    look.layout(w, h)
    drawOverlay(c, w, h, look)
    val near = Ck.window(p, 0.2f, 1.2f, 0.2f) + Ck.window(p, 3.2f, 4.2f, 0.2f)
    if (near > 0f) Ck.finger(c, w / 2f, look.selectY, h * 0.055f, maxOf(tap1, tap2))
    // The D-pad's directions blink as the thumb uses it.
    if (morph > 0.95f) {
        val dir = ((p - 1.2f) / 0.5f).toInt().coerceAtLeast(0) % 4
        val x = if (after) look.rsX else look.lsX
        val y = if (after) look.rsY else look.lsY
        Ck.dpad(c, x, y, look.stickR, 0.9f, dir, Ck.window(Ck.frac((p - 1.2f) / 0.5f), 0.1f, 0.7f, 0.1f))
    }
}

/** Touch drag as a stick: a drag on empty screen drives a ghost stick that turns the camera. */
internal class ScreenDragDrawer(
    private val right: Boolean,
    private val gainBefore: Float,
    private val gainAfter: Float
) : PreviewDrawer {
    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = false)
        val cycle = 4.2f
        val p = Ck.frac(t / cycle) * cycle
        val contact = Ck.window(p, 0.35f, 3.6f, 0.12f)
        val phase = ((p - 0.5f) / 2.9f).coerceIn(0f, 1f) * 2f * Math.PI.toFloat()
        val drag = sin(phase) * contact
        val gain = if (after) gainAfter else gainBefore
        val knob = (drag * gain).coerceIn(-1f, 1f)
        // Camera turn integrates the stick: it swings out and back over one cycle.
        val cam = if (gain > 0f) (1f - cos(phase)) * 0.5f * w * 0.07f * gain.coerceAtMost(1.6f) * (if (right) 1f else 0.7f) else 0f
        sceneCam(c, scene, w, h, t, cam)
        look.reset()
        look.alpha = 0.45f
        look.layout(w, h)
        drawOverlay(c, w, h, look)

        val ox = if (right) w * 0.68f else w * 0.3f
        val oy = h * 0.4f
        val reach = h * 0.16f
        val fx = ox + drag * reach
        if (gain > 0f && contact > 0.02f) {
            val r = h * 0.13f
            Ck.stick(c, ox, oy, r, knob, 0f, 0.75f * contact, active = contact)
        }
        // Drag trail.
        if (contact > 0.02f) {
            Ck.stroke.color = Ck.alpha(Ck.WHITE, 0.35f * contact)
            Ck.stroke.strokeWidth = 3f * Ck.d
            c.drawLine(ox, oy, fx, oy, Ck.stroke)
        }
        Ck.finger(c, fx, oy, h * 0.065f, contact)
        if (gain <= 0f && contact > 0.3f) Ck.ban(c, ox, oy - h * 0.17f, h * 0.045f, Ck.RED, contact)
    }
}

/** Gyro: the phone's tilt moves the aim; [gains] give how far, [jitter] adds hand shake and [smooth] filters it. */
internal class GyroDrawer(
    private val gainBefore: Float,
    private val gainAfter: Float,
    private val jitter: Boolean,
    private val smoothBefore: Float = 0f,
    private val smoothAfter: Float = 0f
) : PreviewDrawer {
    private fun angle(t: Float): Float = 14f * sin(t * 1.1f)
    private fun shake(t: Float): Float = if (jitter) 2.6f * (sin(t * 23f) + 0.7f * sin(t * 37f + 1f)) else 0f

    /** Aim angle after smoothing: a filter of strength [k] removes shake and lags a little. */
    private fun aim(t: Float, k: Float): Float = angle(t - 0.1f * k) + shake(t) * (1f - k)

    override fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float) {
        Ck.begin(c, w, h, density, panel = false)
        val gain = if (after) gainAfter else gainBefore
        val k = if (after) smoothAfter else smoothBefore
        val perDeg = w * 0.018f * gain
        val a = aim(t, k)
        sceneCam(c, scene, w, h, t, a * perDeg * 0.35f)
        val cx = w / 2f + a * perDeg * 0.65f
        val cy = h * 0.45f
        if (jitter) {
            // Recent aim path, to show how steady it is.
            Ck.path.reset()
            for (i in 0..14) {
                val ti = t - i * 0.03f
                val x = w / 2f + aim(ti, k) * perDeg * 0.65f
                val y = cy + shake(ti * 1.3f) * (1f - k) * h * 0.006f
                if (i == 0) Ck.path.moveTo(x, y) else Ck.path.lineTo(x, y)
            }
            Ck.stroke.color = Ck.alpha(Ck.AMBER, 0.6f)
            Ck.stroke.strokeWidth = 2f * Ck.d
            c.drawPath(Ck.path, Ck.stroke)
        }
        val cyAim = if (jitter) cy + shake(t * 1.3f) * (1f - k) * h * 0.006f else cy
        Ck.reticle(c, cx, cyAim, h * 0.09f, if (gain > 0f) Ck.TEAL else Ck.MUTED, 1f)

        // The phone in the top corner (clear of the game's HUD at the bottom), tilting with the hand.
        val px = w * 0.16f
        val py = h * 0.24f
        val save = Ck.phoneBegin(c, px, py, h * 0.36f, h * 0.19f, angle(t) + shake(t))
        Ck.miniGame(c, Ck.screen, 0.9f)
        c.restoreToCount(save)
        Ck.stroke.color = Ck.alpha(Ck.WHITE, 0.45f)
        Ck.stroke.strokeWidth = 1.6f * Ck.d
        Ck.rect.set(px - h * 0.24f, py - h * 0.24f, px + h * 0.24f, py + h * 0.24f)
        c.drawArc(Ck.rect, 50f, 80f, false, Ck.stroke)
        if (gain <= 0f) Ck.ban(c, px + h * 0.2f, py + h * 0.14f, h * 0.04f)
    }
}

/** GunCon2 on a USB port: with the gun attached, each trigger pull fires and hits where it points. */
internal val gunConDrawer = PreviewDrawer { c, w, h, t, after, scene, density ->
    Ck.begin(c, w, h, density, panel = false)
    scene.draw(c, w, h, t, sceneOpts)
    val ax = w * (0.45f + 0.15f * sin(t * 0.8f))
    val ay = h * (0.4f + 0.08f * sin(t * 1.3f))
    val shot = Ck.frac(t / 1.3f)
    val pull = Ck.window(shot, 0f, 0.2f, 0.06f)
    // The gun, bottom right, pointing at the aim point.
    val gx = w * 0.86f
    val gy = h * 0.8f
    val ang = Math.toDegrees(kotlin.math.atan2((ay - gy).toDouble(), (ax - gx).toDouble())).toFloat()
    val s = h * 0.24f
    c.save()
    c.translate(gx, gy)
    c.rotate(ang + 180f)
    drawGun(c, s, pull)
    c.restore()
    if (after) {
        Ck.reticle(c, ax, ay, h * 0.05f, Ck.WHITE, 0.6f)
        if (shot < 0.3f) {
            val k = shot / 0.3f
            Ck.glow(c, ax, ay, h * 0.05f * (1f + k), Ck.GOLD, 1f - k)
            Ck.stroke.color = Ck.alpha(Ck.GOLD, 1f - k)
            Ck.stroke.strokeWidth = 2.2f * Ck.d
            for (i in 0 until 6) {
                val r = Math.toRadians((i * 60 + 15).toDouble())
                val r1 = h * (0.03f + 0.08f * k)
                val r2 = r1 + h * 0.03f
                c.drawLine(ax + cos(r).toFloat() * r1, ay + sin(r).toFloat() * r1, ax + cos(r).toFloat() * r2, ay + sin(r).toFloat() * r2, Ck.stroke)
            }
            // Muzzle flash at the barrel tip.
            val tipR = Math.toRadians(ang.toDouble())
            Ck.glow(c, gx + cos(tipR).toFloat() * s * 1.05f, gy + sin(tipR).toFloat() * s * 1.05f, h * 0.035f, Ck.GOLD, 1f - k)
        }
    }
    // USB port chip, top left: plugged in or empty.
    val ux = h * 0.14f
    val uy = h * 0.13f
    Ck.card(c, ux - h * 0.09f, uy - h * 0.065f, ux + h * 0.12f, uy + h * 0.065f, h * 0.03f)
    Ck.icon(c, Ck.ICON_USB, ux - h * 0.03f, uy, h * 0.055f, if (after) Ck.TEAL else Ck.MUTED)
    if (after) Ck.check(c, ux + h * 0.06f, uy, h * 0.03f) else Ck.ban(c, ux + h * 0.06f, uy, h * 0.032f)
}

/** A chunky light-gun silhouette pointing along -x from the origin, [s] = barrel length. */
private fun drawGun(c: Canvas, s: Float, pull: Float) {
    val p = Ck.path
    p.reset()
    p.moveTo(s * 0.42f, -s * 0.22f)
    p.lineTo(-s * 0.98f, -s * 0.2f)
    p.quadTo(-s * 1.08f, -s * 0.08f, -s * 0.98f, s * 0.06f)
    p.lineTo(-s * 0.05f, s * 0.08f)
    p.lineTo(-s * 0.02f, s * 0.82f)
    p.quadTo(s * 0.18f, s * 0.9f, s * 0.38f, s * 0.8f)
    p.lineTo(s * 0.44f, s * 0.08f)
    p.close()
    Ck.fill.color = 0xFF2C3440.toInt()
    c.drawPath(p, Ck.fill)
    Ck.stroke.color = 0xFF6D7A8E.toInt()
    Ck.stroke.strokeWidth = 1.4f * Ck.d
    c.drawPath(p, Ck.stroke)
    // Blue stripe along the barrel and the sight on top.
    Ck.fill.color = Ck.BLUE
    Ck.rect.set(-s * 0.9f, -s * 0.12f, -s * 0.2f, -s * 0.06f)
    c.drawRect(Ck.rect, Ck.fill)
    Ck.fill.color = 0xFF2C3440.toInt()
    Ck.rect.set(-s * 0.1f, -s * 0.32f, s * 0.12f, -s * 0.2f)
    c.drawRoundRect(Ck.rect, s * 0.03f, s * 0.03f, Ck.fill)
    // Trigger guard and the trigger.
    Ck.rect.set(-s * 0.42f, -s * 0.12f, -s * 0.02f, s * 0.36f)
    c.drawArc(Ck.rect, 90f, 90f, false, Ck.stroke)
    Ck.stroke.color = 0xFF9AA6B8.toInt()
    Ck.stroke.strokeWidth = s * 0.05f
    c.drawLine(-s * 0.2f + pull * s * 0.08f, s * 0.1f, -s * 0.16f + pull * s * 0.08f, s * 0.26f, Ck.stroke)
}
