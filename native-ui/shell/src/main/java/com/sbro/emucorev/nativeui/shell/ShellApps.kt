// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.nativeui.shell

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Typeface
import android.text.TextPaint
import android.text.TextUtils
import com.sbro.emucorev.nativeui.ShellTextDirection
import com.sbro.emucorev.nativeui.pafBold
import com.sbro.emucorev.nativeui.pafTextSize
import com.sbro.emucorev.nativeui.shellTypeface
import java.io.File

/** One list row: a host raster drawn over the PAF button planes. */
class ShellRow(
    val bitmap: Bitmap?,
    val plate: Int,
    val glow: Int,
    val x: Float,
    val width: Float,
    val height: Float,
    val selectable: Boolean = true,
    /** A PAF slidebar row with this value (0..1); negative = none. */
    val slider: Float = -1f,
    /** Centre of the "?" button from the row's left end; 0 = none. Its press is [HELP_ROW_BASE] - row. */
    val help: Float = 0f,
    /** Stands beside the previous row (picture tiles). */
    val sameLine: Boolean = false,
    /** What the key focus and the press glow mark (x, y, w, h in the row): a check box, a tile, a button; null = the row. */
    val focusRect: FloatArray? = null,
    /** Pressing it takes its tick away (another sound). */
    val checked: Boolean = false,
)

class ShellPage(
    val app: String,
    val key: Int,
    val background: Int,
    val header: Bitmap?,
    val headerRect: FloatArray,
    val listRect: FloatArray,
    val rows: List<ShellRow>,
    val focus: Int = -1,
    /** The page has the options corner button (triangle): [ShellApp.onRow] gets [OPTIONS_ROW]. */
    val options: Boolean = false,
    /** ARGB of the corner buttons; the default is paf-common's own (style 35ca8ee7). */
    val cornerColor: Int = 0xcc292638.toInt(),
)

/** [ShellApp.onRow] codes besides row indices (app_screen.h kOptionsRow / kSliderRowBase, shell.cpp kAppPopupRowBase). */
const val OPTIONS_ROW = -2
/** A slider row moved: SLIDER_ROW_BASE - value in thousandths. */
const val SLIDER_ROW_BASE = -1000
/** A popup list item was chosen: POPUP_ROW_BASE - item index. */
const val POPUP_ROW_BASE = -3000
/** The "?" of a row: HELP_ROW_BASE - row (app_screen.h kHelpRowBase). */
const val HELP_ROW_BASE = -5000

enum class ShellTransition(val code: Int) { NONE(0), PUSH(1), POP(2), REPLACE(3), OPEN(4), RESTORE(5) }

/** What a shell application may ask of the shell. */
interface ShellAppHost {
    val resources: File
    fun show(page: ShellPage, transition: ShellTransition)
    /** Leaves to the LiveArea; the application stays running there ("Continue" on its gate). */
    fun close()
    fun string(id: Int): String
    /** Locale-aware, localized file size ("1.5 MB"). */
    fun formatSize(bytes: Long): String
    fun texture(id: Int): Bitmap?
    fun playSound(id: Int)
    /**
     * Opens the PAF popup list (paf common popup list type 3) over the page, pointing at [row] or at the
     * options button ([OPTIONS_ROW]); a choice comes back as [ShellApp.onRow] with [POPUP_ROW_BASE] - index.
     */
    fun popup(labels: List<String>, row: Int, minWidth: Float = 0f, focus: Int = -1)
    /** Opens the explanation of a row in the system's light window. */
    fun help(title: String, text: String)
}

/** A full-screen application started from its LiveArea gate (Start). */
abstract class ShellApp(val titleId: String) {
    /** Texture ids this application draws with, mapped to their resource pack paths. */
    open val textures: Map<Int, String> get() = emptyMap()
    abstract fun open(host: ShellAppHost)
    open fun onRow(host: ShellAppHost, key: Int, row: Int) = Unit
    open fun onBack(host: ShellAppHost, key: Int) = host.close()

    /**
     * Where the application is, kept with the shell session so a recreated shell (after a
     * game started from here) comes back into it. One line without line breaks.
     */
    open fun sessionState(): String = ""

