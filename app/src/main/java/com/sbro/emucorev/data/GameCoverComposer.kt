// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.BitmapShader
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.PorterDuff
import android.graphics.PorterDuffXfermode
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Shader
import java.io.File
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.security.MessageDigest
import java.util.concurrent.ConcurrentHashMap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext

/**
 * Portrait cover built from an installed game's own sce_sys images (icon0 128x128, pic0 960x544
 * or the LiveArea bg0): the backdrop blurred across the frame, the backdrop itself sharp at the
 * top, and the icon as a Vita bubble below it. Stored beside the managed covers (cleared with
 * them) under a name derived from the source files, so a reinstalled/updated game recomposes.
 */
internal class GameCoverComposer(private val directory: File) : GameArtworkSource {
    private val composing = Mutex()
    /** Source fingerprints whose images cannot be decoded (e.g. still PFS-encrypted). */
    private val unusable = ConcurrentHashMap.newKeySet<String>()

    override suspend fun compose(titleId: String, iconPath: String): File? = withContext(Dispatchers.IO) {
        val serial = VitaCoverIndex.normalizeTitleId(titleId) ?: return@withContext null
        val icon = VitaCoverResolver.localFile(iconPath)?.takeIf { it.isFile } ?: return@withContext null
        val sources = GameCoverComposition.sources(icon)
        val name = GameCoverComposition.cacheName(serial, sources.map(::stamp))
        val target = File(directory, name)
        if (target.isFile && target.length() > 0) return@withContext target
        if (name in unusable) return@withContext null
        composing.withLock {
            if (target.isFile && target.length() > 0) return@withLock target
            val bitmap = render(icon, sources.drop(1).firstOrNull())
            if (bitmap == null) { unusable += name; return@withLock null }
            try {
                directory.mkdirs()
                val temp = File.createTempFile("game-", ".tmp", directory)
                try {
                    temp.outputStream().use { if (!bitmap.compress(Bitmap.CompressFormat.JPEG, 90, it)) return@withLock null }
                    Files.move(temp.toPath(), target.toPath(), StandardCopyOption.ATOMIC_MOVE,
                        StandardCopyOption.REPLACE_EXISTING)
                } finally {
                    temp.delete()
                }
                // Older compositions of this title (previous install/update) are superseded.
                directory.listFiles()?.filter { it.name.startsWith("$serial-") && it.name != name }?.forEach(File::delete)
                target
            } finally {
                bitmap.recycle()
            }
        }
    }

    private fun stamp(file: File) = "${file.absolutePath}|${file.length()}|${file.lastModified()}"

    private fun render(iconFile: File, backdropFile: File?): Bitmap? {
        val icon = decode(iconFile, 256) ?: return null
        val backdrop = backdropFile?.let { decode(it, 960) }
        try {
            val w = GameCoverComposition.WIDTH
            val h = GameCoverComposition.HEIGHT
            val out = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
            val canvas = Canvas(out)
            val filter = Paint(Paint.FILTER_BITMAP_FLAG or Paint.ANTI_ALIAS_FLAG)
            val blurred = blurredFill(backdrop ?: icon)
            canvas.drawBitmap(blurred, null, Rect(0, 0, w, h), filter)
            blurred.recycle()
            canvas.drawColor(Color.argb(96, 0, 0, 0))
            val iconSize: Float
            val iconCenterY: Float
            if (backdrop != null) {
                val bandHeight = w.toFloat() * backdrop.height / backdrop.width
                // Sharp backdrop on top, faded into the blurred fill over its lower part.
                val layer = canvas.saveLayer(0f, 0f, w.toFloat(), bandHeight, null)
                canvas.drawBitmap(backdrop, null, RectF(0f, 0f, w.toFloat(), bandHeight), filter)
                canvas.drawRect(0f, 0f, w.toFloat(), bandHeight, Paint().apply {
                    shader = LinearGradient(0f, bandHeight * 0.72f, 0f, bandHeight,
                        Color.BLACK, Color.TRANSPARENT, Shader.TileMode.CLAMP)
                    xfermode = PorterDuffXfermode(PorterDuff.Mode.DST_IN)
                })
                canvas.restoreToCount(layer)
                iconSize = w * 0.46f
                iconCenterY = bandHeight + (h - bandHeight) * 0.45f
            } else {
                iconSize = w * 0.6f
                iconCenterY = h * 0.5f
            }
            canvas.drawRect(0f, h * 0.6f, w.toFloat(), h.toFloat(), Paint().apply {
                shader = LinearGradient(0f, h * 0.6f, 0f, h.toFloat(), Color.TRANSPARENT,
                    Color.argb(150, 0, 0, 0), Shader.TileMode.CLAMP)
            })
            drawBubble(canvas, icon, w / 2f, iconCenterY, iconSize / 2f)
            return out
        } finally {
            icon.recycle()
            backdrop?.recycle()
        }
    }

