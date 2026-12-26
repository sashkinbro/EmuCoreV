// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Paint
import kotlin.math.max
import kotlin.math.min

/**
 * The tone help diagrams are drawn in. The diagrams were drawn for a dark panel; in a light theme (any theme
 * whose background is light, custom ones too) the panel sets [light] while it draws a diagram, and the
 * diagram kits' [TonedPaint]s turn each colour as it is set: dark panels become pale ones, white lines and
 * text become slate, bright accents get a little deeper so they still read on a light stage. Previews that
 * show the game picture keep it as it is, and so do the game scenes drawn inside screens (they use their
 * own paints). Drawing happens on the main thread, one preview at a time.
 */
internal object PreviewTone {
    @JvmStatic
    var light: Boolean = false

    /** Light stage, top and bottom: a cool, soft grey that white panels stand out on. */
    const val STAGE_TOP = 0xFFF3F6FA.toInt()
    const val STAGE_BOTTOM = 0xFFDFE6EE.toInt()

    /** [color] as it should look in the current tone. */
    @JvmStatic
    fun map(color: Int): Int {
        if (!light) return color
        val a = color ushr 24
        val r = (color shr 16) and 0xFF
        val g = (color shr 8) and 0xFF
        val b = color and 0xFF
        // Pure black with alpha is a shadow or a dim layer: it works on a light stage as it is.
        if (r == 0 && g == 0 && b == 0) return color
        val hi = max(r, max(g, b))
        val lo = min(r, min(g, b))
        val sat = if (hi == 0) 0f else (hi - lo) / hi.toFloat()
        val lum = (0.2126f * r + 0.7152f * g + 0.0722f * b) / 255f
        return if (sat < 0.38f || hi < 90) {
            // A neutral (navy panel, grey line, white text): flip its lightness, keep a hint of its tint.
            val target = 0.985f - lum * 0.83f
            val tint = 0.25f * sat
            fun ch(v: Int): Int {
                val flipped = target * 255f
                return (flipped + (v - lum * 255f) * tint).coerceIn(0f, 255f).toInt()
            }
            (a shl 24) or (ch(r) shl 16) or (ch(g) shl 8) or ch(b)
        } else {
            // An accent: the same hue, a little deeper so it holds up on light.
            val k = if (lum > 0.6f) 0.8f else 0.9f
            (a shl 24) or ((r * k).toInt() shl 16) or ((g * k).toInt() shl 8) or (b * k).toInt()
        }
    }
}

/** A paint whose colour follows [PreviewTone]: the diagram kits draw with these. */
internal class TonedPaint(flags: Int = 0) : Paint(flags) {
    override fun setColor(color: Int) {
        super.setColor(PreviewTone.map(color))
    }
}
