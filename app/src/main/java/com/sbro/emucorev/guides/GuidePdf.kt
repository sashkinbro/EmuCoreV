// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.guides

import android.graphics.Bitmap
import android.graphics.Color
import android.graphics.pdf.PdfRenderer
import android.os.ParcelFileDescriptor
import java.io.Closeable
import java.io.File

/** The pages of a PDF, drawn one at a time: Android's renderer keeps a single page open. */
internal class GuidePdf(file: File) : Closeable {
    private val descriptor = ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY)
    private val renderer = try {
        PdfRenderer(descriptor)
    } catch (e: Exception) {
        descriptor.close()
        throw e
    }
    private var closed = false

    /** The height of each page for a width of 1. */
    val shapes: List<Float> = List(renderer.pageCount) { index ->
        renderer.openPage(index).use { it.height.toFloat() / it.width.coerceAtLeast(1) }
    }

    @Synchronized
    fun page(index: Int, width: Int): Bitmap? {
        if (closed) return null
        val wide = width.coerceIn(1, MAX_WIDTH)
        val high = (wide * shapes[index]).toInt().coerceIn(1, MAX_HEIGHT)
        val bitmap = Bitmap.createBitmap(wide, high, Bitmap.Config.ARGB_8888)
        bitmap.eraseColor(Color.WHITE)
        renderer.openPage(index).use { it.render(bitmap, null, null, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY) }
        return bitmap
    }

    @Synchronized
    override fun close() {
        if (closed) return
        closed = true
        renderer.close()
        descriptor.close()
    }

    private companion object {
        const val MAX_WIDTH = 2400
        const val MAX_HEIGHT = 8000
    }
}
