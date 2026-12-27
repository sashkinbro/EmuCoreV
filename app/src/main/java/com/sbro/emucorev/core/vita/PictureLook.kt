// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.vita

import android.graphics.Bitmap
import android.os.Handler
import android.os.Looper
import android.view.PixelCopy
import android.view.SurfaceView
import com.sbro.emucorev.core.PictureWatch
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlin.coroutines.resume

/** Is the picture the core shows here black? Null when it could not be read. The touch controls and menus above it are not part of it. */
internal suspend fun SurfaceView.showsBlack(): Boolean? {
    if (width <= 0 || height <= 0 || !holder.surface.isValid) return null
    val small = Bitmap.createBitmap(PictureWatch.SAMPLE_WIDTH, PictureWatch.SAMPLE_HEIGHT, Bitmap.Config.ARGB_8888)
    small.setHasAlpha(false) // the renderer leaves alpha at 0 (GameScreenshot.kt)
    val result = suspendCancellableCoroutine { continuation ->
        runCatching { PixelCopy.request(this, small, { if (continuation.isActive) continuation.resume(it) }, Handler(Looper.getMainLooper())) }
            .onFailure { if (continuation.isActive) continuation.resume(PixelCopy.ERROR_UNKNOWN) }
    }
    return when (result) {
        PixelCopy.SUCCESS -> {
            val pixels = IntArray(small.width * small.height)
            small.getPixels(pixels, 0, small.width, 0, 0, small.width, small.height)
            PictureWatch.isBlack(pixels, small.width, small.height)
        }
        PixelCopy.ERROR_SOURCE_NO_DATA -> true // the game draws and nothing has ever reached the screen
        else -> null
    }
}
