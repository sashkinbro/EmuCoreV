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
 * Contents of the Home dialogs, rasterized at 1x for native (shell.cpp draws them inside the
 * applauncher dialog planes). Recovered: the delete confirmation is template fea43112 (vertical
 * box: a 96x96 icon plane, the title in text style a9858a79 = 28 px, white, centred, word wrap,
 * 660 px wide, line pitch 40); messages use the system message dialog text (26 px, pitch 40,
 * msg_dialog_plugin). PROVISIONAL: the 16 px gaps between the parts, the Information row layout
 * (label left in grey, value right) and the Update History layout; the firmware list views of
 * those two dialogs are not recovered.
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

    private fun compose(parts: List<Pair<Int, (Canvas, Float) -> Unit>>): Bitmap {
        val height = (parts.sumOf { it.first } + GAP * (parts.size - 1)).coerceIn(1, MAX_HEIGHT)
        val bitmap = Bitmap.createBitmap(WIDTH, height, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        var y = 0f
        for ((h, draw) in parts) {
            draw(canvas, y)
            y += h + GAP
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
        parts += textPart(layout(title, paint(28f), TITLE_WIDTH, 40f))
        parts += textPart(layout(message, paint(26f), WIDTH, 40f))
        return compose(parts)
    }

    /** A message alone (e.g. the deletion failed). */
    fun message(message: String): Bitmap = compose(listOf(textPart(layout(message, paint(26f), WIDTH, 40f))))

    fun information(rows: List<Pair<String, String>>): Bitmap {
        val label = paint(24f, color = LABEL_COLOR)
        val value = paint(24f)
        return compose(rows.map { (name, content) ->
            val valueLayout = layout(content, value, WIDTH - LABEL_WIDTH, 34f, Layout.Alignment.ALIGN_OPPOSITE)
            val height = maxOf(ROW_HEIGHT, valueLayout.height)
            height to { canvas: Canvas, y: Float ->
                text.line(canvas, name, 0f, y + ROW_HEIGHT * .5f, LABEL_WIDTH - 16f, label)
                canvas.save()
                canvas.translate(LABEL_WIDTH.toFloat(), y + ((ROW_HEIGHT - valueLayout.height) * .5f).coerceAtLeast(0f))
                valueLayout.draw(canvas)
                canvas.restore()
            }
        })
    }

    fun history(entries: List<ShellUpdateHistoryEntry>, versionLabel: (String) -> String, empty: String): Bitmap {
        if (entries.isEmpty()) return message(empty)
        val header = paint(26f, bold = true)
        val body = paint(22f)
        return compose(entries.flatMap { entry ->
            listOf(
                textPart(layout(versionLabel(entry.version), header, WIDTH, 36f, Layout.Alignment.ALIGN_NORMAL), 0f),
                textPart(layout(entry.text, body, WIDTH, 32f, Layout.Alignment.ALIGN_NORMAL), 0f),
            )
        })
    }

    private companion object {
        const val WIDTH = 700
        const val TITLE_WIDTH = 660
        const val ICON_SIZE = 96
        const val GAP = 16
        const val ROW_HEIGHT = 48
        const val LABEL_WIDTH = 300
        const val MAX_HEIGHT = 4096
        const val LABEL_COLOR = 0xFFB4B4B4.toInt()
    }
}
