// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.theme

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.os.Build
import android.os.PowerManager
import android.provider.Settings
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.platform.LocalContext
import androidx.compose.runtime.withFrameNanos
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.theme.LiveBackground
import com.sbro.emucorev.data.theme.LiveBackgroundType
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.sin

/**
 * The applied theme's background behind the Home and Library screens: its image with the theme dim, then
 * its live AGSL shader (Android 13+) or, when there is none or it fails, its code-drawn motion. Only when
 * [show] (the user has no background of their own); with animated backgrounds off the shader shows a
 * still frame and the motion is skipped.
 */
@Composable
fun ThemeLiveBackgroundLayer(show: Boolean, modifier: Modifier = Modifier) {
    if (!show) return
    val extras = LocalThemeExtras.current
    val image = extras.backgroundFile
    val shader = extras.liveShader?.takeIf { themeShadersSupported() }
    val motion = extras.liveBackground
    if (image == null && shader == null && motion == null) return
    val context = LocalContext.current
    val enabled by remember(context) { AppPreferences(context).liveThemeBackgroundsFlow }.collectAsState(initial = true)
    var shaderFailed by remember(shader) { mutableStateOf(false) }
    val scheme = MaterialTheme.colorScheme
    Box(modifier) {
        if (image != null) {
            ThemeImageLayer(image, extras.backgroundStretch, scheme.background.copy(alpha = extras.backgroundDim))
        }
        if (shader != null && !shaderFailed && Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            ShaderThemeBackground(
                shader = shader,
                image = image,
                stretchImage = extras.backgroundStretch,
                primary = scheme.primary,
                secondary = scheme.secondary,
                tertiary = scheme.tertiary,
                ink = scheme.onBackground,
                background = scheme.background,
                animate = enabled,
                onFailure = { shaderFailed = true },
                dim = extras.backgroundDim,
                modifier = Modifier.matchParentSize()
            )
        } else if (motion != null && enabled) {
            LiveThemeBackground(
                background = motion,
                primary = scheme.primary,
                secondary = scheme.secondary,
                tertiary = scheme.tertiary,
                ink = scheme.onBackground,
                modifier = Modifier.matchParentSize()
            )
        }
    }
}

/** The theme image (cropped, or stretched with `background.fit: stretch`) under its dim. */
@Composable
private fun ThemeImageLayer(file: File, stretch: Boolean, dimColor: Color, modifier: Modifier = Modifier.fillMaxSize()) {
    val bitmap by produceState<Bitmap?>(null, file) {
        value = withContext(Dispatchers.IO) {
            runCatching {
                val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                BitmapFactory.decodeFile(file.path, bounds)
                var sample = 1
                while (maxOf(bounds.outWidth, bounds.outHeight) / sample > 2048) sample *= 2
                BitmapFactory.decodeFile(file.path, BitmapFactory.Options().apply { inSampleSize = sample })
            }.getOrNull()
        }
    }
    val image = bitmap ?: return
    Box(modifier) {
        Image(
            bitmap = image.asImageBitmap(),
            contentDescription = null,
            contentScale = if (stretch) ContentScale.FillBounds else ContentScale.Crop,
            modifier = Modifier.matchParentSize()
        )
        Box(Modifier.matchParentSize().background(dimColor))
    }
}

/**
 * A theme's animated background, drawn in code from the theme's colours. Time only advances in the
 * draw phase, so the screen is never recomposed per frame. With battery saver on or system animations
 * off it shows a single still frame.
 */
@Composable
fun LiveThemeBackground(
    background: LiveBackground,
    primary: Color,
    secondary: Color,
    tertiary: Color,
    ink: Color,
    modifier: Modifier = Modifier
) {
    val context = LocalContext.current
    val animate = remember(context) { liveBackgroundsMayAnimate(context) }
    val time = remember { mutableFloatStateOf(STILL_TIME) }
    if (animate) {
        LaunchedEffect(background) {
            val start = withFrameNanos { it }
            while (true) {
                withFrameNanos { now -> time.floatValue = STILL_TIME + (now - start) / 1_000_000_000f }
            }
        }
    }
    val palette = remember(primary, secondary, tertiary, ink) { LivePalette(primary, secondary, tertiary, ink) }
    Canvas(modifier) {
        val t = time.floatValue * background.speed
        drawLiveBackground(background, palette, t)
    }
}

