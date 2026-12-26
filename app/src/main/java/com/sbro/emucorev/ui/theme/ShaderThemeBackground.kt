// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.theme

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.BitmapShader
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.RenderNode
import android.graphics.RuntimeShader
import android.graphics.Shader
import android.os.Build
import android.util.Log
import androidx.annotation.RequiresApi
import androidx.compose.foundation.Canvas
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import com.sbro.emucorev.data.theme.LiveShader
import java.io.File
import kotlin.math.max
import kotlin.math.roundToInt
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** Live AGSL backgrounds need RuntimeShader, which Android has from 13 (API 33). */
fun themeShadersSupported(): Boolean = Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU

/**
 * A theme's live AGSL background (see THEME_FORMAT.md, `background.shader`). It draws over the theme
 * image and its dim. Time advances only in the draw phase and is capped at the theme's frame rate; with
 * battery saver, system animations off or [animate] false it shows one still frame. A shader that does
 * not compile or rejects a uniform calls [onFailure] once, so the caller can fall back.
 */
@RequiresApi(Build.VERSION_CODES.TIRAMISU)
@Composable
fun ShaderThemeBackground(
    shader: LiveShader,
    image: File?,
    stretchImage: Boolean,
    primary: Color,
    secondary: Color,
    tertiary: Color,
    ink: Color,
    background: Color,
    animate: Boolean,
    onFailure: () -> Unit,
    /** The theme's `background.dim`, for shaders that darken their own scene behind the UI. */
    dim: Float = 0f,
    modifier: Modifier = Modifier
) {
    val program = remember(shader.code) { ThemeShaderProgram.compile(shader.code) }
    if (program == null) {
        LaunchedEffect(shader.code) { onFailure() }
        return
    }
    val context = LocalContext.current
    val mayAnimate = remember(context, animate) { animate && liveBackgroundsMayAnimate(context) }
    val time = remember { mutableFloatStateOf(THEME_SHADER_STILL_TIME) }
    if (mayAnimate) {
        LaunchedEffect(shader) {
            val frameNanos = 1_000_000_000L / shader.fps
            val start = withFrameNanos { it }
            var shown = start
            while (true) {
                withFrameNanos { now ->
                    // Frames between theme ticks change nothing, so the background is not redrawn.
                    if (now - shown >= frameNanos - 2_000_000L) {
                        shown = now
                        time.floatValue = THEME_SHADER_STILL_TIME + (now - start) / 1_000_000_000f * shader.speed
                    }
                }
            }
        }
    }
    val bitmap by produceState<Bitmap?>(null, image, program.usesImage) {
        value = if (image != null && program.usesImage) withContext(Dispatchers.IO) { decodeThemeImage(image) } else null
    }
    val pxPerDp = LocalDensity.current.density
    val node = remember { RenderNode("themeShader") }
    val paint = remember { Paint() }
    val layerPaint = remember { Paint(Paint.FILTER_BITMAP_FLAG) }
    var failed = false
    Canvas(modifier) {
        if (failed) return@Canvas
        val t = time.floatValue
        val scale = shader.resolution
        val w = max(1, (size.width * scale).roundToInt())
        val h = max(1, (size.height * scale).roundToInt())
        val ok = program.bind(
            width = w.toFloat(),
            height = h.toFloat(),
            time = t,
            intensity = shader.intensity,
            dim = dim,
            density = pxPerDp * scale,
            colors = listOf(primary, secondary, tertiary, ink, background),
            image = bitmap,
            stretchImage = stretchImage
        )
        if (!ok) {
            failed = true
            onFailure()
            return@Canvas
        }
        paint.shader = program.shader
        drawIntoCanvas { canvas ->
            val native = canvas.nativeCanvas
            if (scale >= 0.999f || !native.isHardwareAccelerated) {
                native.drawRect(0f, 0f, size.width, size.height, paint)
            } else {
                // Rendered into a small offscreen layer and scaled up: far cheaper on large screens.
                node.setPosition(0, 0, w, h)
                node.setUseCompositingLayer(true, layerPaint)
                val recording = node.beginRecording(w, h)
                recording.drawRect(0f, 0f, w.toFloat(), h.toFloat(), paint)
                node.endRecording()
                native.save()
                native.scale(size.width / w, size.height / h)
                native.drawRenderNode(node)
                native.restore()
            }
        }
    }
}

/** A frame that looks good on its own, used when the background does not animate. */
private const val THEME_SHADER_STILL_TIME = 7.3f

private fun decodeThemeImage(file: File): Bitmap? = runCatching {
    val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    BitmapFactory.decodeFile(file.path, bounds)
    var sample = 1
    while (max(bounds.outWidth, bounds.outHeight) / sample > 2048) sample *= 2
    BitmapFactory.decodeFile(file.path, BitmapFactory.Options().apply { inSampleSize = sample })
}.getOrNull()

