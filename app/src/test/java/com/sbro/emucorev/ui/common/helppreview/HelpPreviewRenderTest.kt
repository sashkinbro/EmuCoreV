package com.sbro.emucorev.ui.common.helppreview

import android.graphics.Bitmap
import android.graphics.Canvas
import org.junit.After
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.File

/**
 * Draws every help preview in both tones, so a drawer that throws (or a tone that paints nothing) fails here
 * and not in a help dialog. Create build/preview-dump.enabled to also save each frame as a PNG for a look.
 */
@RunWith(RobolectricTestRunner::class)
@Config(manifest = Config.NONE, sdk = [35])
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class HelpPreviewRenderTest {
    private val w = 480
    private val h = 270
    private val dump = File("build/preview-dump").takeIf { File("build/preview-dump.enabled").exists() }

    @After fun resetTone() { PreviewTone.light = false }

    @Test fun everyPreviewDrawsInBothTones() {
        val custom = CUSTOM_PREVIEWS
        dump?.mkdirs()
        for (light in listOf(false, true)) {
            val tone = if (light) "light" else "dark"
            PreviewTone.light = false // scene effects show the game picture, which keeps its own colours
            HelpPreviewKind.entries.forEach { kind ->
                render("$tone-kind-${kind.name}") { c -> HelpPreviewRenderer(kind, null).drawSplit(c, w.toFloat(), h.toFloat(), 1.7f, 0.5f, 1.5f) }
            }
            custom.distinctBy { it.second.drawer }.forEachIndexed { i, (help, preview) ->
                val name = runCatching { RuntimeEnvironment.getApplication().resources.getResourceEntryName(help) }
                    .getOrElse { preview.drawer.javaClass.name.substringAfterLast('.') }
                    .replace(Regex("[^A-Za-z0-9_]"), "_")
                PreviewTone.light = light && !preview.usesScene
                val renderer = HelpPreviewRenderer(null, preview)
                // Three moments of the animation: a drawing may fail only in one part of its loop.
                for (time in listOf(0.3f, 1.7f, 3.9f)) {
                    if (preview.layout == PreviewLayout.Split) {
                        render("$tone-custom-%03d-$name-$time".format(i)) { c -> renderer.drawSplit(c, w.toFloat(), h.toFloat(), time, 0.5f, 1.5f) }
                    } else for (second in listOf(false, true)) {
                        render("$tone-custom-%03d-$name-$time-${if (second) "b" else "a"}".format(i)) { c -> renderer.drawSide(c, w.toFloat(), h.toFloat(), time, second, 1.5f) }
                    }
                }
            }
        }
    }

    private fun render(name: String, draw: (Canvas) -> Unit) {
        val bitmap = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        draw(Canvas(bitmap))
        val pixels = IntArray(w * h)
        bitmap.getPixels(pixels, 0, w, 0, 0, w, h)
        assertTrue("$name drew nothing", pixels.distinct().size > 8)
        dump?.let { dir -> File(dir, "$name.png").outputStream().use { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) } }
    }
}
