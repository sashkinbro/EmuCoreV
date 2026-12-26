// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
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
import com.sbro.emucorev.nativeui.pafBold
import com.sbro.emucorev.nativeui.pafTextSize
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
    /** When the entry last changed its state (wall clock), 0 when unknown. */
    val timeMs: Long = 0L,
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
 * title (font 24, its lower edge 45 px down) and the status line (font 16 from 59 px down), 590 px
 * wide, and to the right the time (font 16, ending 80 px down) in a 657 x 90 image, the cancel question and its Yes / No labels. PAF sizes are scaled like every shell text
 * ([pafTextSize]). The question and the button labels are on the light balloon: dark grey as
 * measured for the "There are no notifications." text. PROVISIONAL: size and time left in the status line.
 */
internal class ShellTransferText(resources: File) {
    private val regular = shellTypeface(resources, "ltn0", bold = false)

    private fun paint(size: Float, bold: Boolean, ink: Int = TEXT_COLOR) = TextPaint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG or Paint.LINEAR_TEXT_FLAG).apply {
        color = ink
        textSize = pafTextSize(size)
        typeface = regular
        if (bold) pafBold(regular, textSize)
    }

    /** The title, and the status line with the size after it; [timeLeft] (or the time of the notification) stands at the end side. */
    fun entry(title: String, status: String, size: String = "", timeLeft: String = ""): Bitmap {
        val bitmap = Bitmap.createBitmap(ENTRY_WIDTH, ENTRY_HEIGHT, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        val statusPaint = paint(16f, bold = false, ink = ENTRY_TEXT_COLOR)
        line(canvas, title.ifBlank { status }, 30f, paint(24f, bold = false, ink = ENTRY_TEXT_COLOR))
        val statusLine = listOf(if (title.isBlank()) "" else status, size).filter { it.isNotBlank() }.joinToString("  ")
        val timeText = ShellTextDirection.bidi(timeLeft)
        val right = if (timeLeft.isBlank()) 0f else statusPaint.measureText(timeText)
        val baseline = 69f - (statusPaint.descent() + statusPaint.ascent()) * .5f
        // Mirrored right-to-left.
        if (right > 0f) canvas.drawText(timeText, if (ShellTextDirection.isRtl()) 0f else ENTRY_WIDTH - right, baseline, statusPaint)
        val fitted = ShellTextDirection.bidi(TextUtils.ellipsize(statusLine, statusPaint,
            (if (right > 0f) ENTRY_WIDTH - right - 12f else TEXT_WIDTH).coerceAtMost(TEXT_WIDTH), TextUtils.TruncateAt.END).toString())
        canvas.drawText(fitted, ShellTextDirection.startX(0f, ENTRY_WIDTH.toFloat(), statusPaint.measureText(fitted)), baseline, statusPaint)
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
        val fitted = ShellTextDirection.bidi(TextUtils.ellipsize(text, paint, TEXT_WIDTH, TextUtils.TruncateAt.END).toString())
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

        /** Which words [ago] needs. */
        enum class Ago { MINUTE, MINUTES, HOUR, HOURS, DATE }

        /**
         * The time of a notification like shell.elf FUN_8134386e: whole minutes below an hour ("1 Minute
         * Ago" also for less than one), whole hours below a day, then date and time; null when unknown or
         * in the future.
         */
        fun ago(nowMs: Long, timeMs: Long): Pair<Ago, Int>? {
            if (timeMs <= 0L || nowMs < timeMs) return null
            val minutes = (nowMs - timeMs) / 60_000L
            val hours = minutes / 60
            return when {
                minutes < 2 -> Ago.MINUTE to 1
                minutes < 60 -> Ago.MINUTES to minutes.toInt()
                hours < 2 -> Ago.HOUR to 1
                hours < 24 -> Ago.HOURS to hours.toInt()
                else -> Ago.DATE to 0
            }
        }

        /** The words of [ago]; "" for a date, null when there is no time to tell. */
        fun agoText(nowMs: Long, timeMs: Long, string: (Int) -> String): String? {
            val (ago, value) = ago(nowMs, timeMs) ?: return null
            return when (ago) {
                Ago.MINUTE -> string(R.string.native_ui_notif_minute_ago)
                Ago.MINUTES -> string(R.string.native_ui_notif_minutes_ago).format(value)
                Ago.HOUR -> string(R.string.native_ui_notif_hour_ago)
                Ago.HOURS -> string(R.string.native_ui_notif_hours_ago).format(value)
                Ago.DATE -> ""
            }
        }

        /** shell_transfers.h kTextWidth x kTextHeight. */
        const val ENTRY_WIDTH = 657
        /** Title and status line. */
        private const val TEXT_WIDTH = 590f
        /** shell_transfers.h kClearButtonWidth. */
        const val CLEAR_BUTTON_WIDTH = 250
        const val ENTRY_HEIGHT = 90
        /** shell_transfers.h kConfirmWidth; kConfirmButtonWidth. */
        const val LIST_WIDTH = 398
        const val BUTTON_WIDTH = 170
        const val LABEL_HEIGHT = 40
        private val TEXT_COLOR = Color.rgb(0x50, 0x50, 0x50)
        private val ENTRY_TEXT_COLOR = Color.rgb(250, 250, 250)
    }
}