/** Battery saver and "Remove animations" both mean a still background. */
internal fun liveBackgroundsMayAnimate(context: Context): Boolean {
    val power = context.getSystemService(Context.POWER_SERVICE) as? PowerManager
    if (power?.isPowerSaveMode == true) return false
    val scale = runCatching {
        Settings.Global.getFloat(context.contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 1f)
    }.getOrDefault(1f)
    return scale > 0f
}

/** A frame that looks good on its own, used when the background does not animate. */
private const val STILL_TIME = 7.3f

internal class LivePalette(val primary: Color, val secondary: Color, val tertiary: Color, val ink: Color)

internal fun DrawScope.drawLiveBackground(background: LiveBackground, palette: LivePalette, t: Float) {
    val alpha = 0.25f + 0.75f * background.intensity
    val density = background.density
    when (background.type) {
        LiveBackgroundType.NONE -> Unit
        LiveBackgroundType.AURORA -> drawAurora(palette, t, alpha)
        LiveBackgroundType.STARFIELD -> drawStars(palette, t, alpha, count(40, 170, density))
        LiveBackgroundType.RAIN -> drawRain(palette, t, alpha, count(40, 160, density))
        LiveBackgroundType.SNOW -> drawSnow(palette, t, alpha, count(30, 130, density))
        LiveBackgroundType.FIREFLIES -> drawFireflies(palette, t, alpha, count(10, 42, density))
        LiveBackgroundType.SYNTHGRID -> drawSynthGrid(palette, t, alpha, count(10, 22, density))
        LiveBackgroundType.WAVES -> drawWaves(palette, t, alpha)
        LiveBackgroundType.BOKEH -> drawBokeh(palette, t, alpha, count(8, 26, density))
        LiveBackgroundType.CODERAIN -> drawCodeRain(palette, t, alpha, density)
        LiveBackgroundType.EMBERS -> drawEmbers(palette, t, alpha, count(24, 110, density))
    }
}

private fun count(min: Int, max: Int, density: Float) = (min + (max - min) * density).toInt()

/** Stable pseudo-random 0..1 for particle [i] and channel [k]; no allocation per frame. */
private fun rnd(i: Int, k: Int): Float {
    var x = i * 374761393 + k * 668265263
    x = (x xor (x ushr 13)) * 1274126177
    x = x xor (x ushr 16)
    return (x and 0xFFFFFF) / 16777215f
}

private fun frac(v: Float) = v - floor(v)

private fun DrawScope.drawAurora(p: LivePalette, t: Float, alpha: Float) {
    val colors = listOf(p.primary, p.tertiary, p.secondary)
    val w = size.width
    val h = size.height
    val step = (w / 48f).coerceAtLeast(8f)
    colors.forEachIndexed { k, color ->
        val base = h * (0.22f + 0.13f * k)
        val thick = h * (0.16f + 0.05f * k)
        val path = Path()
        var x = 0f
        path.moveTo(0f, base)
        while (x <= w + step) {
            val y = base + sin(x / w * 2f * PI.toFloat() * (1.1f + 0.3f * k) + t * (0.35f + 0.1f * k) + k * 1.7f) * h * 0.06f +
                sin(x / w * 7f + t * 0.6f) * h * 0.012f
            path.lineTo(x, y)
            x += step
        }
        x = w + step
        while (x >= -step) {
            val y = base + thick + sin(x / w * 2f * PI.toFloat() * (0.9f + 0.2f * k) + t * (0.28f + 0.08f * k) + k) * h * 0.05f
            path.lineTo(x, y)
            x -= step
        }
        path.close()
        drawPath(
            path,
            Brush.verticalGradient(
                0f to color.copy(alpha = 0f),
                0.45f to color.copy(alpha = 0.32f * alpha),
                1f to color.copy(alpha = 0f),
                startY = base - h * 0.08f,
                endY = base + thick + h * 0.08f
            )
        )
    }
}

private fun DrawScope.drawStars(p: LivePalette, t: Float, alpha: Float, n: Int) {
    val dp = density
    for (i in 0 until n) {
        val depth = 0.3f + 0.7f * rnd(i, 3)
        val x = frac(rnd(i, 1) - t * 0.012f * depth) * size.width
        val y = rnd(i, 2) * size.height
        val twinkle = 0.55f + 0.45f * sin(t * (1.2f + 2f * rnd(i, 4)) + i)
        val color = if (i % 7 == 0) p.primary else if (i % 11 == 0) p.tertiary else p.ink
        drawCircle(color.copy(alpha = (0.35f + 0.6f * depth) * twinkle * alpha), radius = (0.6f + 1.4f * depth) * dp, center = Offset(x, y))
    }
}