    /** icon0 as the shell shows it: a round bubble with a light rim and a soft drop shadow. */
    private fun drawBubble(canvas: Canvas, icon: Bitmap, cx: Float, cy: Float, radius: Float) {
        canvas.drawCircle(cx, cy, radius, Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.BLACK
            setShadowLayer(radius * 0.16f, 0f, radius * 0.06f, Color.argb(160, 0, 0, 0))
        })
        val side = minOf(icon.width, icon.height).toFloat()
        val scale = radius * 2f / side
        val shader = BitmapShader(icon, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP).apply {
            setLocalMatrix(Matrix().apply {
                postTranslate(-(icon.width - side) / 2f, -(icon.height - side) / 2f)
                postScale(scale, scale)
                postTranslate(cx - radius, cy - radius)
            })
        }
        canvas.drawCircle(cx, cy, radius, Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG).apply {
            this.shader = shader
        })
        canvas.drawCircle(cx, cy, radius, Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeWidth = radius * 0.035f
            color = Color.argb(210, 255, 255, 255)
        })
    }

    /** Centre-crops [source] to the cover aspect at blur resolution, then box-blurs it. */
    private fun blurredFill(source: Bitmap): Bitmap {
        val w = GameCoverComposition.BLUR_WIDTH
        val h = GameCoverComposition.BLUR_HEIGHT
        val crop = GameCoverComposition.centerCrop(source.width, source.height, w, h)
        var step = Bitmap.createBitmap(source, crop.left, crop.top, crop.width(), crop.height())
        // Halve first so the final bilinear step samples every source pixel.
        while (step.width > w * 2) {
            val next = Bitmap.createScaledBitmap(step, step.width / 2, maxOf(1, step.height / 2), true)
            if (step !== source) step.recycle()
            step = next
        }
        val small = Bitmap.createScaledBitmap(step, w, h, true)
        if (step !== source && step !== small) step.recycle()
        val pixels = IntArray(w * h)
        small.getPixels(pixels, 0, w, 0, 0, w, h)
        repeat(3) { GameCoverComposition.boxBlur(pixels, w, h, GameCoverComposition.BLUR_RADIUS) }
        val result = if (small.isMutable && small !== source) small
            else small.copy(Bitmap.Config.ARGB_8888, true).also { if (small !== source) small.recycle() }
        result.setPixels(pixels, 0, w, 0, 0, w, h)
        return result
    }

    private fun decode(file: File, maxSide: Int): Bitmap? = runCatching {
        if (!file.isFile || file.length() !in 1..CoverDiskCache.MAX_BYTES) return null
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeFile(file.absolutePath, bounds)
        val sample = CoverImagePolicy.sampleSize(bounds.outWidth, bounds.outHeight, maxSide, maxSide) ?: return null
        BitmapFactory.decodeFile(file.absolutePath, BitmapFactory.Options().apply {
            inSampleSize = sample
            inPreferredConfig = Bitmap.Config.ARGB_8888
        })
    }.getOrNull()
}

