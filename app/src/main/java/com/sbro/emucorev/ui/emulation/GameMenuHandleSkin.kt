// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import android.graphics.BitmapFactory
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.Paint
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import com.sbro.emucorev.data.store.HandleSkinFiles
import com.sbro.emucorev.data.store.StoreHandleSkins
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * How a Store handle skin reacts while it is pressed or pulled (`effect` in handle.json). Each skin
 * picks one so skins differ in motion, not only in look. Unknown names mean [NONE].
 */
internal enum class HandleEffect(val wire: String) {
    NONE("none"),
    /** Breathes larger and smaller while held. */
    PULSE("pulse"),
    /** Stretches along the edge with an elastic wobble. */
    STRETCH("stretch"),
    /** A short decaying side-to-side shake. */
    SHAKE("shake"),
    /** Swings around its centre and settles at a slight angle. */
    TILT("tilt"),
    /** Pops out of the edge with an overshoot. */
    POP("pop"),
    /** The pulled image switches on like a neon tube: a few stutters, then steady. */
    FLICKER("flicker"),
    /** A soft halo of the pulled image that throbs. */
    GLOW("glow"),
    /** A light band sweeps along the skin over and over. */
    SWEEP("sweep"),
    /** The pulled image unrolls from the top. */
    REVEAL_DOWN("reveal-down"),
    /** The pulled image fills from the bottom, like a charging meter. */
    REVEAL_UP("reveal-up"),
    /** Little stars twinkle around the skin. */
    SPARKLE("sparkle"),
    /** Rings ripple out from the skin. */
    RIPPLE("ripple"),
    /** Sparks orbit the middle of the skin. */
    ORBIT("orbit");

    companion object {
        fun fromWire(value: String?): HandleEffect = entries.firstOrNull { it.wire == value?.trim()?.lowercase() } ?: NONE
    }
}

/** A Store handle skin decoded and ready to draw in place of the built-in handle styles. */
@Immutable
internal class GameMenuHandleSkin(
    val id: String,
    val idle: ImageBitmap,
    val active: ImageBitmap?,
    val tint: Boolean,
    val mirror: Boolean,
    val effect: HandleEffect = HandleEffect.NONE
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
    return GameMenuHandleSkin(id, idleBitmap, active?.decodeBitmap(), tint, mirror, HandleEffect.fromWire(effect))
}

private fun File.decodeBitmap(): ImageBitmap? =
    runCatching { BitmapFactory.decodeFile(absolutePath)?.asImageBitmap() }.getOrNull()

/** Elastic settle 0 -> 1 with a decaying overshoot, for t seconds after activation. */
private fun elastic(t: Float): Float = 1f - exp(-5.5f * t) * cos(13f * t)

/**
 * Draws [skin] fitted inside the handle's canvas, hugging the screen edge. The pulled image fades in
 * with [energy] (how pressed or pulled it is, 0..1) and the whole skin slides inwards a little, like
 * the built-in styles. [time] is seconds since the handle was last pressed or pulled; the skin's
 * [HandleEffect] animates from it.
 */
