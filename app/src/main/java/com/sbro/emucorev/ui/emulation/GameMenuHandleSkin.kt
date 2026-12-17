package com.sbro.emucorev.ui.emulation

import android.graphics.BitmapFactory
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import com.sbro.emucorev.data.store.HandleSkinFiles
import com.sbro.emucorev.data.store.StoreHandleSkins
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import kotlin.math.roundToInt

/** A Store handle skin decoded and ready to draw in place of the built-in handle styles. */
@Immutable
internal class GameMenuHandleSkin(
    val id: String,
    val idle: ImageBitmap,
    val active: ImageBitmap?,
    val tint: Boolean,
    val mirror: Boolean
)

/**
 * Loads installed handle skin [id] off the main thread. Null while loading, for null [id], and when the
 * skin is gone or unreadable, so the handle falls back to its built-in style.
 */
@Composable
internal fun rememberGameMenuHandleSkin(id: String?): GameMenuHandleSkin? {
    val context = LocalContext.current.applicationContext
    val skin by produceState<GameMenuHandleSkin?>(initialValue = null, id) {
        value = if (id == null) null else withContext(Dispatchers.IO) { StoreHandleSkins.load(context, id)?.decode() }
    }
    return skin?.takeIf { it.id == id }
}

private fun HandleSkinFiles.decode(): GameMenuHandleSkin? {
    val idleBitmap = idle.decodeBitmap() ?: return null
    return GameMenuHandleSkin(id, idleBitmap, active?.decodeBitmap(), tint, mirror)
}

private fun File.decodeBitmap(): ImageBitmap? =
    runCatching { BitmapFactory.decodeFile(absolutePath)?.asImageBitmap() }.getOrNull()

/**
 * Draws [skin] fitted inside the handle's canvas, hugging the screen edge. The pulled image fades in
 * with [progress] and the whole skin slides inwards a little, like the built-in styles.
 */
internal fun DrawScope.drawHandleSkin(skin: GameMenuHandleSkin, left: Boolean, alpha: Float, progress: Float, accent: Color, scale: Float) {
    val filter = if (skin.tint) ColorFilter.tint(accent, BlendMode.SrcIn) else null
    val shift = 3f * density * scale * progress
    fun drawImage(image: ImageBitmap, imageAlpha: Float) {
        if (imageAlpha <= 0f) return
        val fit = minOf(size.width / image.width, size.height / image.height)
        val w = (image.width * fit).roundToInt().coerceAtLeast(1)
        val h = (image.height * fit).roundToInt().coerceAtLeast(1)
        val x = if (left) shift else size.width - w - shift
        val y = (size.height - h) / 2f
        val mirrored = left && skin.mirror
        scale(scaleX = if (mirrored) -1f else 1f, scaleY = 1f, pivot = Offset(x + w / 2f, y + h / 2f)) {
            drawImage(
                image = image,
                dstOffset = IntOffset(x.roundToInt(), y.roundToInt()),
                dstSize = IntSize(w, h),
                alpha = imageAlpha.coerceIn(0f, 1f),
                colorFilter = filter
            )
        }
    }
    val active = skin.active
    if (active == null) {
        drawImage(skin.idle, alpha)
    } else {
        drawImage(skin.idle, alpha * (1f - progress))
        drawImage(active, alpha * progress)
    }
}