/** Pure layout/cache rules of [GameCoverComposer], JVM-testable. */
internal object GameCoverComposition {
    /** Bump when the rendering changes so existing compositions are rebuilt. */
    const val VERSION = 1
    const val WIDTH = 720
    const val HEIGHT = 1080
    const val BLUR_WIDTH = 48
    const val BLUR_HEIGHT = 72
    const val BLUR_RADIUS = 3

    /** icon0 first, then the first existing backdrop: pic0, else the LiveArea background. */
    fun sources(icon: File): List<File> {
        val sceSys = icon.parentFile ?: return listOf(icon)
        val backdrop = listOf("pic0.png", "livearea/contents/bg0.png", "livearea/contents/bg.png")
            .map { File(sceSys, it) }.firstOrNull { it.isFile }
        return listOfNotNull(icon, backdrop)
    }

    /** `<SERIAL>-<hash>.jpg`; the hash covers every source's path, size and mtime. */
    fun cacheName(serial: String, stamps: List<String>): String {
        val digest = MessageDigest.getInstance("SHA-256")
            .digest((listOf("v$VERSION") + stamps).joinToString("\n").toByteArray(Charsets.UTF_8))
        return "$serial-${digest.take(10).joinToString("") { "%02x".format(it) }}.jpg"
    }

    /** Largest centred region of a [sourceWidth]x[sourceHeight] image with the target aspect. */
    fun centerCrop(sourceWidth: Int, sourceHeight: Int, targetWidth: Int, targetHeight: Int): Rect {
        val cropWidth: Int
        val cropHeight: Int
        if (sourceWidth.toLong() * targetHeight > sourceHeight.toLong() * targetWidth) {
            cropHeight = sourceHeight
            cropWidth = maxOf(1, (sourceHeight.toLong() * targetWidth / targetHeight).toInt())
        } else {
            cropWidth = sourceWidth
            cropHeight = maxOf(1, (sourceWidth.toLong() * targetHeight / targetWidth).toInt())
        }
        val left = (sourceWidth - cropWidth) / 2
        val top = (sourceHeight - cropHeight) / 2
        return Rect(left, top, left + cropWidth, top + cropHeight)
    }

    /** One separable box-blur pass (horizontal then vertical), edges clamped, alpha kept. */
    fun boxBlur(pixels: IntArray, width: Int, height: Int, radius: Int) {
        val temp = IntArray(pixels.size)
        blurLine(pixels, temp, width, height, radius, horizontal = true)
        blurLine(temp, pixels, width, height, radius, horizontal = false)
    }

    private fun blurLine(src: IntArray, dst: IntArray, width: Int, height: Int, radius: Int, horizontal: Boolean) {
        val lines = if (horizontal) height else width
        val length = if (horizontal) width else height
        val span = radius * 2 + 1
        for (line in 0 until lines) {
            fun at(i: Int): Int {
                val c = i.coerceIn(0, length - 1)
                return src[if (horizontal) line * width + c else c * width + line]
            }
            var a = 0; var r = 0; var g = 0; var b = 0
            for (i in -radius..radius) {
                val p = at(i)
                a += p ushr 24; r += (p shr 16) and 0xFF; g += (p shr 8) and 0xFF; b += p and 0xFF
            }
            for (i in 0 until length) {
                dst[if (horizontal) line * width + i else i * width + line] =
                    ((a / span) shl 24) or ((r / span) shl 16) or ((g / span) shl 8) or (b / span)
                val out = at(i - radius)
                val incoming = at(i + radius + 1)
                a += (incoming ushr 24) - (out ushr 24)
                r += ((incoming shr 16) and 0xFF) - ((out shr 16) and 0xFF)
                g += ((incoming shr 8) and 0xFF) - ((out shr 8) and 0xFF)
                b += (incoming and 0xFF) - (out and 0xFF)
            }
        }
    }
}
