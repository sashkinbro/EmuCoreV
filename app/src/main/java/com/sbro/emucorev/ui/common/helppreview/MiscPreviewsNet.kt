// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import com.sbro.emucorev.R
import kotlin.math.cos
import kotlin.math.sin

/*
 * Network help previews (PS2 Online, Local Link and the advanced DNS options). Each one is a small network
 * diagram on the dark panel: the emulated PS2, the phone it runs on, and where its packets go.
 */

internal val miscNetPreviews: List<Pair<Int, CustomPreview>> by lazy {
    val side = PreviewLayout.SideBySide
    listOf()
}

private const val NET_PI = 3.1415927f

/** Online players orbiting a lit globe. */
private fun liveGlobe(c: Canvas, x: Float, y: Float, r: Float, t: Float, lit: Float) {
    if (lit > 0f) Ck.glow(c, x, y, r, Ck.TEAL, lit * 0.6f)
    MiscKit.globe(c, x, y, r, Ck.mixColor(Ck.MUTED, Ck.TEAL, lit), 0.55f + 0.45f * lit)
    if (lit <= 0f) return
    for (i in 0 until 3) {
        val a = t * 0.9f + i * NET_PI * 2f / 3f
        val px = x + cos(a) * r * 1.3f
        val py = y + sin(a) * r * 0.5f
        MiscKit.dot(c, px, py, r * 0.11f, Ck.alpha(Ck.GLYPH[i], lit))
    }
}

/** Networking on: the emulated PS2's network adapter reaches the internet through the phone's sockets. */
private val netEnableDrawer = PreviewDrawer { c, w, h, t, after, _, d ->
    Ck.begin(c, w, h, d, panel = true)
    val u = h / 100f
    val px = w * 0.25f
    val py = h * 0.5f
    val ph = h * 0.84f
    MiscKit.phone(c, px, py, ph)
    val s = Ck.screen
    val cx = s.centerX()
    val cy = s.centerY() - u * 10f
    val half = s.width() * 0.4f
    MiscKit.console(c, cx, cy, half, if (after) Ck.GREEN else Ck.RED)
    Ck.tag(c, "DEV9", cx, cy + u * 16f, u * 5.5f, if (after) Ck.TEAL else Ck.MUTED)
    // The network cable from the console's port out of the phone.
    val portX = cx + half
    val edge = px + ph * 0.26f
    val gx = w * 0.8f
    val gr = u * 20f
    MiscKit.link(c, portX, cy, edge, py, after)
    MiscKit.link(c, edge, py, gx - gr - u * 3f, py, after)
    if (after) {
        MiscKit.stream(c, edge, py - u * 3f, gx - gr - u * 3f, py - u * 3f, t, u * 2.6f, Ck.TEAL)
        MiscKit.stream(c, gx - gr - u * 3f, py + u * 3f, edge, py + u * 3f, t + 0.4f, u * 2.6f, Ck.AMBER)
        liveGlobe(c, gx, py, gr, t, 1f)
        Ck.check(c, gx + gr * 0.8f, py - gr * 0.8f, u * 5.5f, Ck.GREEN)
    } else {
        liveGlobe(c, gx, py, gr, t, 0f)
        Ck.ban(c, (edge + gx - gr) / 2f, py, u * 8f, Ck.RED)
    }
}

/** The three ways out of the phone, top to bottom: Wi-Fi, VPN, mobile data. */
private fun laneIcon(c: Canvas, i: Int, x: Float, y: Float, s: Float, color: Int) {
    when (i) {
        0 -> MiscKit.wifi(c, x, y, s, color)
        1 -> MiscKit.shield(c, x, y, s, color)
        else -> MiscKit.cellBars(c, x, y, s, color)
    }
}

/**
 * Network adapter: Auto lets the core pick a reachable interface (it scans and settles on Wi-Fi); choosing
 * one, here VPN, sends the PS2's packets through exactly that interface.
 */