private fun DrawScope.drawRain(p: LivePalette, t: Float, alpha: Float, n: Int) {
    val dp = density
    val slant = 0.18f
    for (i in 0 until n) {
        val depth = 0.35f + 0.65f * rnd(i, 3)
        val len = (12f + 20f * depth) * dp
        val fall = size.height + len
        val y = frac(rnd(i, 2) + t * (0.45f + 0.6f * depth)) * fall - len
        val x = rnd(i, 1) * (size.width + size.height * slant) - y * slant
        drawLine(
            (if (i % 5 == 0) p.primary else p.ink).copy(alpha = 0.10f + 0.22f * depth * alpha),
            start = Offset(x, y),
            end = Offset(x - len * slant, y + len),
            strokeWidth = (0.8f + 0.8f * depth) * dp,
            cap = StrokeCap.Round
        )
    }
}

private fun DrawScope.drawSnow(p: LivePalette, t: Float, alpha: Float, n: Int) {
    val dp = density
    for (i in 0 until n) {
        val depth = 0.3f + 0.7f * rnd(i, 3)
        val y = frac(rnd(i, 2) + t * 0.05f * (0.5f + depth)) * (size.height + 20f * dp) - 10f * dp
        val x = rnd(i, 1) * size.width + sin(t * (0.6f + rnd(i, 4)) + i) * 14f * dp * depth
        drawCircle((if (i % 9 == 0) p.tertiary else p.ink).copy(alpha = (0.25f + 0.5f * depth) * alpha), radius = (1.2f + 2.6f * depth) * dp, center = Offset(x, y))
    }
}

private fun DrawScope.drawFireflies(p: LivePalette, t: Float, alpha: Float, n: Int) {
    val dp = density
    for (i in 0 until n) {
        val cx = rnd(i, 1) * size.width
        val cy = rnd(i, 2) * size.height
        val ax = (20f + 60f * rnd(i, 3)) * dp
        val ay = (14f + 40f * rnd(i, 4)) * dp
        val sp = 0.15f + 0.25f * rnd(i, 5)
        val x = cx + sin(t * sp + i * 1.3f) * ax
        val y = cy + cos(t * sp * 1.3f + i) * ay
        val pulse = (0.5f + 0.5f * sin(t * (1.1f + rnd(i, 6)) + i * 2.1f)).let { it * it }
        val color = if (i % 3 == 0) p.tertiary else p.primary
        val r = (10f + 8f * rnd(i, 7)) * dp
        drawCircle(
            Brush.radialGradient(listOf(color.copy(alpha = 0.55f * pulse * alpha), color.copy(alpha = 0f)), center = Offset(x, y), radius = r),
            radius = r,
            center = Offset(x, y)
        )
        drawCircle(Color.White.copy(alpha = 0.7f * pulse * alpha), radius = 1.4f * dp, center = Offset(x, y))
    }
}

private fun DrawScope.drawSynthGrid(p: LivePalette, t: Float, alpha: Float, lines: Int) {
    val w = size.width
    val h = size.height
    val horizon = h * 0.58f
    // Sun
    val sunR = minOf(w, h) * 0.16f
    val sunC = Offset(w / 2f, horizon - sunR * 0.35f)
    drawCircle(
        Brush.verticalGradient(listOf(p.tertiary.copy(alpha = 0.55f * alpha), p.primary.copy(alpha = 0.35f * alpha)), startY = sunC.y - sunR, endY = sunC.y + sunR),
        radius = sunR,
        center = sunC
    )
    // Floor glow
    drawRect(
        Brush.verticalGradient(listOf(p.primary.copy(alpha = 0.16f * alpha), Color.Transparent), startY = horizon, endY = h),
        topLeft = Offset(0f, horizon),
        size = Size(w, h - horizon)
    )
    val lineColor = p.primary.copy(alpha = 0.5f * alpha)
    val stroke = 1.2f * density
    // Horizontal lines rushing towards the viewer.
    for (i in 0 until lines) {
        val z = frac(i.toFloat() / lines - t * 0.12f)
        val y = horizon + (h - horizon) * z * z
        drawLine(lineColor.copy(alpha = lineColor.alpha * (0.2f + 0.8f * z)), Offset(0f, y), Offset(w, y), strokeWidth = stroke)
    }
    // Vertical lines converging on the vanishing point.
    val columns = 14
    for (i in -columns..columns) {
        val bottomX = w / 2f + i * (w / columns) * 1.6f
        drawLine(lineColor.copy(alpha = lineColor.alpha * 0.7f), Offset(w / 2f + i * w * 0.012f, horizon), Offset(bottomX, h), strokeWidth = stroke)
    }
}

