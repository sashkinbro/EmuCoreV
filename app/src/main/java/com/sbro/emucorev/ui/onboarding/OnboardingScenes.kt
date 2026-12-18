package com.sbro.emucorev.ui.onboarding

import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RadialGradient
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.SweepGradient
import android.graphics.Typeface
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas as ComposeCanvas
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import com.sbro.emucorev.ui.theme.neon.neonShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.ui.common.helppreview.MiniScene
import com.sbro.emucorev.ui.common.helppreview.SceneOptions
import com.sbro.emucorev.ui.common.helppreview.SceneStyle
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/** The animated picture at the top of an onboarding page. */
internal enum class OnboardingScene { Welcome, Emulation, Library, Cloud, Account, Pro, Arcade }

/**
 * A small looping animation that shows what an onboarding page is about, drawn in code like the setting
 * help previews. [compact] is for pages that have cards under the picture, so it takes less height there
 * (portrait only: in landscape every page shows the same size).
 */
@Composable
internal fun OnboardingSceneCard(scene: OnboardingScene, modifier: Modifier = Modifier, compact: Boolean = false) {
    var time by remember { mutableFloatStateOf(0f) }
    LaunchedEffect(scene) {
        val start = withFrameNanos { it }
        while (true) {
            withFrameNanos { now -> time = (now - start) / 1_000_000_000f }
        }
    }
    val primary = MaterialTheme.colorScheme.primary.toArgb()
    val tertiary = MaterialTheme.colorScheme.tertiary.toArgb()
    val renderer = remember(scene) { OnboardingSceneRenderer(scene) }
    val configuration = LocalConfiguration.current
    val landscape = configuration.screenWidthDp > configuration.screenHeightDp
    val aspect = if (compact && !landscape) 2f else 16f / 10f
    // Keep the picture inside a share of the screen height, so a short window never loses the title.
    val share = if (compact) 0.2f else 0.3f
    val maxWidth: Dp = min(if (compact) 320f else 380f, configuration.screenHeightDp * share * aspect).dp
    // In landscape these one-column pages show the picture at one size on every animated page: the height left
    // above the buttons once the title and text under it are counted (a fixed reserve, so it never varies by page).
    val landscapeWidth: Dp = (((configuration.screenHeightDp - LandscapeButtonsReserveDp - LandscapeTextReserveDp)
        .coerceIn(110, 300)) * aspect).dp
    val shape = neonShape(24.dp)
    Surface(
        // The cap goes first: a fillMaxWidth from the caller would otherwise pin the width and the cap would do nothing.
        modifier = (if (landscape) Modifier.width(landscapeWidth) else Modifier.widthIn(max = maxWidth)).then(modifier),
        shape = shape,
        color = Color.Black,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.35f))
    ) {
        ComposeCanvas(
            Modifier
                .fillMaxWidth()
                .aspectRatio(aspect)
                .clip(shape)
        ) {
            val t = time
            drawIntoCanvas { canvas ->
                renderer.draw(canvas.nativeCanvas, size.width, size.height, t, density, primary, tertiary)
            }
        }
    }
}

/** Height of the page indicator and the Back/Next buttons under the pages, and of the title and text under a picture. */
private const val LandscapeButtonsReserveDp = 150 + 32
private const val LandscapeTextReserveDp = 132