private val netAdapterDrawer = PreviewDrawer { c, w, h, t, after, _, d ->
    Ck.begin(c, w, h, d, panel = true)
    val u = h / 100f
    val p = Ck.frac(t / 4f)
    val px = w * 0.13f
    val py = h * 0.5f
    val ph = h * 0.72f
    MiscKit.phone(c, px, py, ph)
    val s = Ck.screen
    MiscKit.console(c, s.centerX(), s.centerY(), s.width() * 0.42f, Ck.GREEN)
    val out = px + ph * 0.26f + u * 2f
    val ix = w * 0.5f
    val gx = w * 0.86f
    val gr = u * 15f
    val ys = floatArrayOf(h * 0.19f, h * 0.5f, h * 0.81f)
    val scanning = !after && p < 0.3f
    val chosen = if (after) 1 else if (scanning) ((p / 0.1f).toInt() % 3) else 0
    val flow = if (after) 1f else MiscKit.span(p, 0.3f, 0.36f)
    for (i in 0 until 3) {
        val y = ys[i]
        val pick = i == chosen
        val live = pick && !scanning
        MiscKit.link(c, out, py, ix - u * 11f, y, live)
        MiscKit.link(c, ix + u * 11f, y, gx - gr, py, live)
        val col = if (pick) (if (scanning) Ck.AMBER else Ck.TEAL) else Ck.MUTED
        if (pick) Ck.glow(c, ix, y, u * 10f, col, if (scanning) 0.5f else 0.8f)
        MiscKit.dot(c, ix, y, u * 11f, 0xEE0E151F.toInt())
        MiscKit.ring(c, ix, y, u * 11f, Ck.alpha(col, if (pick) 1f else 0.5f), 1.6f * d)
        laneIcon(c, i, ix, y, u * 12f, Ck.alpha(col, if (pick) 1f else 0.6f))
        if (live) {
            MiscKit.stream(c, out, py, ix - u * 11f, y, t, u * 2.4f, Ck.TEAL, n = 2, a = flow)
            MiscKit.stream(c, ix + u * 11f, y, gx - gr, py, t + 0.5f, u * 2.4f, Ck.TEAL, n = 2, a = flow)
        }
    }
    if (scanning) {
        // Auto looks for a reachable interface: a ring sweeps around the one being tried.
        Ck.stroke.color = Ck.AMBER
        Ck.stroke.strokeWidth = 2f * d
        MiscKit.box.set(ix - u * 14f, ys[chosen] - u * 14f, ix + u * 14f, ys[chosen] + u * 14f)
        c.drawArc(MiscKit.box, t * 540f, 110f, false, Ck.stroke)
    } else {
        Ck.check(c, ix + u * 9f, ys[chosen] - u * 9f, u * 4.5f, Ck.GREEN, if (after) 1f else flow)
    }
    liveGlobe(c, gx, py, gr, t, if (after) 1f else flow)
}

/**
 * DNS preset: the game asks for its server's address. The system DNS still points at the official server,
 * long switched off; the revival server's DNS (PSRewired) answers with the revival server, which is alive.
 */
