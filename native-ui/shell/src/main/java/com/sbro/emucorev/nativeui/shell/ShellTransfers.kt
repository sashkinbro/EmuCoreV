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
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import android.text.TextUtils
import com.sbro.emucorev.nativeui.ShellTextDirection
import com.sbro.emucorev.nativeui.shellTypeface
import java.io.File

/**
 * One guest (PS Vita app) download or install as the shell shows it: an entry of the
 * notification list and, while it is in progress, the progress bar over the title's Home bubble.
 * The host maps its own transfer records onto this (see NativeShellActivity.setTransfers).
 */
data class ShellTransfer(
    /** Stable identity; handed back by [NativeShellActivity.onTransferCancel] / onTransferDismiss. */
    val key: String,
    /** "" until known. */
    val titleId: String,
    /** "" until known. */
    val contentId: String,
    /** Display name, "" until known. */
    val title: String,
    val phase: Phase,
    val bytesDone: Long,
    /** -1 when unknown. */
    val bytesTotal: Long,
    /** 0..100 while [Phase.INSTALLING]. */
    val installPercent: Int,
    /** A failed install whose package is kept: selecting it installs again. */
    val retryable: Boolean = false,
    /** Absolute path of the title's icon0 PNG, "" until known. */
    val iconPath: String = "",
    /** Estimated seconds until the download completes, -1 when unknown. */
    val etaSeconds: Long = -1L,
    /** Refused before downloading: not PS Vita content (shown instead of the failure text). */
    val unsupported: Boolean = false,
) {
    /** Same order as native shell_transfers::Phase. */
    enum class Phase { QUEUED, DOWNLOADING, PAUSED, DOWNLOAD_FAILED, DOWNLOADED, INSTALLING, INSTALLED, INSTALL_FAILED }

    /** Still in progress: Home shows a bubble with the bar for it (native shell_transfers::is_active). */
    val active: Boolean get() = phase in ACTIVE

    companion object {
        private val ACTIVE = setOf(Phase.QUEUED, Phase.DOWNLOADING, Phase.PAUSED, Phase.DOWNLOADED, Phase.INSTALLING)
    }
}

/**
 * Host rasters of the notification list (indicator_plugin, see shell_transfers.h): per entry the
 * title (text template c225a584, font 24) over the status line (863b712c, font 16) in a 314 x 64
 * image, the cancel question and its Yes / No labels. PAF sizes are scaled like every shell text
 * ([PafText.SIZE_SCALE]). PROVISIONAL: the dark grey on the light balloon is the colour measured for
 * the "There are no notifications." balloon text, single-line titles, line positions.
 */
internal class ShellTransferText(resources: File) {
    private val regular = shellTypeface(resources, "ltn0", bold = false)
    private val bold = shellTypeface(resources, "ltn4", bold = true)