    /** Shows the application where [sessionState] left it (no opening animation). */
    open fun restore(host: ShellAppHost, state: String) = open(host)

    /** The shell is shown again with this application open (a game started from it ended). */
    open fun onReturn(host: ShellAppHost) = Unit
}

/**
 * PAF text styles in Rodin Regular (ltn0) at [pafTextSize]; bold=1 thickens it ([pafBold]).
 */
class PafText(resources: File) {
    private val regular = shellTypeface(resources, "ltn0", bold = false)

    fun paint(size: Float, bold: Boolean = false, color: Int = Color.WHITE, shadow: Boolean = false) =
        TextPaint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG or Paint.LINEAR_TEXT_FLAG).apply {
            this.color = color
            val pixels = pafTextSize(size) * (if (ShellTextOptions.larger) ShellTextOptions.LARGER_SCALE else 1f)
            textSize = pixels
            typeface = regular
            if (bold || ShellTextOptions.bold) pafBold(regular, pixels)
            if (shadow) setShadowLayer(1.6f, 0f, 1.2f, 0xC0000000.toInt())
        }

    /**
     * Draws single-line text vertically centred on [centerY], ellipsized, in the box [x, x + width]
     * (LEFT), [x - width, x] (RIGHT) or centred on x. In a right-to-left UI language the start and
     * end sides of the box swap and the text is bidi-isolated.
     */
    fun line(canvas: Canvas, text: String, x: Float, centerY: Float, width: Float, paint: TextPaint,
        align: Paint.Align = Paint.Align.LEFT) {
        val fitted = ShellTextDirection.bidi(TextUtils.ellipsize(text, paint, width, TextUtils.TruncateAt.END).toString())
        val w = paint.measureText(fitted)
        val rtl = ShellTextDirection.isRtl()
        val left = when (align) {
            Paint.Align.CENTER -> x - w * .5f
            Paint.Align.RIGHT -> if (rtl) x - width else x - w
            else -> if (rtl) x + width - w else x
        }
        val baseline = centerY - (paint.descent() + paint.ascent()) * .5f
        canvas.drawText(fitted, left, baseline, paint)
    }
}

/**
 * Settings > Accessibility > Larger Text / Bold Text (/CONFIG/ACCESSIBILITY/large_text, bold_text)
 * for the text the shell applications draw. The larger scale is PROVISIONAL (the PAF factor is not
 * recovered).
 */
object ShellTextOptions {
    @Volatile var larger = false
    @Volatile var bold = false
    const val LARGER_SCALE = 1.15f
}

/** Draws a texture stretched into [dst], as a PAF planeobj without div. */
fun Canvas.drawTexture(texture: Bitmap?, dst: RectF, alpha: Int = 255) {
    texture ?: return
    val paint = Paint(Paint.FILTER_BITMAP_FLAG).apply { this.alpha = alpha }
    drawBitmap(texture, Rect(0, 0, texture.width, texture.height), dst, paint)
}

/** Draws a texture into [dst] as a PAF planeobj with div 3x3: corners of [corner] px keep their size. */
fun Canvas.drawNinePatch(texture: Bitmap?, dst: RectF, corner: Int) {
    texture ?: return
    val paint = Paint(Paint.FILTER_BITMAP_FLAG)
    val sx = intArrayOf(0, corner, texture.width - corner, texture.width)
    val sy = intArrayOf(0, corner, texture.height - corner, texture.height)
    val dx = floatArrayOf(dst.left, dst.left + corner, dst.right - corner, dst.right)
    val dy = floatArrayOf(dst.top, dst.top + corner, dst.bottom - corner, dst.bottom)
    for (i in 0..2) for (j in 0..2) if (dx[i + 1] > dx[i] && dy[j + 1] > dy[j])
        drawBitmap(texture, Rect(sx[i], sy[j], sx[i + 1], sy[j + 1]), RectF(dx[i], dy[j], dx[i + 1], dy[j + 1]), paint)
}

fun decodeFile(file: File?): Bitmap? =
    file?.takeIf(File::isFile)?.let { runCatching { BitmapFactory.decodeFile(it.path) }.getOrNull() }
