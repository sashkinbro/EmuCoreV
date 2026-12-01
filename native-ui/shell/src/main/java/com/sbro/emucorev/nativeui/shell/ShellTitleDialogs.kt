// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

package com.sbro.emucorev.nativeui.shell

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Rect
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import java.io.File

/** Home "Information" of a title: its name and icon, and the rows of the dialog (label to value). */
class ShellTitleInformation(
    val title: String,
    val icon: File?,
    val rows: List<Pair<String, String>>,
)

/** One <changes> entry of sce_sys/changeinfo/changeinfo.xml: the version and its text. */
class ShellUpdateHistoryEntry(val version: String, val text: String)

/**
 * Contents of the Home dialogs, rasterized at 1x for native (shell.cpp adds the 24 px box margins
 * and the buttons). The delete confirmation is applauncher template fea43112 (vertical box: the
 * 96x96 icon plane, the title in text style a9858a79 = 28 px, line pitch 40, word wrap, 660 wide,
 * text_align 0), then paf common template 808d0901 (736 wide; inner box top/bottom margin 26: the
 * message in style 67f05a01 = 26 px, line pitch 40, word wrap, 660 wide, text_align 0). Buttons:
 * style 41b7f005 label (28 px, bold, shadow, centred, 27 px side margins in a 310 px button).
 * PROVISIONAL: the Update History layout (its firmware list view is not traced yet).
 */
internal class ShellDialogText(resources: File) {
    private val text = PafText(resources)

    private fun paint(size: Float, bold: Boolean = false, color: Int = Color.WHITE): TextPaint =
        text.paint(size, bold, color)

    private fun layout(value: String, paint: TextPaint, width: Int, pitch: Float,
        alignment: Layout.Alignment = Layout.Alignment.ALIGN_CENTER): StaticLayout {
        val height = paint.fontMetrics.let { it.descent - it.ascent }
        return StaticLayout.Builder.obtain(value, 0, value.length, paint, width)
            .setAlignment(alignment)
            .setLineSpacing((pitch - height).coerceAtLeast(0f), 1f)
            .setIncludePad(false)
            .build()
    }

    private fun compose(parts: List<Pair<Int, (Canvas, Float) -> Unit>>, gap: Int = GAP, width: Int = WIDTH): Bitmap {
        val height = (parts.sumOf { it.first } + gap * (parts.size - 1)).coerceIn(1, MAX_HEIGHT)
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        var y = 0f
        for ((h, draw) in parts) {
            draw(canvas, y)
            y += h + gap
        }
        return bitmap
    }

    private fun textPart(layout: StaticLayout, x: Float = (WIDTH - layout.width) * .5f): Pair<Int, (Canvas, Float) -> Unit> =
        layout.height to { canvas: Canvas, y: Float ->
            canvas.save()
            canvas.translate(x, y)
            layout.draw(canvas)
            canvas.restore()
        }

    /** Delete confirmation: icon, title, message. */
    fun confirmation(icon: Bitmap?, title: String, message: String): Bitmap {
        val parts = ArrayList<Pair<Int, (Canvas, Float) -> Unit>>()
        if (icon != null) {
            parts += ICON_SIZE to { canvas: Canvas, y: Float ->
                val left = (WIDTH - ICON_SIZE) / 2
                canvas.drawBitmap(icon, null, Rect(left, y.toInt(), left + ICON_SIZE, y.toInt() + ICON_SIZE),
                    Paint(Paint.FILTER_BITMAP_FLAG))
            }
        }
        val left = Layout.Alignment.ALIGN_NORMAL
        parts += textPart(layout(title, paint(28f), TEXT_WIDTH, 40f, left))
        val body = layout(message, paint(26f), TEXT_WIDTH, 40f, left)
        parts += (MESSAGE_MARGIN + body.height + MESSAGE_MARGIN) to { canvas: Canvas, y: Float ->
            canvas.save()
            canvas.translate((WIDTH - TEXT_WIDTH) * .5f, y + MESSAGE_MARGIN)
            body.draw(canvas)
            canvas.restore()
        }
        return compose(parts, gap = 0)
    }

    /**
     * A quick menu label (impose_plugin text styles: 24 px bold for rows, 23 px bold condensed
     * for buttons, 16 px bold for the network switches), white, one line up to [maxWidth] (wider
     * text is condensed horizontally, as condense_x does).
     */
    fun quickMenuLabel(label: String, size: Float, maxWidth: Int, alpha: Float = 1f): Bitmap {
        val paint = text.paint(size, bold = true, color = Color.argb((alpha * 255).toInt(), 255, 255, 255))
        val value = com.sbro.emucorev.nativeui.ShellTextDirection.bidi(label)
        val natural = paint.measureText(value)
        if (natural > maxWidth) paint.textScaleX = maxWidth / natural
        val width = kotlin.math.ceil(minOf(natural, maxWidth.toFloat())).toInt().coerceAtLeast(1)
        val height = paint.fontMetrics.let { kotlin.math.ceil(it.descent - it.ascent).toInt() + 2 }
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        Canvas(bitmap).drawText(value, 0f, -paint.ascent(), paint)
        return bitmap
    }

    /** A common dialog button label (style 41b7f005). */
    fun buttonLabel(label: String): Bitmap {
        val paint = text.paint(28f, bold = true, shadow = true)
        val width = BUTTON_WIDTH - 2 * BUTTON_MARGIN
        val fitted = android.text.TextUtils.ellipsize(label, paint, width.toFloat(), android.text.TextUtils.TruncateAt.END).toString()
        val height = paint.fontMetrics.let { kotlin.math.ceil(it.descent - it.ascent).toInt() + 4 }
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        paint.textAlign = Paint.Align.CENTER
        Canvas(bitmap).drawText(fitted, width * .5f, height * .5f - (paint.descent() + paint.ascent()) * .5f, paint)
        return bitmap
    }