private val netDnsPresetDrawer = PreviewDrawer { c, w, h, t, after, _, d ->
    Ck.begin(c, w, h, d, panel = true)
    val u = h / 100f
    val p = Ck.frac(t / 4.4f)
    val reset = 1f - MiscKit.span(p, 0.92f, 0.99f)
    val cx = w * 0.14f
    val cy = h * 0.62f
    val cs = u * 15f
    val dx = w * 0.45f
    val dy = h * 0.2f
    val sx = w * 0.85f
    val oy = h * 0.3f
    val ry = h * 0.76f
    val ty = if (after) ry else oy
    val q1 = MiscKit.span(p, 0.02f, 0.2f)
    val q2 = MiscKit.span(p, 0.24f, 0.42f)
    val q3 = MiscKit.span(p, 0.46f, 0.62f)
    val res = MiscKit.span(p, 0.62f, 0.68f) * reset
    val answer = if (after) Ck.TEAL else Ck.MUTED
    // Links.
    MiscKit.link(c, cx + cs * 0.4f, cy - cs * 0.3f, dx - u * 18f, dy, q1 > 0f && q2 < 1f && reset > 0.5f, Ck.AMBER)
    MiscKit.link(c, cx + cs, cy, sx - u * 14f, oy, false)
    MiscKit.link(c, cx + cs, cy, sx - u * 14f, ry, false)
    if (q3 > 0f) {
        val good = after
        val col = if (good) Ck.TEAL else Ck.RED
        if (good || res <= 0f) MiscKit.link(c, cx + cs, cy, sx - u * 14f, ty, true, col, reset)
    }
    // The DNS server card.
    val stripe = if (after) Ck.TEAL else Ck.BLUE
    Ck.card(c, dx - u * 18f, dy - u * 11f, dx + u * 18f, dy + u * 11f, u * 3f, rim = stripe)
    MiscKit.rr(c, dx - u * 18f, dy - u * 11f, dx - u * 14f, dy + u * 11f, u * 2f, stripe)
    Ck.label(c, "DNS", dx + u * 2f, dy, u * 9f, Ck.INK)
    // Servers: the official one (switched off) and the revival one.
    MiscKit.server(c, sx, oy, u * 22f, Ck.MUTED, false, t, 0.85f)
    MiscKit.server(c, sx, ry, u * 22f, Ck.TEAL, true, t)
    Ck.icon(c, Ck.ICON_LOAD, sx + u * 16f, ry - u * 12f, u * 4f, Ck.TEAL)
    MiscKit.console(c, cx, cy, cs, Ck.GREEN)
    // The question, the answer, then the connection.
    MiscKit.note(c, cx + cs * 0.4f, cy - cs * 0.3f, dx - u * 18f, dy, q1, "?", u * 7f, Ck.AMBER, Ck.window(p, 0.02f, 0.22f, 0.03f))
    MiscKit.note(c, dx - u * 18f, dy, cx + cs * 0.4f, cy - cs * 0.3f, q2, "IP", u * 6.5f, answer, Ck.window(p, 0.24f, 0.44f, 0.03f))
    if (q3 > 0f && q3 < 1f) MiscKit.packet(c, cx + cs, cy, sx - u * 14f, ty, q3, u * 3f, if (after) Ck.TEAL else Ck.INK)
    if (res > 0f) {
        if (after) {
            MiscKit.stream(c, sx - u * 14f, ty + u * 3f, cx + cs, cy + u * 3f, t, u * 2.4f, Ck.AMBER, n = 2, a = res)
            Ck.check(c, sx - u * 16f, ty - u * 12f, u * 5.5f, Ck.GREEN, res)
        } else {
            Ck.ban(c, sx, oy, u * 9f, Ck.RED, res)
        }
    }
}

/**
 * DNS mode: Auto hands the PS2 Android's DNS address (DHCP) and the PS2 asks that server directly; Internal
 * answers the PS2 inside EmuCoreX, from its host mappings or by asking Android.
 */