private fun DrawScope.drawWaves(p: LivePalette, t: Float, alpha: Float) {
    val w = size.width
    val h = size.height
    val step = (w / 60f).coerceAtLeast(6f)
    val colors = listOf(p.primary, p.tertiary, p.secondary)
    colors.forEachIndexed { k, color ->
        val base = h * (0.62f + 0.1f * k)
        val amp = h * (0.035f - 0.006f * k)
        val path = Path()
        path.moveTo(0f, h)
        var x = 0f
        while (x <= w + step) {
            val y = base + sin(x / w * 2f * PI.toFloat() * (1.3f + 0.4f * k) + t * (0.5f - 0.1f * k) + k * 2f) * amp
            path.lineTo(x, y)
            x += step
        }
        path.lineTo(w, h)
        path.close()
        drawPath(path, Brush.verticalGradient(listOf(color.copy(alpha = (0.16f + 0.04f * k) * alpha), color.copy(alpha = 0.03f * alpha)), startY = base - amp, endY = h))
    }
}

private fun DrawScope.drawBokeh(p: LivePalette, t: Float, alpha: Float, n: Int) {
    val dp = density
    val colors = listOf(p.primary, p.tertiary, p.secondary)
    for (i in 0 until n) {
        val r = (26f + 70f * rnd(i, 3)) * dp
        val x = frac(rnd(i, 1) + t * 0.006f * (0.5f + rnd(i, 4))) * (size.width + 2 * r) - r
        val y = rnd(i, 2) * size.height + sin(t * 0.2f + i) * 12f * dp
        val color = colors[i % 3]
        val a = (0.07f + 0.1f * rnd(i, 5)) * alpha
        drawCircle(Brush.radialGradient(listOf(color.copy(alpha = a), color.copy(alpha = a * 0.6f), color.copy(alpha = 0f)), center = Offset(x, y), radius = r), radius = r, center = Offset(x, y))
    }
}

private fun DrawScope.drawCodeRain(p: LivePalette, t: Float, alpha: Float, densityValue: Float) {
    val dp = density
    val cell = 14f * dp
    val columns = (size.width / cell).toInt().coerceAtLeast(1)
    val rows = (size.height / cell).toInt() + 2
    val used = (0.25f + 0.55f * densityValue)
    for (c in 0 until columns) {
        if (rnd(c, 9) > used) continue
        val speed = 3f + 6f * rnd(c, 1)
        val trail = 6 + (10 * rnd(c, 2)).toInt()
        val head = frac(rnd(c, 3) + t * speed / rows) * (rows + trail)
        for (k in 0 until trail) {
            val row = floor(head) - k
            if (row < 0 || row > rows) continue
            val fade = 1f - k.toFloat() / trail
            val flicker = if (rnd(c * 131 + row.toInt(), floor(t * 6f).toInt() and 7) > 0.85f) 0.4f else 1f
            val color = if (k == 0) p.ink else p.primary
            val glyphW = cell * (0.35f + 0.35f * rnd(c * 17 + row.toInt(), 4))
            drawRect(
                color.copy(alpha = (if (k == 0) 0.75f else 0.45f) * fade * flicker * alpha),
                topLeft = Offset(c * cell + (cell - glyphW) / 2f, row * cell + cell * 0.2f),
                size = Size(glyphW, cell * 0.6f)
            )
        }
    }
}

private fun DrawScope.drawEmbers(p: LivePalette, t: Float, alpha: Float, n: Int) {
    val dp = density
    for (i in 0 until n) {
        val depth = 0.3f + 0.7f * rnd(i, 3)
        val life = frac(rnd(i, 2) + t * 0.07f * (0.6f + depth))
        val y = size.height * (1.05f - life * 1.1f)
        val x = rnd(i, 1) * size.width + sin(t * 0.9f + i) * 18f * dp * depth
        val fade = sin(life * PI.toFloat())
        val flicker = 0.7f + 0.3f * abs(sin(t * 7f + i * 3.1f))
        val color = if (i % 3 == 0) p.tertiary else p.primary
        drawCircle(color.copy(alpha = 0.75f * fade * flicker * alpha), radius = (0.9f + 1.8f * depth) * dp, center = Offset(x, y))
    }
}