/**
 * One compiled theme shader and the uniforms it declares. Uniforms the source does not declare are
 * skipped, because RuntimeShader rejects unknown names.
 */
@RequiresApi(Build.VERSION_CODES.TIRAMISU)
internal class ThemeShaderProgram private constructor(
    val shader: RuntimeShader,
    private val floats: Set<String>,
    private val colorLayout: Set<String>,
    val usesImage: Boolean
) {
    private var boundImage: Bitmap? = null
    private var boundImageShader: BitmapShader? = null
    private var fallbackImage: BitmapShader? = null
    private val matrix = Matrix()

    fun bind(
        width: Float,
        height: Float,
        time: Float,
        intensity: Float,
        dim: Float,
        density: Float,
        colors: List<Color>,
        image: Bitmap?,
        stretchImage: Boolean
    ): Boolean = try {
        if ("iResolution" in floats) shader.setFloatUniform("iResolution", width, height)
        if ("iTime" in floats) shader.setFloatUniform("iTime", time)
        if ("iIntensity" in floats) shader.setFloatUniform("iIntensity", intensity)
        if ("iDensity" in floats) shader.setFloatUniform("iDensity", density)
        if ("iDim" in floats) shader.setFloatUniform("iDim", dim)
        if ("iImageSize" in floats) {
            shader.setFloatUniform("iImageSize", (image?.width ?: 0).toFloat(), (image?.height ?: 0).toFloat())
        }
        COLOR_UNIFORMS.forEachIndexed { index, name ->
            if (name in floats) {
                val c = colors[index]
                if (name in colorLayout) shader.setColorUniform(name, android.graphics.Color.valueOf(c.red, c.green, c.blue, c.alpha))
                else shader.setFloatUniform(name, c.red, c.green, c.blue, c.alpha)
            }
        }
        if (usesImage) shader.setInputShader("image", imageShader(image, width, height, stretchImage, colors[4]))
        true
    } catch (error: IllegalArgumentException) {
        Log.w(TAG, "Theme shader rejected a uniform: ${error.message}")
        false
    }

    /** The theme image in screen coordinates, cropped (or stretched) exactly like the image layer below. */
    private fun imageShader(image: Bitmap?, width: Float, height: Float, stretch: Boolean, background: Color): Shader {
        if (image == null) {
            return fallbackImage ?: BitmapShader(
                Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888).apply {
                    eraseColor(android.graphics.Color.argb(background.alpha, background.red, background.green, background.blue))
                },
                Shader.TileMode.CLAMP,
                Shader.TileMode.CLAMP
            ).also { fallbackImage = it }
        }
        val bitmapShader = if (boundImage === image) boundImageShader!! else {
            BitmapShader(image, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP).also {
                boundImage = image
                boundImageShader = it
            }
        }
        matrix.reset()
        if (stretch) {
            matrix.setScale(width / image.width, height / image.height)
        } else {
            val s = max(width / image.width, height / image.height)
            matrix.setScale(s, s)
            matrix.postTranslate((width - image.width * s) / 2f, (height - image.height * s) / 2f)
        }
        bitmapShader.setLocalMatrix(matrix)
        return bitmapShader
    }

    companion object {
        private const val TAG = "ThemeShader"
        private val COLOR_UNIFORMS = listOf("cPrimary", "cSecondary", "cTertiary", "cInk", "cBackground")
        private val UNIFORM = Regex("""uniform\s+(?:layout\s*\(\s*color\s*\)\s+)?(\w+)\s+(\w+)\s*;""")
        private val COLOR_LAYOUT = Regex("""layout\s*\(\s*color\s*\)\s+uniform\s+\w+\s+(\w+)|uniform\s+layout\s*\(\s*color\s*\)\s+\w+\s+(\w+)""")
        private val cache = HashMap<String, ThemeShaderProgram?>()

        /** Compiles [code] once per process; null when it does not compile. */
        fun compile(code: String): ThemeShaderProgram? = synchronized(cache) {
            cache.getOrPut(code) {
                try {
                    val shader = RuntimeShader(code)
                    val declared = UNIFORM.findAll(code).associate { it.groupValues[2] to it.groupValues[1] }
                    val colorLayout = COLOR_LAYOUT.findAll(code).mapNotNull { m ->
                        m.groupValues[1].ifEmpty { m.groupValues[2] }.ifEmpty { null }
                    }.toSet()
                    ThemeShaderProgram(
                        shader = shader,
                        floats = declared.filterValues { it != "shader" }.keys,
                        colorLayout = colorLayout,
                        usesImage = declared["image"] == "shader"
                    )
                } catch (error: IllegalArgumentException) {
                    Log.w(TAG, "Theme shader does not compile: ${error.message}")
                    null
                }
            }
        }
    }
}