private val netDnsModeDrawer = PreviewDrawer { c, w, h, t, after, _, d ->
    Ck.begin(c, w, h, d, panel = true)
    val u = h / 100f
    val p = Ck.frac(t / 4.4f)
    val cx = w * 0.13f
    val cy = h * 0.6f
    val cs = u * 14f
    val px = w * 0.5f
    val py = h * 0.5f
    val ph = h * 0.8f
    val sx = w * 0.87f
    val sy = h * 0.55f
    MiscKit.phone(c, px, py, ph)
    val s = Ck.screen
    val pl = px - ph * 0.26f
    val pr = px + ph * 0.26f
    // Android's DNS server.
    MiscKit.server(c, sx, sy, u * 22f, Ck.BLUE, true, t)
    Ck.label(c, "DNS", sx, sy - u * 22f, u * 8f, Ck.BLUE)
    MiscKit.console(c, cx, cy, cs, Ck.GREEN)
    val cOut = cx + cs
    if (!after) {
        // The phone only shows the DNS address it hands out over DHCP.
        Ck.label(c, "DHCP", s.centerX(), s.top + u * 10f, u * 6f, Ck.MUTED)
        MiscKit.dot(c, s.centerX(), s.centerY(), u * 6f, Ck.alpha(Ck.BLUE, 0.25f))
        Ck.label(c, "DNS", s.centerX(), s.centerY(), u * 5.5f, Ck.BLUE)
        val a1 = MiscKit.span(p, 0.02f, 0.22f)
        val a2 = MiscKit.span(p, 0.28f, 0.56f)
        val a3 = MiscKit.span(p, 0.6f, 0.86f)
        MiscKit.link(c, cOut, cy, pl, cy, false)
        // The PS2's question goes past the core straight to the server.
        Ck.stroke.pathEffect = Ck.dashed()
        MiscKit.line(c, cOut, cy - u * 14f, sx - u * 14f, cy - u * 14f, Ck.alpha(Ck.TEAL, 0.55f), 1.6f * d)
        Ck.stroke.pathEffect = null
        MiscKit.note(c, pl, cy, cOut, cy, a1, "DNS", u * 5.5f, Ck.BLUE, Ck.window(p, 0.02f, 0.24f, 0.03f))
        MiscKit.note(c, cOut, cy - u * 14f, sx - u * 14f, cy - u * 14f, a2, "?", u * 6.5f, Ck.AMBER, Ck.window(p, 0.28f, 0.58f, 0.03f))
        MiscKit.note(c, sx - u * 14f, cy - u * 14f, cOut, cy - u * 14f, a3, "IP", u * 6f, Ck.TEAL, Ck.window(p, 0.6f, 0.88f, 0.03f))
    } else {
        // The core answers: its host mappings first, Android's resolver for the rest.
        val look = Ck.window(p, 0.2f, 0.62f, 0.04f)
        for (i in 0 until 3) {
            val y = s.centerY() + (i - 1) * u * 13f
            val hit = i == 1 && look > 0f
            if (hit) MiscKit.rr(c, s.left + u * 2f, y - u * 4f, s.right - u * 2f, y + u * 4f, u * 2f, Ck.alpha(Ck.AMBER, 0.3f * look))
            MiscKit.line(c, s.left + u * 5f, y, s.centerX() - u * 3f, y, Ck.alpha(Ck.WHITE, 0.45f), u * 1.4f)
            Ck.arrowHead(c, s.centerX(), y, u * 1.8f, 0f, Ck.alpha(Ck.WHITE, 0.5f))
            MiscKit.line(c, s.centerX() + u * 3f, y, s.right - u * 5f, y, Ck.alpha(if (hit) Ck.AMBER else Ck.TEAL, 0.7f), u * 1.4f)
        }
        val b1 = MiscKit.span(p, 0.04f, 0.2f)
        val b2 = MiscKit.span(p, 0.3f, 0.44f)
        val b3 = MiscKit.span(p, 0.44f, 0.58f)
        val b4 = MiscKit.span(p, 0.62f, 0.82f)
        MiscKit.link(c, cOut, cy, pl, cy, true)
        MiscKit.link(c, pr, sy, sx - u * 14f, sy, Ck.window(p, 0.28f, 0.6f, 0.03f) > 0.5f, Ck.BLUE)
        MiscKit.note(c, cOut, cy, pl, cy, b1, "?", u * 6.5f, Ck.AMBER, Ck.window(p, 0.04f, 0.22f, 0.03f))
        MiscKit.packet(c, pr, sy, sx - u * 14f, sy, b2, u * 2.6f, Ck.AMBER, Ck.window(p, 0.3f, 0.46f, 0.03f))
        MiscKit.packet(c, sx - u * 14f, sy, pr, sy, b3, u * 2.6f, Ck.BLUE, Ck.window(p, 0.44f, 0.6f, 0.03f))
        MiscKit.note(c, pl, cy, cOut, cy, b4, "IP", u * 6f, Ck.TEAL, Ck.window(p, 0.62f, 0.84f, 0.03f))
    }
}