private class OnboardingSceneRenderer(private val scene: OnboardingScene) {
    private val mini = MiniScene()
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeCap = Paint.Cap.ROUND; strokeJoin = Paint.Join.ROUND }
    private val text = Paint(Paint.ANTI_ALIAS_FLAG).apply { typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD); textAlign = Paint.Align.CENTER }
    private val path = Path()
    private val path2 = Path()
    private val rect = RectF()
    private var d = 1f

    fun draw(c: Canvas, w: Float, h: Float, t: Float, density: Float, primary: Int, tertiary: Int) {
        d = density
        when (scene) {
            OnboardingScene.Welcome -> welcome(c, w, h, t, primary, tertiary)
            OnboardingScene.Emulation -> emulation(c, w, h, t, primary, tertiary)
            OnboardingScene.Library -> library(c, w, h, t, primary)
            OnboardingScene.Cloud -> cloud(c, w, h, t, primary)
            OnboardingScene.Account -> account(c, w, h, t, primary, tertiary)
            OnboardingScene.Pro -> pro(c, w, h, t, primary)
            OnboardingScene.Arcade -> arcade(c, w, h, t, primary, tertiary)
        }
    }

    // ---- shared bits ----

    private fun backdrop(c: Canvas, w: Float, h: Float, accent: Int) {
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(0f, 0f, 0f, h, mix(0xFF0B0E16.toInt(), accent, 0.22f), 0xFF06070B.toInt(), Shader.TileMode.CLAMP)
        c.drawRect(0f, 0f, w, h, fill)
        fill.color = 0xFF000000.toInt()
        fill.shader = RadialGradient(w * 0.5f, h * 0.35f, max(w, h) * 0.6f, withAlpha(accent, 0.28f), 0, Shader.TileMode.CLAMP)
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = null
    }

    private fun star(p: Path, cx: Float, cy: Float, outer: Float, inner: Float, points: Int, rot: Float) {
        p.reset()
        for (i in 0 until points * 2) {
            val r = if (i % 2 == 0) outer else inner
            val a = rot - PI.toFloat() / 2 + i * PI.toFloat() / points
            val x = cx + cos(a) * r
            val y = cy + sin(a) * r
            if (i == 0) p.moveTo(x, y) else p.lineTo(x, y)
        }
        p.close()
    }

    private fun sparkle(c: Canvas, cx: Float, cy: Float, r: Float, color: Int) {
        star(path2, cx, cy, r, r * 0.28f, 4, 0f)
        fill.color = color
        c.drawPath(path2, fill)
    }

    // ---- Welcome: grip halves dock onto a phone, the screen boots and the buttons start to play ----

    private fun welcome(c: Canvas, w: Float, h: Float, t: Float, accent: Int, second: Int) {
        backdrop(c, w, h, accent)
        val period = 6f
        val p = (t % period) / period
        val dock = ease(((p - 0.04f) / 0.22f).coerceIn(0f, 1f)) * (1f - ease(((p - 0.9f) / 0.1f).coerceIn(0f, 1f)))
        val power = ((p - 0.3f) / 0.12f).coerceIn(0f, 1f) * (1f - ((p - 0.88f) / 0.06f).coerceIn(0f, 1f))
        val cx = w / 2
        val cy = h * 0.52f
        val sw = h * 0.9f
        val sh = h * 0.44f
        // Floor glow.
        fill.color = 0xFF000000.toInt()
        fill.shader = RadialGradient(cx, cy + sh * 0.85f, sw * 0.8f, withAlpha(accent, 0.18f + 0.25f * power), 0, Shader.TileMode.CLAMP)
        c.drawOval(cx - sw, cy + sh * 0.55f, cx + sw, cy + sh * 1.15f, fill)
        fill.shader = null
        // Grip halves, sliding in from the sides.
        val gw = sh * 0.62f
        val travel = w * 0.5f
        for (side in 0..1) {
            val dir = if (side == 0) -1f else 1f
            val attach = cx + dir * (sw / 2 + gw / 2 - 2 * d)
            val gx = attach + dir * travel * (1f - dock)
            rect.set(gx - gw / 2, cy - sh * 0.58f, gx + gw / 2, cy + sh * 0.58f)
            path.reset()
            val rIn = 6 * d
            val rOut = sh * 0.42f
            val radii = if (side == 0) floatArrayOf(rOut, rOut, rIn, rIn, rIn, rIn, rOut, rOut) else floatArrayOf(rIn, rIn, rOut, rOut, rOut, rOut, rIn, rIn)
            path.addRoundRect(rect, radii, Path.Direction.CW)
            fill.color = 0xFF000000.toInt()
            fill.shader = LinearGradient(0f, rect.top, 0f, rect.bottom, 0xFF2B3040.toInt(), 0xFF161A24.toInt(), Shader.TileMode.CLAMP)
            c.drawPath(path, fill)
            fill.shader = null
            stroke.color = withAlpha(if (side == 0) accent else second, 0.35f + 0.5f * power)
            stroke.strokeWidth = 1.5f * d
            c.drawPath(path, stroke)
            val stickY = if (side == 0) cy - sh * 0.2f else cy + sh * 0.22f
            val clusterY = if (side == 0) cy + sh * 0.22f else cy - sh * 0.2f
            // Thumbstick, tilting while the game runs.
            val tilt = power * gw * 0.08f
            val ox = sin(t * (if (side == 0) 2.1f else 1.6f)) * tilt
            val oy = cos(t * (if (side == 0) 1.7f else 2.4f)) * tilt
            fill.color = 0xFF0E1118.toInt()
            c.drawCircle(gx, stickY, gw * 0.27f, fill)
            fill.color = 0xFF3A4152.toInt()
            c.drawCircle(gx + ox, stickY + oy, gw * 0.19f, fill)
            stroke.color = withAlpha(0xFFFFFFFF.toInt(), 0.18f)
            stroke.strokeWidth = 1f * d
            c.drawCircle(gx + ox, stickY + oy, gw * 0.13f, stroke)
            if (side == 0) {
                // D-pad.
                val a = gw * 0.11f
                fill.color = 0xFF0E1118.toInt()
                rect.set(gx - a * 2.6f, clusterY - a, gx + a * 2.6f, clusterY + a)
                c.drawRoundRect(rect, a * 0.5f, a * 0.5f, fill)
                rect.set(gx - a, clusterY - a * 2.6f, gx + a, clusterY + a * 2.6f)
                c.drawRoundRect(rect, a * 0.5f, a * 0.5f, fill)
                val dirLit = floor(t * 1.3f).toInt() % 4
                if (power > 0.5f) {
                    fill.color = withAlpha(accent, power)
                    val (lx, ly) = when (dirLit) { 0 -> 0f to -1.6f; 1 -> 1.6f to 0f; 2 -> 0f to 1.6f; else -> -1.6f to 0f }
                    c.drawCircle(gx + lx * a, clusterY + ly * a, a * 0.55f, fill)
                }
            } else {
                // Four face buttons, one pressed at a time.
                val colors = intArrayOf(0xFF4ADE80.toInt(), 0xFFF87171.toInt(), 0xFF60A5FA.toInt(), 0xFFF472B6.toInt())
                val gap = gw * 0.17f
                val pos = arrayOf(floatArrayOf(0f, -1f), floatArrayOf(1f, 0f), floatArrayOf(0f, 1f), floatArrayOf(-1f, 0f))
                val beat = t * 1.8f
                val active = floor(beat).toInt() % 4
                val k = beat - floor(beat)
                for (i in 0 until 4) {
                    val bx = gx + pos[i][0] * gap
                    val by = clusterY + pos[i][1] * gap
                    val lit = power > 0.5f && i == active && k < 0.5f
                    fill.color = if (lit) colors[i] else withAlpha(colors[i], 0.3f + 0.25f * power)
                    c.drawCircle(bx, by, gw * (if (lit) 0.075f else 0.085f), fill)
                    if (power > 0.5f && i == active) {
                        stroke.color = withAlpha(colors[i], (1f - k) * 0.8f * power)
                        stroke.strokeWidth = 1.2f * d
                        c.drawCircle(bx, by, gw * 0.085f * (1f + k * 1.5f), stroke)
                    }
                }
            }
        }
        // Phone.
        rect.set(cx - sw / 2, cy - sh / 2, cx + sw / 2, cy + sh / 2)
        fill.color = 0xFF0B0D12.toInt()
        c.drawRoundRect(rect, 12 * d, 12 * d, fill)
        stroke.color = 0x55FFFFFF
        stroke.strokeWidth = 1.5f * d
        c.drawRoundRect(rect, 12 * d, 12 * d, stroke)
        val inset = 4 * d
        rect.set(cx - sw / 2 + inset, cy - sh / 2 + inset, cx + sw / 2 - inset, cy + sh / 2 - inset)
        c.save()
        path2.reset()
        path2.addRoundRect(rect, 9 * d, 9 * d, Path.Direction.CW)
        c.clipPath(path2)
        if (power > 0f) {
            fill.color = 0xFF000000.toInt()
            fill.shader = LinearGradient(rect.left, rect.top, rect.right, rect.bottom, withAlpha(mix(0xFF0B1022.toInt(), accent, 0.45f), power), withAlpha(mix(0xFF120A1E.toInt(), second, 0.35f), power), Shader.TileMode.CLAMP)
            c.drawRect(rect, fill)
            fill.shader = null
            // Rising sparks.
            for (k in 0 until 18) {
                val seed = k * 37.17f
                val x = rect.left + ((seed * 13.3f) % 1f + (k * 0.618f) % 1f) % 1f * rect.width()
                val y = rect.bottom - ((t * (0.12f + (k % 5) * 0.03f) + k * 0.13f) % 1f) * rect.height() * 1.1f
                fill.color = withAlpha(if (k % 3 == 0) second else 0xFFFFFFFF.toInt(), power * (0.25f + 0.35f * ((k % 4) / 3f)))
                c.drawCircle(x, y, (1f + (k % 3)) * d * 0.8f, fill)
            }
            // Boot ring, then a steady play mark.
            val boot = ((p - 0.3f) / 0.18f).coerceIn(0f, 1f)
            val ringR = rect.height() * (0.2f + 0.9f * boot)
            stroke.color = withAlpha(0xFFFFFFFF.toInt(), (1f - boot) * 0.8f)
            stroke.strokeWidth = 3f * d
            c.drawCircle(cx, cy, ringR, stroke)
            val mark = rect.height() * 0.2f * (1f + 0.05f * sin(t * 3f))
            stroke.color = withAlpha(accent, power)
            stroke.strokeWidth = 2.5f * d
            c.drawCircle(cx, cy, mark * 1.25f, stroke)
            path.reset()
            path.moveTo(cx - mark * 0.4f, cy - mark * 0.6f)
            path.lineTo(cx + mark * 0.65f, cy)
            path.lineTo(cx - mark * 0.4f, cy + mark * 0.6f)
            path.close()
            fill.color = withAlpha(0xFFFFFFFF.toInt(), power)
            c.drawPath(path, fill)
        }
        c.restore()
        // Glass reflection.
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(rect.left, rect.top, rect.left + rect.width() * 0.5f, rect.bottom, 0x1FFFFFFF, 0, Shader.TileMode.CLAMP)
        c.drawRoundRect(rect, 9 * d, 9 * d, fill)
        fill.shader = null
    }

    // ---- Emulation: a chip with pulses racing along its traces and a steady frame-time line ----

    private val traces: List<FloatArray> = listOf(
        floatArrayOf(-0.5f, -0.25f, -0.75f, -0.25f, -0.85f, -0.55f, -1.4f, -0.55f),
        floatArrayOf(-0.5f, 0f, -1.4f, 0f),
        floatArrayOf(-0.5f, 0.25f, -0.7f, 0.25f, -0.85f, 0.6f, -1.4f, 0.6f),
        floatArrayOf(0.5f, -0.25f, 0.8f, -0.25f, 0.95f, -0.6f, 1.4f, -0.6f),
        floatArrayOf(0.5f, 0.1f, 1.4f, 0.1f),
        floatArrayOf(0.5f, 0.3f, 0.7f, 0.3f, 0.82f, 0.62f, 1.4f, 0.62f),
        floatArrayOf(-0.2f, -0.5f, -0.2f, -0.72f, -0.45f, -0.95f, -0.45f, -1.3f),
        floatArrayOf(0.15f, -0.5f, 0.15f, -1.3f),
        floatArrayOf(-0.15f, 0.5f, -0.15f, 0.8f, -0.4f, 1.05f, -0.4f, 1.3f),
        floatArrayOf(0.25f, 0.5f, 0.25f, 0.75f, 0.5f, 1f, 0.5f, 1.3f)
    )

    private fun emulation(c: Canvas, w: Float, h: Float, t: Float, accent: Int, second: Int) {
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(0f, 0f, 0f, h, 0xFF07130F.toInt(), 0xFF050A09.toInt(), Shader.TileMode.CLAMP)
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = null
        val cx = w * 0.4f
        val cy = h * 0.5f
        val s = h * 0.36f
        val green = 0xFF34D399.toInt()
        // Traces with pulses.
        for ((i, tr) in traces.withIndex()) {
            path.reset()
            path.moveTo(cx + tr[0] * s, cy + tr[1] * s)
            var j = 2
            while (j < tr.size) { path.lineTo(cx + tr[j] * s, cy + tr[j + 1] * s); j += 2 }
            stroke.color = withAlpha(green, 0.22f)
            stroke.strokeWidth = 1.6f * d
            c.drawPath(path, stroke)
            val ex = cx + tr[tr.size - 2] * s
            val ey = cy + tr[tr.size - 1] * s
            fill.color = withAlpha(green, 0.4f)
            c.drawCircle(ex, ey, 2.4f * d, fill)
            val q = (t * 0.55f + i * 0.37f) % 1f
            val pos = pointOn(tr, q)
            val tail = pointOn(tr, max(0f, q - 0.12f))
            stroke.color = 0xFF000000.toInt()
            stroke.shader = LinearGradient(cx + tail[0] * s, cy + tail[1] * s, cx + pos[0] * s, cy + pos[1] * s, 0, if (i % 3 == 0) accent else green, Shader.TileMode.CLAMP)
            stroke.strokeWidth = 2.4f * d
            path2.reset()
            var started = false
            for (k in 0..8) {
                val pt = pointOn(tr, max(0f, q - 0.12f) + (q - max(0f, q - 0.12f)) * k / 8f)
                if (!started) { path2.moveTo(cx + pt[0] * s, cy + pt[1] * s); started = true } else path2.lineTo(cx + pt[0] * s, cy + pt[1] * s)
            }
            c.drawPath(path2, stroke)
            stroke.shader = null
            fill.color = 0xFFFFFFFF.toInt()
            c.drawCircle(cx + pos[0] * s, cy + pos[1] * s, 1.8f * d, fill)
        }
        // Chip body with pins.
        val half = s * 0.5f
        fill.color = 0xFFB8C2CC.toInt()
        for (k in 0 until 6) {
            val off = -half + half * 2 * (k + 0.5f) / 6f
            c.drawRect(cx + off - 1.4f * d, cy - half - 4 * d, cx + off + 1.4f * d, cy - half, fill)
            c.drawRect(cx + off - 1.4f * d, cy + half, cx + off + 1.4f * d, cy + half + 4 * d, fill)
            c.drawRect(cx - half - 4 * d, cy + off - 1.4f * d, cx - half, cy + off + 1.4f * d, fill)
            c.drawRect(cx + half, cy + off - 1.4f * d, cx + half + 4 * d, cy + off + 1.4f * d, fill)
        }
        rect.set(cx - half, cy - half, cx + half, cy + half)
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(rect.left, rect.top, rect.right, rect.bottom, 0xFF2A2F3A.toInt(), 0xFF14171E.toInt(), Shader.TileMode.CLAMP)
        c.drawRoundRect(rect, 6 * d, 6 * d, fill)
        fill.shader = null
        val glow = 0.55f + 0.45f * sin(t * 2.6f)
        val core = half * 0.52f
        fill.color = 0xFF000000.toInt()
        fill.shader = RadialGradient(cx, cy, core * 2.2f, withAlpha(accent, 0.55f * glow), 0, Shader.TileMode.CLAMP)
        c.drawCircle(cx, cy, core * 2.2f, fill)
        fill.shader = null
        rect.set(cx - core, cy - core, cx + core, cy + core)
        fill.color = mix(0xFF1C2330.toInt(), accent, 0.35f + 0.25f * glow)
        c.drawRoundRect(rect, 3 * d, 3 * d, fill)
        stroke.color = withAlpha(0xFFFFFFFF.toInt(), 0.25f)
        stroke.strokeWidth = 0.8f * d
        for (k in 1 until 4) {
            val o = -core + core * 2 * k / 4f
            c.drawLine(cx + o, cy - core, cx + o, cy + core, stroke)
            c.drawLine(cx - core, cy + o, cx + core, cy + o, stroke)
        }
        // Frame-time panel.
        val pl = w * 0.66f
        val pr = w * 0.95f
        val pt = h * 0.2f
        val pb = h * 0.8f
        rect.set(pl, pt, pr, pb)
        fill.color = 0xCC0D1512.toInt()
        c.drawRoundRect(rect, 10 * d, 10 * d, fill)
        stroke.color = withAlpha(green, 0.3f)
        stroke.strokeWidth = 1f * d
        c.drawRoundRect(rect, 10 * d, 10 * d, stroke)
        text.color = 0xFFFFFFFF.toInt()
        text.textSize = (pb - pt) * 0.3f
        c.drawText("60", (pl + pr) / 2, pt + (pb - pt) * 0.42f, text)
        text.textSize = (pb - pt) * 0.1f
        text.color = withAlpha(green, 0.9f)
        c.drawText("FPS", (pl + pr) / 2, pt + (pb - pt) * 0.56f, text)
        val gl = pl + 8 * d
        val gr = pr - 8 * d
        val gy = pt + (pb - pt) * 0.8f
        stroke.color = withAlpha(green, 0.25f)
        c.drawLine(gl, gy, gr, gy, stroke)
        path.reset()
        for (k in 0..40) {
            val x = gl + (gr - gl) * k / 40f
            val jitter = sin((k + t * 14f) * 1.7f) * sin((k + t * 9f) * 0.61f) * 1.6f * d
            if (k == 0) path.moveTo(x, gy + jitter) else path.lineTo(x, gy + jitter)
        }
        stroke.color = green
        stroke.strokeWidth = 1.6f * d
        c.drawPath(path, stroke)
        fill.color = 0xFFFFFFFF.toInt()
        val dotX = gl + (gr - gl) * ((t * 0.5f) % 1f)
        c.drawCircle(dotX, gy, 2f * d, fill)
    }

    /** A point at [q] (0..1) along a polyline given as x,y pairs, measured by length. */
    private fun pointOn(tr: FloatArray, q: Float): FloatArray {
        var total = 0f
        var j = 2
        while (j < tr.size) { total += kotlin.math.hypot(tr[j] - tr[j - 2], tr[j + 1] - tr[j - 1]); j += 2 }
        var left = q.coerceIn(0f, 1f) * total
        j = 2
        while (j < tr.size) {
            val seg = kotlin.math.hypot(tr[j] - tr[j - 2], tr[j + 1] - tr[j - 1])
            if (left <= seg || j == tr.size - 2) {
                val f = if (seg > 0f) (left / seg).coerceIn(0f, 1f) else 0f
                return floatArrayOf(tr[j - 2] + (tr[j] - tr[j - 2]) * f, tr[j - 1] + (tr[j + 1] - tr[j - 1]) * f)
            }
            left -= seg
            j += 2
        }
        return floatArrayOf(tr[tr.size - 2], tr[tr.size - 1])
    }

    // ---- Library: covers flip in one by one, a favourite gets its heart, then they turn back ----

    private val coverPalettes = intArrayOf(
        0xFFF97316.toInt(), 0xFF7C2D12.toInt(),
        0xFF22D3EE.toInt(), 0xFF0E3A5B.toInt(),
        0xFFA3E635.toInt(), 0xFF1A3B1F.toInt(),
        0xFFF43F5E.toInt(), 0xFF3B0A1A.toInt(),
        0xFFFACC15.toInt(), 0xFF3D2A05.toInt(),
        0xFF38BDF8.toInt(), 0xFF101C3A.toInt(),
        0xFFE879F9.toInt(), 0xFF2A0F3A.toInt(),
        0xFF2DD4BF.toInt(), 0xFF0B2E2B.toInt()
    )

    private fun library(c: Canvas, w: Float, h: Float, t: Float, accent: Int) {
        backdrop(c, w, h, accent)
        val period = 7f
        val round = floor(t / period).toInt()
        val p = (t % period) / period
        val cols = 5
        val rows = 2
        val gap = w * 0.025f
        val ch = (h - gap * 4) / rows
        val cw = ch * 0.7f
        val gridW = cols * cw + (cols - 1) * gap
        val left = (w - gridW) / 2
        val top = (h - (rows * ch + (rows - 1) * gap)) / 2
        val fav = (round * 3 + 2) % (cols * rows)
        for (r in 0 until rows) for (col in 0 until cols) {
            val i = r * cols + col
            val x = left + col * (cw + gap)
            val y = top + r * (ch + gap)
            val inAt = 0.03f + i * 0.035f
            val outAt = 0.86f + i * 0.012f
            val flipIn = ease(((p - inAt) / 0.08f).coerceIn(0f, 1f))
            val flipOut = ease(((p - outAt) / 0.06f).coerceIn(0f, 1f))
            val angle = flipIn * (1f - flipOut) // 0 = back, 1 = cover
            val sx = abs(cos(angle * PI.toFloat()))
            val lift = if (i == fav) ease(((p - 0.5f) / 0.08f).coerceIn(0f, 1f)) * (1f - flipOut) else 0f
            c.save()
            c.translate(x + cw / 2, y + ch / 2)
            c.scale(sx * (1f + 0.08f * lift), 1f + 0.08f * lift)
            c.translate(-cw / 2, -ch / 2)
            if (angle < 0.5f) {
                rect.set(0f, 0f, cw, ch)
                fill.color = 0xFF000000.toInt()
                fill.shader = LinearGradient(0f, 0f, cw, ch, mix(0xFF1A1F2B.toInt(), accent, 0.35f), 0xFF11141B.toInt(), Shader.TileMode.CLAMP)
                c.drawRoundRect(rect, 6 * d, 6 * d, fill)
                fill.shader = null
                stroke.color = withAlpha(accent, 0.5f)
                stroke.strokeWidth = 1.2f * d
                c.drawCircle(cw / 2, ch / 2, cw * 0.22f, stroke)
                c.drawCircle(cw / 2, ch / 2, cw * 0.08f, stroke)
            } else {
                coverArt(c, 0f, 0f, cw, ch, round * 7 + i * 3, t)
            }
            c.restore()
            if (lift > 0f) {
                stroke.color = withAlpha(accent, lift)
                stroke.strokeWidth = 2f * d
                rect.set(x - 3 * d - cw * 0.04f * lift, y - 3 * d - ch * 0.04f * lift, x + cw + 3 * d + cw * 0.04f * lift, y + ch + 3 * d + ch * 0.04f * lift)
                c.drawRoundRect(rect, 8 * d, 8 * d, stroke)
                val pop = ease(((p - 0.56f) / 0.07f).coerceIn(0f, 1f)) * (1f - flipOut)
                if (pop > 0f) {
                    val hx = x + cw - 2 * d
                    val hy = y + 4 * d
                    val hs = cw * 0.2f * pop * (1f + 0.25f * sin(pop * PI.toFloat()))
                    heart(c, hx, hy, hs, 0xFFF43F5E.toInt())
                    for (k in 0 until 5) {
                        val a = k * 1.256f - 1.2f
                        val rr = hs * (1.2f + pop * 0.8f)
                        sparkle(c, hx + cos(a) * rr, hy + sin(a) * rr, 2.6f * d * pop, withAlpha(0xFFFFFFFF.toInt(), 1f - pop * 0.4f))
                    }
                }
            }
        }
    }

    private fun heart(c: Canvas, x: Float, y: Float, s: Float, color: Int) {
        path.reset()
        path.moveTo(x, y + s * 0.9f)
        path.cubicTo(x - s * 1.4f, y - s * 0.1f, x - s * 0.6f, y - s * 1.1f, x, y - s * 0.35f)
        path.cubicTo(x + s * 0.6f, y - s * 1.1f, x + s * 1.4f, y - s * 0.1f, x, y + s * 0.9f)
        path.close()
        fill.color = color
        c.drawPath(path, fill)
        stroke.color = 0xFFFFFFFF.toInt()
        stroke.strokeWidth = 1.4f * d
        c.drawPath(path, stroke)
    }

    private fun coverArt(c: Canvas, x: Float, y: Float, cw: Float, ch: Float, seed: Int, t: Float) {
        val i = ((seed % 8) + 8) % 8
        val light = coverPalettes[i * 2]
        val dark = coverPalettes[i * 2 + 1]
        c.save()
        rect.set(x, y, x + cw, y + ch)
        path.reset()
        path.addRoundRect(rect, 6 * d, 6 * d, Path.Direction.CW)
        c.clipPath(path)
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(x, y, x, y + ch, dark, mix(dark, light, 0.55f), Shader.TileMode.CLAMP)
        c.drawRect(rect, fill)
        fill.shader = null
        val cx = x + cw / 2
        when (((seed * 5 / 3) % 3 + 3) % 3) {
            0 -> { // sun over hills
                fill.color = light
                c.drawCircle(cx, y + ch * 0.42f, cw * 0.24f, fill)
                fill.color = withAlpha(dark, 0.95f)
                path2.reset()
                path2.moveTo(x, y + ch * 0.72f)
                path2.lineTo(x + cw * 0.35f, y + ch * 0.5f)
                path2.lineTo(x + cw * 0.6f, y + ch * 0.66f)
                path2.lineTo(x + cw * 0.85f, y + ch * 0.52f)
                path2.lineTo(x + cw, y + ch * 0.62f)
                path2.lineTo(x + cw, y + ch)
                path2.lineTo(x, y + ch)
                path2.close()
                c.drawPath(path2, fill)
            }
            1 -> { // speed stripes
                stroke.color = withAlpha(light, 0.9f)
                stroke.strokeWidth = ch * 0.035f
                for (k in 0 until 4) {
                    val yy = y + ch * (0.35f + k * 0.09f)
                    c.drawLine(x - cw * 0.1f + k * cw * 0.08f, yy + cw * 0.2f, x + cw * 1.1f, yy - cw * 0.25f, stroke)
                }
            }
            else -> { // emblem
                fill.color = light
                star(path2, cx, y + ch * 0.5f, cw * 0.28f, cw * 0.12f, 6, t * 0.4f)
                c.drawPath(path2, fill)
                stroke.color = withAlpha(light, 0.5f)
                stroke.strokeWidth = 1.2f * d
                c.drawCircle(cx, y + ch * 0.5f, cw * 0.36f, stroke)
            }
        }
        // Header band and a title strip, like a boxed game.
        fill.color = 0xE6101114.toInt()
        c.drawRect(x, y, x + cw, y + ch * 0.1f, fill)
        fill.color = 0x40FFFFFF
        c.drawRect(x + cw * 0.08f, y + ch * 0.035f, x + cw * 0.36f, y + ch * 0.065f, fill)
        fill.color = 0xD9FFFFFF.toInt()
        rect.set(x + cw * 0.12f, y + ch * 0.8f, x + cw * 0.88f, y + ch * 0.86f)
        c.drawRoundRect(rect, 2 * d, 2 * d, fill)
        fill.color = 0x80FFFFFF.toInt()
        rect.set(x + cw * 0.25f, y + ch * 0.89f, x + cw * 0.75f, y + ch * 0.92f)
        c.drawRoundRect(rect, 2 * d, 2 * d, fill)
        c.restore()
    }

    // ---- Cloud: saves fly from the device into the cloud, the ring fills, a tick lands ----

    private fun cloud(c: Canvas, w: Float, h: Float, t: Float, accent: Int) {
        backdrop(c, w, h, accent)
        val period = 4.2f
        val p = (t % period) / period
        // Device.
        val pw = h * 0.34f
        val ph = h * 0.6f
        val px = w * 0.2f
        val py = h * 0.62f
        rect.set(px - pw / 2, py - ph / 2, px + pw / 2, py + ph / 2)
        fill.color = 0xFF1C2130.toInt()
        c.drawRoundRect(rect, 10 * d, 10 * d, fill)
        stroke.color = 0x66FFFFFF
        stroke.strokeWidth = 1.5f * d
        c.drawRoundRect(rect, 10 * d, 10 * d, stroke)
        for (row in 0 until 3) for (col in 0 until 2) {
            val cx = px - pw * 0.22f + col * pw * 0.44f
            val cy = py - ph * 0.3f + row * ph * 0.28f
            rect.set(cx - pw * 0.17f, cy - ph * 0.11f, cx + pw * 0.17f, cy + ph * 0.11f)
            fill.color = withAlpha(coverPalettes[((row * 2 + col) % 8) * 2], 0.85f)
            c.drawRoundRect(rect, 3 * d, 3 * d, fill)
        }
        // Cloud.
        val cx = w * 0.72f
        val cy = h * 0.4f
        val s = h * 0.15f
        path.reset()
        path.addCircle(cx - s * 0.9f, cy + s * 0.2f, s * 0.7f, Path.Direction.CW)
        path.addCircle(cx, cy - s * 0.2f, s, Path.Direction.CW)
        path.addCircle(cx + s * 0.95f, cy + s * 0.25f, s * 0.65f, Path.Direction.CW)
        rect.set(cx - s * 0.9f, cy + s * 0.1f, cx + s * 0.95f, cy + s * 0.9f)
        path.addRect(rect, Path.Direction.CW)
        fill.color = mix(0xFFFFFFFF.toInt(), accent, 0.25f)
        c.drawPath(path, fill)
        // Dotted route.
        val sx = px
        val sy = py - ph / 2 - 6 * d
        val ex = cx - s * 0.2f
        val ey = cy + s * 0.6f
        val mx = (sx + ex) / 2
        val my = min(sy, ey) - h * 0.22f
        fill.color = 0x40FFFFFF
        for (k in 1 until 14) {
            val q = k / 14f
            c.drawCircle(bez(sx, mx, ex, q), bez(sy, my, ey, q), 1.4f * d, fill)
        }
        // Packets.
        for (k in 0 until 5) {
            val start = k * 0.1f
            val q = ((p - start) / 0.34f)
            if (q !in 0f..1f) continue
            val e = q * q * (3 - 2 * q)
            val x = bez(sx, mx, ex, e)
            val y = bez(sy, my, ey, e)
            val sz = 5.5f * d * (1f - 0.35f * e)
            rect.set(x - sz, y - sz, x + sz, y + sz)
            fill.color = coverPalettes[(k % 8) * 2]
            c.drawRoundRect(rect, 2 * d, 2 * d, fill)
        }
        // Progress ring under the cloud, then the tick.
        val ringR = s * 0.55f
        val rx = cx
        val ry = cy + s * 0.32f
        stroke.strokeWidth = 3f * d
        stroke.color = withAlpha(accent, 0.25f)
        c.drawCircle(rx, ry, ringR, stroke)
        val fillP = min(1f, p / 0.78f)
        stroke.color = accent
        rect.set(rx - ringR, ry - ringR, rx + ringR, ry + ringR)
        c.drawArc(rect, -90f, 360f * fillP, false, stroke)
        if (p > 0.78f) {
            val q = min(1f, (p - 0.78f) / 0.1f)
            val pop = 1f + 0.25f * sin(q * PI.toFloat())
            stroke.strokeWidth = 3.4f * d
            c.save()
            c.scale(pop, pop, rx, ry)
            path2.reset()
            path2.moveTo(rx - ringR * 0.45f, ry + ringR * 0.02f)
            path2.lineTo(rx - ringR * 0.1f, ry + ringR * 0.36f)
            path2.lineTo(rx + ringR * 0.5f, ry - ringR * 0.3f)
            c.drawPath(path2, stroke)
            c.restore()
            for (k in 0 until 3) {
                val a = k * 2.1f + 0.4f
                sparkle(c, rx + cos(a) * ringR * (1.5f + q * 0.4f), ry + sin(a) * ringR * (1.5f + q * 0.4f), 4 * d * q, withAlpha(0xFFFFFFFF.toInt(), 1f - q * 0.5f))
            }
        }
    }

    private fun bez(a: Float, b: Float, c: Float, q: Float) = (1 - q) * (1 - q) * a + 2 * (1 - q) * q * b + q * q * c

    // ---- Account: a profile card that fills in — ring, level bar, weekly play time, a trophy ----

    private fun account(c: Canvas, w: Float, h: Float, t: Float, accent: Int, second: Int) {
        backdrop(c, w, h, accent)
        val period = 5f
        val p = (t % period) / period
        val cardL = w * 0.1f
        val cardT = h * 0.13f
        val cardR = w * 0.9f
        val cardB = h * 0.87f
        rect.set(cardL, cardT, cardR, cardB)
        fill.color = 0xE61A1E29.toInt()
        c.drawRoundRect(rect, 14 * d, 14 * d, fill)
        stroke.color = 0x33FFFFFF
        stroke.strokeWidth = 1f * d
        c.drawRoundRect(rect, 14 * d, 14 * d, stroke)
        // Avatar with a turning ring.
        val ar = (cardB - cardT) * 0.17f
        val ax = cardL + ar * 1.6f
        val ay = cardT + ar * 1.5f
        stroke.color = 0xFF000000.toInt()
        stroke.shader = SweepGradient(ax, ay, intArrayOf(accent, second, accent), null)
        stroke.strokeWidth = 3f * d
        c.save()
        c.rotate(t * 90f, ax, ay)
        c.drawCircle(ax, ay, ar + 3 * d, stroke)
        c.restore()
        stroke.shader = null
        fill.color = 0xFF2A3142.toInt()
        c.drawCircle(ax, ay, ar, fill)
        fill.color = 0xFFCBD5E1.toInt()
        c.drawCircle(ax, ay - ar * 0.22f, ar * 0.36f, fill)
        rect.set(ax - ar * 0.62f, ay + ar * 0.22f, ax + ar * 0.62f, ay + ar * 1.1f)
        c.save()
        path.reset()
        path.addCircle(ax, ay, ar, Path.Direction.CW)
        c.clipPath(path)
        c.drawOval(rect, fill)
        c.restore()
        // Name and level bar.
        val tx = ax + ar * 1.6f
        rect.set(tx, ay - ar * 0.7f, tx + (cardR - tx) * 0.55f, ay - ar * 0.25f)
        fill.color = 0xD9FFFFFF.toInt()
        c.drawRoundRect(rect, 4 * d, 4 * d, fill)
        val barL = tx
        val barR = cardR - ar * 0.8f
        rect.set(barL, ay + ar * 0.15f, barR, ay + ar * 0.45f)
        fill.color = 0x26FFFFFF
        c.drawRoundRect(rect, 4 * d, 4 * d, fill)
        val xp = min(1f, p / 0.6f)
        rect.set(barL, ay + ar * 0.15f, barL + (barR - barL) * (0.15f + 0.75f * ease(xp)), ay + ar * 0.45f)
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(barL, 0f, barR, 0f, accent, second, Shader.TileMode.CLAMP)
        c.drawRoundRect(rect, 4 * d, 4 * d, fill)
        fill.shader = null
        // Weekly play time.
        val heights = floatArrayOf(0.35f, 0.6f, 0.45f, 0.9f, 0.55f, 1f, 0.7f)
        val chartL = cardL + ar * 0.8f
        val chartR = cardR - ar * 3.2f
        val chartB = cardB - ar * 0.6f
        val chartH = (cardB - cardT) * 0.36f
        val bw = (chartR - chartL) / 7f
        for (k in 0 until 7) {
            val g = ease(((p - 0.08f * k) / 0.35f).coerceIn(0f, 1f))
            val bh = chartH * heights[k] * g
            rect.set(chartL + k * bw + bw * 0.18f, chartB - bh, chartL + (k + 1) * bw - bw * 0.18f, chartB)
            fill.color = if (k == 5) accent else withAlpha(accent, 0.45f)
            c.drawRoundRect(rect, 3 * d, 3 * d, fill)
        }
        // Trophy.
        val q = ((p - 0.55f) / 0.15f).coerceIn(0f, 1f)
        if (q > 0f) {
            val tcx = cardR - ar * 1.7f
            val tcy = chartB - chartH * 0.45f
            val sc = ease(q) * (1f + 0.15f * sin(q * PI.toFloat()))
            c.save()
            c.scale(sc, sc, tcx, tcy)
            val tr = ar * 0.85f
            fill.color = 0xFFFFC94A.toInt()
            path.reset()
            path.moveTo(tcx - tr * 0.6f, tcy - tr * 0.7f)
            path.lineTo(tcx + tr * 0.6f, tcy - tr * 0.7f)
            path.quadTo(tcx + tr * 0.6f, tcy + tr * 0.2f, tcx, tcy + tr * 0.25f)
            path.quadTo(tcx - tr * 0.6f, tcy + tr * 0.2f, tcx - tr * 0.6f, tcy - tr * 0.7f)
            path.close()
            c.drawPath(path, fill)
            rect.set(tcx - tr * 0.1f, tcy + tr * 0.2f, tcx + tr * 0.1f, tcy + tr * 0.55f)
            c.drawRect(rect, fill)
            rect.set(tcx - tr * 0.4f, tcy + tr * 0.55f, tcx + tr * 0.4f, tcy + tr * 0.72f)
            c.drawRoundRect(rect, 2 * d, 2 * d, fill)
            stroke.color = 0xFFFFC94A.toInt()
            stroke.strokeWidth = 2f * d
            rect.set(tcx - tr * 0.95f, tcy - tr * 0.6f, tcx - tr * 0.35f, tcy - tr * 0.05f)
            c.drawArc(rect, 90f, 180f, false, stroke)
            rect.set(tcx + tr * 0.35f, tcy - tr * 0.6f, tcx + tr * 0.95f, tcy - tr * 0.05f)
            c.drawArc(rect, -90f, 180f, false, stroke)
            c.restore()
            for (k in 0 until 4) {
                val a = k * 1.57f + 0.6f + t
                val rr = tr * (1.1f + 0.5f * q)
                sparkle(c, tcx + cos(a) * rr, tcy - tr * 0.2f + sin(a) * rr, 3.2f * d, withAlpha(0xFFFFFFFF.toInt(), 0.9f * (1f - abs(sin(t * 3 + k)))))
            }
        }
    }

    // ---- Pro: a golden star with turning rays, a shine sweeping over it and sparkles in orbit ----

    private fun pro(c: Canvas, w: Float, h: Float, t: Float, accent: Int) {
        backdrop(c, w, h, accent)
        val cx = w / 2
        val cy = h / 2
        val gold = 0xFFFFC94A.toInt()
        // Rays.
        c.save()
        c.rotate(t * 12f, cx, cy)
        fill.color = withAlpha(gold, 0.08f)
        val rayLen = max(w, h)
        for (k in 0 until 12) {
            val a = k * (PI.toFloat() / 6)
            path.reset()
            path.moveTo(cx, cy)
            path.lineTo(cx + cos(a - 0.11f) * rayLen, cy + sin(a - 0.11f) * rayLen)
            path.lineTo(cx + cos(a + 0.11f) * rayLen, cy + sin(a + 0.11f) * rayLen)
            path.close()
            c.drawPath(path, fill)
        }
        c.restore()
        fill.color = 0xFF000000.toInt()
        fill.shader = RadialGradient(cx, cy, h * 0.5f, withAlpha(gold, 0.35f), 0, Shader.TileMode.CLAMP)
        c.drawCircle(cx, cy, h * 0.5f, fill)
        fill.shader = null
        // Star.
        val pulse = 1f + 0.04f * sin(t * 2.4f)
        val r = h * 0.3f * pulse
        star(path, cx, cy, r, r * 0.46f, 5, 0f)
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(cx, cy - r, cx, cy + r, 0xFFFFE08A.toInt(), 0xFFF59E0B.toInt(), Shader.TileMode.CLAMP)
        c.drawPath(path, fill)
        fill.shader = null
        stroke.color = 0xFFFFF3C4.toInt()
        stroke.strokeWidth = 2f * d
        c.drawPath(path, stroke)
        // Shine.
        c.save()
        c.clipPath(path)
        val sweep = ((t * 0.45f) % 1.6f) - 0.3f
        val bx = cx - r * 1.4f + sweep * r * 2.8f
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(bx - r * 0.3f, 0f, bx + r * 0.3f, 0f, intArrayOf(0, 0xB3FFFFFF.toInt(), 0), null, Shader.TileMode.CLAMP)
        c.save()
        c.skew(-0.35f, 0f)
        c.drawRect(bx - r * 0.3f + cy * 0.35f, cy - r, bx + r * 0.3f + cy * 0.35f, cy + r, fill)
        c.restore()
        fill.shader = null
        c.restore()
        // Orbiting sparkles.
        for (k in 0 until 7) {
            val a = t * 0.7f + k * (2 * PI.toFloat() / 7)
            val ox = cx + cos(a) * w * 0.36f
            val oy = cy + sin(a) * h * 0.36f
            val tw = 0.5f + 0.5f * sin(t * 3f + k * 1.3f)
            sparkle(c, ox, oy, (2.5f + 3.5f * tw) * d, withAlpha(if (k % 2 == 0) gold else 0xFFFFFFFF.toInt(), 0.5f + 0.5f * tw))
        }
    }

    // ---- Arcade: a cabinet on a neon floor, its screen running the shooter ----

    private fun arcade(c: Canvas, w: Float, h: Float, t: Float, accent: Int, second: Int) {
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(0f, 0f, 0f, h, 0xFF0A0614.toInt(), 0xFF120A22.toInt(), Shader.TileMode.CLAMP)
        c.drawRect(0f, 0f, w, h, fill)
        fill.shader = null
        // Neon floor grid.
        val horizon = h * 0.62f
        stroke.strokeWidth = 1f * d
        for (k in 0 until 9) {
            val q = ((k + (t * 0.8f) % 1f) / 9f)
            val y = horizon + (h - horizon) * q * q
            stroke.color = withAlpha(second, 0.15f + 0.45f * q)
            c.drawLine(0f, y, w, y, stroke)
        }
        for (k in -8..8) {
            stroke.color = withAlpha(second, 0.35f)
            c.drawLine(w / 2 + k * w * 0.02f, horizon, w / 2 + k * w * 0.16f, h, stroke)
        }
        // Cabinet.
        val cw = h * 0.5f
        val cx = w / 2
        val top = h * 0.08f
        val bottom = h * 0.96f
        path.reset()
        path.moveTo(cx - cw / 2, top)
        path.lineTo(cx + cw / 2, top)
        path.lineTo(cx + cw / 2, h * 0.52f)
        path.lineTo(cx + cw * 0.62f, h * 0.66f)
        path.lineTo(cx + cw * 0.5f, bottom)
        path.lineTo(cx - cw * 0.5f, bottom)
        path.lineTo(cx - cw * 0.62f, h * 0.66f)
        path.lineTo(cx - cw / 2, h * 0.52f)
        path.close()
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(cx - cw, 0f, cx + cw, 0f, 0xFF1E1530.toInt(), 0xFF2E2148.toInt(), Shader.TileMode.CLAMP)
        c.drawPath(path, fill)
        fill.shader = null
        val glow = 0.6f + 0.4f * sin(t * 2.6f)
        stroke.color = withAlpha(accent, glow)
        stroke.strokeWidth = 2f * d
        c.drawPath(path, stroke)
        // Marquee with chasing lights.
        rect.set(cx - cw * 0.44f, top + h * 0.03f, cx + cw * 0.44f, top + h * 0.12f)
        fill.color = 0xFF000000.toInt()
        fill.shader = LinearGradient(rect.left, 0f, rect.right, 0f, accent, second, Shader.TileMode.CLAMP)
        c.drawRoundRect(rect, 4 * d, 4 * d, fill)
        fill.shader = null
        for (k in 0 until 8) {
            val on = (floor(t * 6f).toInt() + k) % 3 == 0
            fill.color = if (on) 0xFFFFFFFF.toInt() else 0x55FFFFFF
            c.drawCircle(rect.left + (k + 0.5f) * rect.width() / 8f, rect.centerY(), 1.8f * d, fill)
        }
        // Screen.
        rect.set(cx - cw * 0.4f, top + h * 0.15f, cx + cw * 0.4f, h * 0.5f)
        c.save()
        path2.reset()
        path2.addRoundRect(rect, 5 * d, 5 * d, Path.Direction.CW)
        c.clipPath(path2)
        c.translate(rect.left, rect.top)
        mini.style = SceneStyle.Shooter
        mini.draw(c, rect.width(), rect.height(), t, SceneOptions())
        c.restore()
        stroke.color = 0x55FFFFFF
        stroke.strokeWidth = 1f * d
        c.drawRoundRect(rect, 5 * d, 5 * d, stroke)
        // Control panel: joystick and buttons.
        val panelY = h * 0.6f
        val jx = cx - cw * 0.25f
        val tilt = sin(t * 2.2f) * cw * 0.06f
        stroke.color = 0xFFB8BCC8.toInt()
        stroke.strokeWidth = 2.4f * d
        c.drawLine(jx, panelY, jx + tilt, panelY - h * 0.06f, stroke)
        fill.color = 0xFFEF4444.toInt()
        c.drawCircle(jx + tilt, panelY - h * 0.06f, 4.5f * d, fill)
        val colors = intArrayOf(0xFF22D3EE.toInt(), 0xFFFACC15.toInt(), 0xFF4ADE80.toInt())
        val hit = floor(t * 3f).toInt() % 3
        for (k in 0 until 3) {
            val x = cx + cw * (0.05f + k * 0.13f)
            fill.color = if (k == hit) colors[k] else withAlpha(colors[k], 0.45f)
            c.drawCircle(x, panelY - h * 0.01f, (if (k == hit) 4f else 4.6f) * d, fill)
        }
        // Side light strips.
        for (side in -1..1 step 2) {
            val x = cx + side * cw * 0.56f
            fill.color = 0xFF000000.toInt()
            fill.shader = LinearGradient(0f, h * 0.2f, 0f, h * 0.9f, withAlpha(accent, glow), withAlpha(second, 0.1f), Shader.TileMode.CLAMP)
            c.drawRect(x - 1.5f * d, h * 0.2f, x + 1.5f * d, h * 0.9f, fill)
            fill.shader = null
        }
    }

    private fun ease(x: Float) = x * x * (3f - 2f * x)

    private fun withAlpha(color: Int, alpha: Float): Int =
        (((color ushr 24) * alpha.coerceIn(0f, 1f)).toInt() shl 24) or (color and 0xFFFFFF)

    private fun mix(a: Int, b: Int, f: Float): Int {
        fun ch(s: Int) = (((a shr s) and 0xFF) * (1f - f) + ((b shr s) and 0xFF) * f).toInt() shl s
        return (0xFF shl 24) or ch(16) or ch(8) or ch(0)
    }
}