    private fun paint(size: Float, bold: Boolean) = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
        color = TEXT_COLOR
        textSize = size * PafText.SIZE_SCALE
        typeface = if (bold) this@ShellTransferText.bold else regular
    }

    /**
     * Title, the status line and an optional detail line (both in the two-line status text of
     * template 863b712c, pitch 19): the size on the left, the time left on the right.
     */
    fun entry(title: String, status: String, size: String = "", timeLeft: String = ""): Bitmap {
        val bitmap = Bitmap.createBitmap(ENTRY_WIDTH, ENTRY_HEIGHT, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        val titlePaint = paint(24f, bold = false)
        val statusPaint = paint(16f, bold = false)
        val detail = size.isNotBlank() || timeLeft.isNotBlank()
        when {
            title.isBlank() && !detail -> line(canvas, status, ENTRY_HEIGHT * .5f, titlePaint)
            !detail -> {
                line(canvas, title, 20f, titlePaint)
                line(canvas, status, 48f, statusPaint)
            }
            else -> {
                line(canvas, title.ifBlank { status }, 14f, titlePaint)
                if (title.isNotBlank()) line(canvas, status, 37f, statusPaint)
                // Time left at the end side, the size at the start side (mirrored right-to-left).
                val timeText = ShellTextDirection.bidi(timeLeft)
                val right = if (timeLeft.isBlank()) 0f else statusPaint.measureText(timeText)
                val baseline = 56f - (statusPaint.descent() + statusPaint.ascent()) * .5f
                val rtl = ShellTextDirection.isRtl()
                if (right > 0f) canvas.drawText(timeText, if (rtl) 0f else ENTRY_WIDTH - right, baseline, statusPaint)
                if (size.isNotBlank()) {
                    val fitted = ShellTextDirection.bidi(
                        TextUtils.ellipsize(size, statusPaint, ENTRY_WIDTH - right - 12f, TextUtils.TruncateAt.END).toString())
                    canvas.drawText(fitted, ShellTextDirection.startX(0f, ENTRY_WIDTH.toFloat(), statusPaint.measureText(fitted)),
                        baseline, statusPaint)
                }
            }
        }
        return bitmap
    }

    /** The cancel question, up to two centred lines in the 398 px list. */
    fun question(text: String): Bitmap {
        val textPaint = paint(22f, bold = true)
        val width = LIST_WIDTH - 16
        val layout = StaticLayout.Builder.obtain(text, 0, text.length, textPaint, width)
            .setAlignment(Layout.Alignment.ALIGN_CENTER)
            .setMaxLines(2)
            .setEllipsize(TextUtils.TruncateAt.END)
            .build()
        val bitmap = Bitmap.createBitmap(width, layout.height.coerceAtLeast(1), Bitmap.Config.ARGB_8888)
        layout.draw(Canvas(bitmap))
        return bitmap
    }

    /** [width]: the button plate (Yes / No by default; Clear All is shell_transfers.h kClearButtonWidth). */
    fun label(text: String, width: Int = BUTTON_WIDTH): Bitmap {
        val textPaint = paint(22f, bold = true)
        val fitted = ShellTextDirection.bidi(TextUtils.ellipsize(text, textPaint, width - 16f, TextUtils.TruncateAt.END).toString())
        val bitmap = Bitmap.createBitmap(width - 16, LABEL_HEIGHT, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        textPaint.textAlign = Paint.Align.CENTER
        canvas.drawText(fitted, bitmap.width * .5f, LABEL_HEIGHT * .5f - (textPaint.descent() + textPaint.ascent()) * .5f, textPaint)
        return bitmap
    }

    private fun line(canvas: Canvas, text: String, centerY: Float, paint: TextPaint) {
        val fitted = ShellTextDirection.bidi(TextUtils.ellipsize(text, paint, ENTRY_WIDTH.toFloat(), TextUtils.TruncateAt.END).toString())
        canvas.drawText(fitted, ShellTextDirection.startX(0f, ENTRY_WIDTH.toFloat(), paint.measureText(fitted)),
            centerY - (paint.descent() + paint.ascent()) * .5f, paint)
    }

    companion object {
        /**
         * Same rule as native shell_transfers::time_left (tested there): seconds below a minute,
         * otherwise minutes rounded up; null when unknown.
         */
        fun timeLeft(etaSeconds: Long): Pair<Long, Boolean>? = when {
            etaSeconds < 0 -> null
            etaSeconds < 60 -> maxOf(etaSeconds, 1L) to false
            else -> (etaSeconds + 59) / 60 to true
        }

        /** shell_transfers.h kTextWidth x kTextHeight (the bar's 314 px less 16 px kept free at the card edge). */
        const val ENTRY_WIDTH = 298
        /** shell_transfers.h kClearButtonWidth. */
        const val CLEAR_BUTTON_WIDTH = 250
        const val ENTRY_HEIGHT = 64
        /** list_view bcae5ee5 width; kConfirmButtonWidth. */
        const val LIST_WIDTH = 398
        const val BUTTON_WIDTH = 170
        const val LABEL_HEIGHT = 40
        private val TEXT_COLOR = Color.rgb(0x50, 0x50, 0x50)
    }
}