    /** A message alone (e.g. the deletion failed). */
    fun message(message: String): Bitmap = compose(listOf(textPart(layout(message, paint(26f), WIDTH, 40f))))

    /**
     * Information rows: the list_view aa21c75b of the Information page (applauncher template
     * 6677a4d5, 840x346; shell.elf FUN_810d8fc8 / FUN_810da82c) filled with list_item template
     * 0c3f5ebd: label text style 6520f7e3 (28 px, white, text_align 2 = right, word wrap) 370 wide,
     * its right edge 20 px left of the row centre; value style cc1fa90c (28 px, white, left) 390
     * wide from the row centre. Cells are 40 px high (ListView::SetCellSizeDefault, FUN_810da82c:
     * 380 x 40); both texts sit vertically centred in their row, a row whose wrapped text is taller
     * grows (PROVISIONAL: the growth rule and the line pitch, natural font metrics here).
     * The bitmap is the list's 840 px width; shell.cpp places it in the list rectangle.
     */
    fun information(rows: List<Pair<String, String>>): Bitmap {
        val paint = paint(28f)
        val centre = INFO_WIDTH / 2f
        return compose(rows.map { (name, content) ->
            val labelLayout = layout(name, paint, INFO_LABEL_WIDTH, 0f, Layout.Alignment.ALIGN_OPPOSITE)
            val valueLayout = layout(content, paint, INFO_VALUE_WIDTH, 0f, Layout.Alignment.ALIGN_NORMAL)
            val height = maxOf(INFO_CELL_HEIGHT, labelLayout.height, valueLayout.height)
            height to { canvas: Canvas, y: Float ->
                canvas.save()
                canvas.translate(centre - INFO_LABEL_GAP - INFO_LABEL_WIDTH, y + (height - labelLayout.height) * .5f)
                labelLayout.draw(canvas)
                canvas.restore()
                canvas.save()
                canvas.translate(centre, y + (height - valueLayout.height) * .5f)
                valueLayout.draw(canvas)
                canvas.restore()
            }
        }, gap = 0, width = INFO_WIDTH)
    }

    /** The title icon of the Information page, as is (the page sizes the plane to the texture). */
    fun informationIcon(icon: Bitmap?): Bitmap =
        icon?.copy(Bitmap.Config.ARGB_8888, false) ?: Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888)

    /**
     * Update History: applauncher template 8ff899e7 (736 wide box; rich_text 700x290 on the style
     * 82fc18b0 background, colour 0.2 grey). shell.elf FUN_810ca930 feeds the rich text
     * "<h1>" + version + "</h1>" + the <changes> text per entry, "<br>" between entries. libpaf
     * RichText (ctor 8110c28a): font sizes {30, 16, 20, 24, 28, 32, 36, 40} (8129e5a0) x scale 1,
     * default size index 3 = 24 px, white, layout width = widget width (no inner margin); <hN>
     * (FUN_811111b2) = size index 7 - N (h1 = 36 px, not bold) on its own line. PROVISIONAL: the
     * line pitch (the font's own metrics here) and the <changes> markup flattened to plain text.
     */
    fun history(entries: List<ShellUpdateHistoryEntry>, versionLabel: (String) -> String, empty: String): Bitmap {
        if (entries.isEmpty()) return message(empty)
        val header = paint(36f)
        val body = paint(24f)
        val parts = entries.flatMap { entry ->
            listOf(
                layout(versionLabel(entry.version), header, HISTORY_WIDTH - 2 * HISTORY_PAD, 0f, Layout.Alignment.ALIGN_NORMAL),
                layout(entry.text, body, HISTORY_WIDTH - 2 * HISTORY_PAD, 0f, Layout.Alignment.ALIGN_NORMAL),
            )
        }
        val contentHeight = parts.sumOf { it.height } + 2 * HISTORY_PAD
        val height = contentHeight.coerceIn(HISTORY_HEIGHT, MAX_HEIGHT)
        val bitmap = Bitmap.createBitmap(WIDTH, height, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        val left = (WIDTH - HISTORY_WIDTH) / 2f
        canvas.drawRect(left, 0f, left + HISTORY_WIDTH, height.toFloat(), Paint().apply { color = HISTORY_BG })
        var y = HISTORY_PAD.toFloat()
        for (part in parts) {
            canvas.save()
            canvas.translate(left + HISTORY_PAD, y)
            part.draw(canvas)
            canvas.restore()
            y += part.height
        }
        return bitmap
    }

    private companion object {
        const val WIDTH = 736
        const val TEXT_WIDTH = 660
        const val MESSAGE_MARGIN = 26
        const val BUTTON_WIDTH = 310
        const val BUTTON_MARGIN = 27
        const val ICON_SIZE = 96
        const val GAP = 16
        const val MAX_HEIGHT = 4096
        const val INFO_WIDTH = 840
        const val INFO_CELL_HEIGHT = 40
        const val INFO_LABEL_WIDTH = 370
        const val INFO_LABEL_GAP = 20
        const val INFO_VALUE_WIDTH = 390
        const val HISTORY_WIDTH = 700
        const val HISTORY_HEIGHT = 290
        const val HISTORY_PAD = 0  // RichText lays out over its full width (field 0x548 = 0)
        val HISTORY_BG = Color.rgb(51, 51, 51)  // style 82fc18b0 colour (0.2, 0.2, 0.2, 1)
    }
}
