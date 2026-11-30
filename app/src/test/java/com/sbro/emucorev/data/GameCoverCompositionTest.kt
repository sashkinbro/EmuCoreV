package com.sbro.emucorev.data

import java.io.File
import java.nio.file.Files
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(manifest = Config.NONE, sdk = [29])
class GameCoverCompositionTest {
    @Test fun cacheNameChangesWhenAnySourceChanges() {
        val base = GameCoverComposition.cacheName("PCSG00575", listOf("icon|10|1", "pic|20|1"))
        assertTrue(base.matches(Regex("PCSG00575-[0-9a-f]{20}[.]jpg")))
        assertEquals(base, GameCoverComposition.cacheName("PCSG00575", listOf("icon|10|1", "pic|20|1")))
        assertNotEquals(base, GameCoverComposition.cacheName("PCSG00575", listOf("icon|10|2", "pic|20|1")))
        assertNotEquals(base, GameCoverComposition.cacheName("PCSG00575", listOf("icon|10|1")))
    }

    @Test fun backdropPrefersPic0ThenLiveAreaBackground() {
        val root = Files.createTempDirectory("game-cover-").toFile()
        try {
            val icon = File(root, "sce_sys/icon0.png").apply { parentFile!!.mkdirs(); writeText("i") }
            assertEquals(listOf(icon), GameCoverComposition.sources(icon))
            val bg = File(root, "sce_sys/livearea/contents/bg0.png").apply { parentFile!!.mkdirs(); writeText("b") }
            assertEquals(listOf(icon, bg), GameCoverComposition.sources(icon))
            val pic = File(root, "sce_sys/pic0.png").apply { writeText("p") }
            assertEquals(listOf(icon, pic), GameCoverComposition.sources(icon))
        } finally { root.deleteRecursively() }
    }

    @Test fun centerCropKeepsTheCoverAspect() {
        val pic = GameCoverComposition.centerCrop(960, 544, 2, 3)
        assertEquals(544, pic.height()); assertEquals(362, pic.width()); assertEquals(299, pic.left)
        val icon = GameCoverComposition.centerCrop(128, 128, 2, 3)
        assertEquals(128, icon.height()); assertEquals(85, icon.width())
    }

    @Test fun boxBlurPreservesFlatColourAndSpreadsAnEdge() {
        val flat = IntArray(16) { 0xFF336699.toInt() }
        GameCoverComposition.boxBlur(flat, 4, 4, 1)
        assertTrue(flat.all { it == 0xFF336699.toInt() })
        val edge = IntArray(8) { if (it % 4 < 2) 0xFF000000.toInt() else 0xFFFFFFFF.toInt() }
        GameCoverComposition.boxBlur(edge, 4, 2, 1)
        assertEquals(0xFF555555.toInt(), edge[1]); assertEquals(0xFFAAAAAA.toInt(), edge[2])
    }
}