internal fun DrawScope.drawHandleSkin(
    skin: GameMenuHandleSkin,
    left: Boolean,
    alpha: Float,
    energy: Float,
    accent: Color,
    scale: Float,
    time: Float = 0f
) {
    val filter = if (skin.tint) ColorFilter.tint(accent, BlendMode.SrcIn) else null
    val e = energy.coerceIn(0f, 1f)
    val dp = density * scale
    val effect = skin.effect
    val inward = if (left) 1f else -1f
    var shift = 3f * dp * e
    if (effect == HandleEffect.POP) shift += 5f * dp * e * elastic(time)
    val fitImage = skin.idle
    val fit = minOf(size.width / fitImage.width, size.height / fitImage.height)
    val w = (fitImage.width * fit).roundToInt().coerceAtLeast(1)
    val h = (fitImage.height * fit).roundToInt().coerceAtLeast(1)
    val x = if (left) shift else size.width - w - shift
    val y = (size.height - h) / 2f
    val bounds = Rect(x, y, x + w, y + h)
    val center = bounds.center
    val mirrored = left && skin.mirror

    fun drawSkinImage(image: ImageBitmap, imageAlpha: Float, blend: BlendMode = BlendMode.SrcOver, grow: Float = 1f) {
        if (imageAlpha <= 0f) return
        scale(scaleX = (if (mirrored) -1f else 1f) * grow, scaleY = grow, pivot = center) {
            drawImage(
                image = image,
                srcOffset = IntOffset.Zero,
                srcSize = IntSize(image.width, image.height),
                dstOffset = IntOffset(x.roundToInt(), y.roundToInt()),
                dstSize = IntSize(w, h),
                alpha = imageAlpha.coerceIn(0f, 1f),
                colorFilter = filter,
                blendMode = blend
            )
        }
    }

    // Body transform of the whole skin.
    var sx = 1f
    var sy = 1f
    var tx = 0f
    var angle = 0f
    when (effect) {
        HandleEffect.PULSE -> { val k = 1f + 0.12f * e * (0.55f + 0.45f * sin(time * 2f * PI.toFloat() * 1.4f)); sx = k; sy = k }
        HandleEffect.STRETCH -> sy = 1f + 0.22f * e * elastic(time)
        HandleEffect.SHAKE -> tx = sin(time * 55f) * exp(-4.5f * time) * 3.2f * dp * e
        HandleEffect.TILT -> angle = inward * -(5f * e + sin(time * 9f) * exp(-2.6f * time) * 12f * e)
        else -> Unit
    }
    val activeImage = skin.active
    val activeAlpha = when (effect) {
        HandleEffect.FLICKER -> {
            val stutter = if (time < 0.5f) {
                val step = (time * 22f).toInt()
                if (step % 3 == 1 || step == 4 || step == 7) 0.15f else 1f
            } else 1f
            e * stutter
        }
        HandleEffect.REVEAL_DOWN, HandleEffect.REVEAL_UP -> 1f
        else -> e
    }

    translate(left = tx) {
        rotate(angle, pivot = center) {
            scale(sx, sy, pivot = center) {
                if (effect == HandleEffect.GLOW && activeImage != null && e > 0f) {
                    val throb = 0.65f + 0.35f * sin(time * 6f)
                    drawSkinImage(activeImage, alpha * e * 0.22f * throb, BlendMode.Plus, 1.18f)
                    drawSkinImage(activeImage, alpha * e * 0.14f * throb, BlendMode.Plus, 1.36f)
                }
                if (activeImage == null) {
                    drawSkinImage(skin.idle, alpha)
                } else if (effect == HandleEffect.REVEAL_DOWN || effect == HandleEffect.REVEAL_UP) {
                    val reveal = (e * (1f - exp(-4f * time))).coerceIn(0f, 1f)
                    drawSkinImage(skin.idle, alpha)
                    if (reveal > 0f) {
                        val top = if (effect == HandleEffect.REVEAL_DOWN) y else y + h * (1f - reveal)
                        val bottom = if (effect == HandleEffect.REVEAL_DOWN) y + h * reveal else y + h
                        clipRect(left = -size.width, top = top, right = size.width * 2f, bottom = bottom) {
                            drawSkinImage(activeImage, alpha)
                        }
                    }
                } else {
                    drawSkinImage(skin.idle, alpha * (1f - activeAlpha))
                    drawSkinImage(activeImage, alpha * activeAlpha)
                }
                if (effect == HandleEffect.SWEEP && e > 0f) {
                    // A light band running along the skin, kept inside the image by drawing onto a layer.
                    val period = 1.3f
                    val p = (time % period) / period
                    val bandY = y - h * 0.3f + (h * 1.6f) * p
                    val band = Brush.verticalGradient(
                        0f to Color.Transparent, 0.5f to Color.White.copy(alpha = 0.55f * e), 1f to Color.Transparent,
                        startY = bandY - h * 0.18f, endY = bandY + h * 0.18f
                    )
                    drawIntoCanvas { canvas ->
                        canvas.saveLayer(bounds.inflate(2f), Paint())
                        drawSkinImage(activeImage ?: skin.idle, 1f)
                        drawRect(band, topLeft = bounds.topLeft, size = bounds.size, blendMode = BlendMode.SrcIn)
                        canvas.restore()
                    }
                }
            }
        }
    }

    // Particles around the skin.
    if (e <= 0f) return
    val ink = if (skin.tint) accent else Color.White
    when (effect) {
        HandleEffect.SPARKLE -> for (i in 0 until 6) {
            val phase = (time * 1.6f + i * 0.37f) % 1f
            val twinkle = sin(phase * PI.toFloat())
            val px = center.x + inward * (w * 0.2f + (i % 3) * 5f * dp) + (if (i % 2 == 0) -1f else 1f) * 3f * dp
            val py = y + h * ((i * 0.173f + 0.08f) % 1f)
            val r = (1.2f + 1.6f * twinkle) * dp
            val a = alpha * e * twinkle
            drawLine(ink.copy(alpha = a), Offset(px - r * 2f, py), Offset(px + r * 2f, py), strokeWidth = r * 0.6f)
            drawLine(ink.copy(alpha = a), Offset(px, py - r * 2f), Offset(px, py + r * 2f), strokeWidth = r * 0.6f)
        }
        HandleEffect.RIPPLE -> for (i in 0 until 2) {
            val p = ((time / 1.1f) + i * 0.5f) % 1f
            drawCircle(accent.copy(alpha = alpha * e * (1f - p) * 0.6f), radius = w * 0.4f + p * 18f * dp, center = center, style = Stroke(1.6f * dp))
        }
        HandleEffect.ORBIT -> for (i in 0 until 3) {
            val a = time * 4.2f + i * (2f * PI.toFloat() / 3f)
            val rx = w * 0.75f + 2f * dp
            val ry = h * 0.22f
            val o = Offset(center.x + cos(a) * rx, center.y + sin(a) * ry)
            drawCircle(accent.copy(alpha = alpha * e * 0.35f), radius = 3.2f * dp, center = o)
            drawCircle(ink.copy(alpha = alpha * e), radius = 1.3f * dp, center = o)
        }
        else -> Unit
    }
}
