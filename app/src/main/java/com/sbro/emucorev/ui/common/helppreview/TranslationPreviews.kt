// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Canvas
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.GREEN
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.TEAL
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.alpha
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.ease
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.frac
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.glow
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.label
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.line
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.mix
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rr
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.rrStroke
import com.sbro.emucorev.ui.common.helppreview.AudioAppKit.smooth

private val trScene = SceneOptions()
private val GREETINGS = listOf("Привіт, друже!", "¡Hola, amigo!", "Salut, mon ami !", "やあ、友よ！", "안녕, 친구!", "Hallo, mein Freund!", "Cześć, przyjacielu!")
private const val ORIGINAL = "Hello, my friend!"

/** The line a character of the game says, in a box at the lower edge. */
private fun dialogueBox(c: Canvas, w: Float, h: Float, text: String, light: Float) {
    val top = h * 0.66f
    rr(c, w * 0.06f, top, w * 0.94f, h * 0.92f, h * 0.05f, 0xE60C1220.toInt())
    rrStroke(c, w * 0.06f, top, w * 0.94f, h * 0.92f, h * 0.05f, mix(0xFF8FA3C4.toInt(), TEAL, light), AudioAppKit.dp * 1.4f)
    label(c, text, w / 2f, h * 0.79f, h * 0.1f, 0xFFFFFFFF.toInt())
}

/** The same scene: the text of the game, and the text a translation lays over it, one language after another. */
private val translatedGame = PreviewDrawer { c, w, h, t, after, scene, d ->
    Ck.begin(c, w, h, d, panel = false)
    AudioAppKit.dp = d
    scene.draw(c, w, h, t, trScene)
    val step = t / 1.8f
    val fresh = 1f - smooth(0f, 0.35f, frac(step))
    dialogueBox(c, w, h, if (after) GREETINGS[step.toInt() % GREETINGS.size] else ORIGINAL, if (after) 0.6f + 0.4f * fresh else 0f)
}

private fun archive(c: Canvas, x: Float, y: Float, s: Float, a: Float) {
    if (a <= 0.01f) return
    rr(c, x - s * 0.4f, y - s * 0.5f, x + s * 0.4f, y + s * 0.5f, s * 0.08f, alpha(0xFFFFC65C.toInt(), a))
    for (i in 0 until 4) line(c, x - s * 0.06f, y - s * 0.4f + i * s * 0.14f, x + s * 0.06f, y - s * 0.4f + i * s * 0.14f, alpha(0xFF6B4A12.toInt(), a), s * 0.05f)
    label(c, "ZIP", x, y + s * 0.28f, s * 0.24f, alpha(0xFF3D2A08.toInt(), a))
}

/** Left: the archive comes from the page of its authors. Right: it goes into the game, whose text changes. */
private val downloadThenInstall = PreviewDrawer { c, w, h, t, second, _, d ->
    Ck.begin(c, w, h, d, panel = true)
    AudioAppKit.dp = d
    val p = frac(t / 3.2f)
    val go = ease(smooth(0.12f, 0.6f, p))
    val done = smooth(0.6f, 0.72f, p) * (1f - smooth(0.94f, 1f, p))
    val s = h * 0.3f
    if (!second) {
        rr(c, w * 0.12f, h * 0.1f, w * 0.88f, h * 0.5f, h * 0.04f, 0xFF1B2636.toInt())
        rrStroke(c, w * 0.12f, h * 0.1f, w * 0.88f, h * 0.5f, h * 0.04f, 0xFF3A4A62.toInt(), d)
        line(c, w * 0.12f, h * 0.19f, w * 0.88f, h * 0.19f, 0xFF3A4A62.toInt(), d)
        for (i in 0 until 3) rr(c, w * 0.18f, h * (0.25f + i * 0.08f), w * (0.6f - i * 0.1f), h * (0.28f + i * 0.08f), h * 0.015f, 0xFF52637C.toInt())
        val tray = mix(0xFF52637C.toInt(), GREEN, done)
        line(c, w * 0.32f, h * 0.76f, w * 0.32f, h * 0.9f, tray, d * 3f)
        line(c, w * 0.68f, h * 0.76f, w * 0.68f, h * 0.9f, tray, d * 3f)
        line(c, w * 0.32f, h * 0.9f, w * 0.68f, h * 0.9f, tray, d * 3f)
        archive(c, w / 2f, h * (0.34f + 0.36f * go), s, 1f - smooth(0.94f, 1f, p))
    } else {
        val x = w * 0.5f
        val y = h * 0.66f
        if (done > 0.01f) glow(c, x, y, h * 0.42f, GREEN, done * 0.8f)
        rr(c, x - w * 0.34f, y - h * 0.22f, x + w * 0.34f, y + h * 0.22f, h * 0.05f, 0xFF16202E.toInt())
        rrStroke(c, x - w * 0.34f, y - h * 0.22f, x + w * 0.34f, y + h * 0.22f, h * 0.05f, mix(0xFF4A5B75.toInt(), GREEN, done), d * 1.6f)
        archive(c, x, h * (0.2f + 0.46f * go), s * (1f - 0.55f * go), 1f - smooth(0.52f, 0.62f, p))
        label(c, if (done > 0.5f) "Привіт!" else "Hello!", x, y, h * 0.13f, alpha(0xFFFFFFFF.toInt(), if (p < 0.6f) 1f - 0.8f * smooth(0.35f, 0.55f, p) else 1f))
    }
}

internal val translationPreviews: List<Pair<Int, CustomPreview>> by lazy {
    listOf(
        R.string.translations_hint to CustomPreview(translatedGame, usesScene = true, layout = PreviewLayout.SideBySide),
        R.string.translations_steps to CustomPreview(
            downloadThenInstall, layout = PreviewLayout.SideBySide, labels = R.string.translations_page to R.string.translations_install
        )
    )
}
