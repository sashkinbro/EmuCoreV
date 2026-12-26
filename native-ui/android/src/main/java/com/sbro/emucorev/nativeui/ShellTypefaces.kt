// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.nativeui

import android.graphics.Paint
import android.graphics.Typeface
import android.graphics.fonts.Font
import android.graphics.fonts.FontFamily
import android.util.Log
import java.io.File
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap

private val typefaceCache = ConcurrentHashMap<String, Typeface>()

/** Pixel size of a PAF text of [size]: matched on real Vita frames (20 -> 20.9, 28 -> 28.9, 32 -> 32.9). */
fun pafTextSize(size: Float): Float = size + 0.9f

/**
 * A PAF text with bold=1 of [size]. The shell does not use the bold font file (ltn4): it thickens Rodin Regular (ltn0)
 * by 1/24 em without widening the advances. Matched on real Vita frames: Settings title and rows, option list, clock.
 */
fun Paint.pafBold(resources: File, size: Float) = pafBold(shellTypeface(resources, "ltn0", bold = false), pafTextSize(size))

/** [pafBold] with the regular typeface at hand and [pixels] already scaled. */
fun Paint.pafBold(regular: Typeface, pixels: Float) {
    typeface = regular
    textSize = pixels
    // The Vita places letters at fractions of a pixel; rounded advances made our lines 2..3 % narrower.
    flags = flags or Paint.SUBPIXEL_TEXT_FLAG or Paint.LINEAR_TEXT_FLAG
    style = Paint.Style.FILL_AND_STROKE
    strokeJoin = Paint.Join.ROUND
    strokeWidth = pixels / 24f
}

/**
 * A pack font (extracted from the installed firmware) followed by the
 * firmware font of the UI language's script, as the Vita picks its font by language (jpn0 for
 * Japanese, kr0 for Korean, cn0 for Chinese), then the platform fonts for the scripts the firmware
 * has no font for (Arabic, Persian, Devanagari). The platform font when the pack lacks the font.
 * Never throws for a missing font.
 */
fun shellTypeface(resources: File, name: String, bold: Boolean): Typeface {
    val language = Locale.getDefault().language
    return typefaceCache.getOrPut("${resources.path}|$name|$bold|$language") {
        buildTypeface(resources, name, bold, language)
    }
}

private fun packFont(resources: File, name: String): File? =
    arrayOf("otf", "ttf").map { File(resources, "fonts/$name.$it") }.firstOrNull(File::isFile)

/** The firmware font of [language]'s script, if the Vita has one. */
internal fun scriptFontName(language: String): String? = when (language) {
    "ja" -> "jpn0"
    "ko" -> "kr0"
    "zh" -> "cn0"
    else -> null
}

private fun family(file: File): FontFamily? = runCatching { FontFamily.Builder(Font.Builder(file).build()).build() }
    .onFailure { Log.w("ShellTypefaces", "Unreadable pack font ${file.name}", it) }.getOrNull()

private fun buildTypeface(resources: File, name: String, bold: Boolean, language: String): Typeface {
    val fallback = if (bold) Typeface.DEFAULT_BOLD else Typeface.DEFAULT
    val primary = packFont(resources, name)?.let(::family) ?: return fallback
    val builder = Typeface.CustomFallbackBuilder(primary)
    scriptFontName(language)?.let { packFont(resources, it) }?.let(::family)?.let(builder::addCustomFallback)
    builder.setSystemFallback("sans-serif")
    return runCatching { builder.build() }.getOrElse {
        Log.w("ShellTypefaces", "Cannot build the font fallback chain for $name", it)
        fallback
    }
}
