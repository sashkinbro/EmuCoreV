// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

package com.sbro.emucorev.nativeui

import java.io.File
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.GraphicsMode

/**
 * Loads every LiveArea of a corpus directory (ECV_LIVEAREA_CORPUS=<dir>/<TITLE>/template.xml + images, pulled from devices)
 * through the real loader with the native shell's acceptance rules: each image at most 4096 px per side with a matching
 * byte length, finite rects with non-negative sizes. Skipped when the variable is not set.
 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class LiveAreaCorpusTest {
    @Test
    fun everyLiveAreaOfTheCorpusIsAccepted() {
        val corpus = File(System.getenv("ECV_LIVEAREA_CORPUS") ?: "")
        assumeTrue(corpus.isDirectory)
        val failures = ArrayList<String>()
        corpus.listFiles { f -> File(f, "template.xml").isFile }.orEmpty().sortedBy { it.name }.forEachIndexed { index, dir ->
            val problems = ArrayList<String>()
            val images = BundledImages(File("build/nonexistent-res")) { id, w, h, rgba ->
                if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || rgba.size.toLong() != w.toLong() * h * 4)
                    problems += "image $id ${w}x$h rejected by native"
            }
            val entry = BundledImages.HomeCatalogEntry(dir.name, dir.name, "", 0, 0, File(dir, "icon0.png"), dir)
            val snapshot = runCatching { images.loadHomeLiveArea(entry, index % 8, "Start") }
                .onFailure { problems += "load failed: $it" }.getOrNull()
            if (snapshot == null && problems.isEmpty()) problems += "no snapshot"
            snapshot?.let { s ->
                listOf(s.backgroundRect, s.gateRect, s.frameRects, s.textRects, s.targetRects).forEach { rects ->
                    rects.toList().chunked(4).forEach { r ->
                        if (r.any { !it.isFinite() } || r[2] < 0f || r[3] < 0f) problems += "bad rect $r"
                        else if (r[0] + r[2] < 0f || r[0] > 960f || r[1] + r[3] < 0f || r[1] > 544f) problems += "off-screen rect $r"
                    }
                }
            }
            println("LIVEAREA ${dir.name}: ${if (problems.isEmpty()) "OK" else problems.joinToString("; ")}")
            if (problems.isNotEmpty()) failures += "${dir.name}: $problems"
        }
        assertTrue(failures.joinToString("\n"), failures.isEmpty())
    }
}