/** A small portrait phone with the game on it and a player number. */
private fun playerPhone(c: Canvas, x: Float, y: Float, ph: Float, n: Int, t: Float) {
    MiscKit.phone(c, x, y, ph)
    MiscKit.game(c, Ck.screen, t + n * 1.7f, 1f, ph * 0.04f)
    Ck.badge(c, x, Ck.screen.bottom - ph * 0.14f, ph * 0.1f, n, if (n == 1) Ck.TEAL else Ck.AMBER)
}

/**
 * Network mode: Online plays through internet servers (each phone talks to the globe); Local Link joins two
 * phones on the same Wi-Fi or hotspot into a private PS2 LAN, no internet needed.
 */
private val netModeDrawer = PreviewDrawer { c, w, h, t, after, _, d ->
    Ck.begin(c, w, h, d, panel = true)
    val u = h / 100f
    val ph = h * 0.5f
    val ax = w * 0.2f
    val bx = w * 0.8f
    val py = h * 0.68f
    val gx = w * 0.5f
    val gy = h * 0.22f
    val gr = u * 15f
    val top = py - ph / 2f
    if (!after) {
        MiscKit.link(c, ax, top, gx - gr * 0.8f, gy + gr * 0.5f, true)
        MiscKit.link(c, bx, top, gx + gr * 0.8f, gy + gr * 0.5f, true)
        MiscKit.stream(c, ax, top, gx - gr * 0.8f, gy + gr * 0.5f, t, u * 2.4f, Ck.TEAL, n = 2)
        MiscKit.stream(c, gx + gr * 0.8f, gy + gr * 0.5f, bx, top, t + 0.3f, u * 2.4f, Ck.AMBER, n = 2)
        liveGlobe(c, gx, gy, gr, t, 1f)
    } else {
        // No internet: the globe stays out of it.
        liveGlobe(c, gx, gy, gr, t, 0f)
        Ck.ban(c, gx + gr * 0.8f, gy - gr * 0.6f, u * 5f, Ck.MUTED)
        val ry = py
        MiscKit.link(c, ax + ph * 0.26f, ry, gx - u * 12f, ry, true)
        MiscKit.link(c, gx + u * 12f, ry, bx - ph * 0.26f, ry, true)
        MiscKit.stream(c, ax + ph * 0.26f, ry - u * 2.5f, gx - u * 12f, ry - u * 2.5f, t, u * 2.4f, Ck.TEAL, n = 2, speed = 0.8f)
        MiscKit.stream(c, gx + u * 12f, ry - u * 2.5f, bx - ph * 0.26f, ry - u * 2.5f, t, u * 2.4f, Ck.TEAL, n = 2, speed = 0.8f)
        MiscKit.stream(c, bx - ph * 0.26f, ry + u * 2.5f, gx + u * 12f, ry + u * 2.5f, t + 0.3f, u * 2.4f, Ck.AMBER, n = 2, speed = 0.8f)
        MiscKit.stream(c, gx - u * 12f, ry + u * 2.5f, ax + ph * 0.26f, ry + u * 2.5f, t + 0.3f, u * 2.4f, Ck.AMBER, n = 2, speed = 0.8f)
        Ck.glow(c, gx, ry, u * 11f, Ck.TEAL, 0.6f)
        MiscKit.dot(c, gx, ry, u * 12f, 0xEE0E151F.toInt())
        MiscKit.ring(c, gx, ry, u * 12f, Ck.TEAL, 1.6f * d)
        MiscKit.wifi(c, gx, ry - u * 1f, u * 13f, Ck.TEAL)
        Ck.tag(c, "LAN", gx, ry + u * 20f, u * 6f, Ck.TEAL)
    }
    playerPhone(c, ax, py, ph, 1, t)
    playerPhone(c, bx, py, ph, 2, t)
}
