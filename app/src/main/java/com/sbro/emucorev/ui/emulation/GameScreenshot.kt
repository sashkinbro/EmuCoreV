// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import android.content.ContentValues
import android.content.Context
import android.graphics.Bitmap
import android.os.Handler
import android.os.Looper
import android.provider.MediaStore
import android.view.PixelCopy
import android.view.SurfaceView
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withContext
import java.util.Locale
import kotlin.coroutines.resume

/** Folder under Pictures where in-game screenshots go. */
internal const val GAME_SCREENSHOT_FOLDER = "Pictures/EmuCoreV"

/**
 * Copies the game frame currently shown on [surface] (only the emulator output, never the touch
 * controls or menus drawn above it) and saves it as a PNG in [GAME_SCREENSHOT_FOLDER].
 * Returns false when there is no frame to copy or saving fails.
 */
internal suspend fun captureGameScreenshot(context: Context, surface: SurfaceView, title: String): Boolean {
    val width = surface.width
    val height = surface.height
    if (width <= 0 || height <= 0 || !surface.holder.surface.isValid) return false
    val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
    // The renderer leaves alpha at 0 in its (opaque) swapchain images. Copying into a premultiplied
    // bitmap would wipe every colour to transparent, so treat the target as opaque and keep RGB as is.
    bitmap.setHasAlpha(false)
    val copied = suspendCancellableCoroutine { continuation ->
        runCatching {
            PixelCopy.request(surface, bitmap, { result ->
                if (continuation.isActive) continuation.resume(result == PixelCopy.SUCCESS)
            }, Handler(Looper.getMainLooper()))
        }.onFailure { if (continuation.isActive) continuation.resume(false) }
    }
    if (!copied) {
        bitmap.recycle()
        return false
    }
    return withContext(Dispatchers.IO) {
        try {
            saveScreenshot(context, bitmap, gameScreenshotFileName(title, System.currentTimeMillis()))
        } finally {
            bitmap.recycle()
        }
    }
}

/** A file name like `emucorev_gravity_rush_1765890000000.png`. */
internal fun gameScreenshotFileName(title: String, timeMillis: Long): String {
    val safeTitle = title
        .lowercase(Locale.ROOT)
        .replace(Regex("[^a-z0-9]+"), "_")
        .trim('_')
        .take(60)
        .ifBlank { "screenshot" }
    return "emucorev_${safeTitle}_$timeMillis.png"
}

private fun saveScreenshot(context: Context, bitmap: Bitmap, fileName: String): Boolean {
    val resolver = context.contentResolver
    val values = ContentValues().apply {
        put(MediaStore.Images.Media.DISPLAY_NAME, fileName)
        put(MediaStore.Images.Media.MIME_TYPE, "image/png")
        put(MediaStore.Images.Media.RELATIVE_PATH, GAME_SCREENSHOT_FOLDER)
        put(MediaStore.Images.Media.IS_PENDING, 1)
    }
    val uri = runCatching { resolver.insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values) }.getOrNull()
        ?: return false
    val saved = runCatching {
        resolver.openOutputStream(uri, "w")?.use { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) } == true
    }.getOrDefault(false)
    if (saved) {
        val _ = runCatching { resolver.update(uri, ContentValues().apply { put(MediaStore.Images.Media.IS_PENDING, 0) }, null, null) }
    } else {
        val _ = runCatching { resolver.delete(uri, null, null) }
    }
    return saved
}
