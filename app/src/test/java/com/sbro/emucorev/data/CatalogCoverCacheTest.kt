// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import java.io.File
import java.nio.file.Files
import java.util.Collections
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.delay
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** The catalogue has the covers its database links to, at IGDB, and not those of our own repository. */
class CatalogCoverCacheTest {
    private val directory: File = Files.createTempDirectory("catalog-covers").toFile()
    private val asked = Collections.synchronizedList(ArrayList<String>())
    private val small = "https://images.igdb.com/igdb/image/upload/t_cover_big/co20mc.jpg"
    private val large = "https://images.igdb.com/igdb/image/upload/t_cover_big_2x/co20mc.jpg"

    @After fun clean() { directory.deleteRecursively() }

    private fun cache(answers: Boolean = true) = CatalogCoverCache(directory) { url, target ->
        asked += url
        delay(20)
        target.writeText(url)
        answers
    }

    @Test fun theLinkOfTheDatabaseIsLoadedOnce() = runBlocking {
        val file = cache().load(small)!!
        assertEquals("from IGDB, in a size that is sharp on a tablet", listOf(large), asked)
        assertEquals(large, file.readText())
        assertEquals(file, cache().fileOf(small))
        assertEquals("a later start has it on the disk", file, cache().load(small))
        assertEquals(1, asked.size)
    }

    @Test fun cardsOfTheSameGameShareOneDownload() = runBlocking {
        val cache = cache()
        assertEquals(1, List(10) { async { cache.load(small) } }.awaitAll().toSet().size)
        assertEquals(1, asked.size)
    }

    @Test fun aFailedDownloadLeavesNothingAndIsTriedAgain() = runBlocking {
        assertNull(cache(answers = false).load(small))
        assertEquals(emptyList<String>(), directory.list().orEmpty().toList())
        assertTrue(cache().load(small)!!.isFile)
    }

    @Test fun onlyPicturesOfIgdbAreAskedFor() = runBlocking {
        for (link in listOf(null, "", "https://example.org/igdb/image/upload/t_cover_big/co20mc.jpg", "https://raw.githubusercontent.com/sashkinbro/EmuCoreV-Covers/main/covers/1.webp",
            "https://images.igdb.com/igdb/image/upload/t_cover_big/../../x.jpg")) assertNull(link, cache().load(link))
        assertEquals(emptyList<String>(), asked)
    }

    @Test fun clearingRemovesThem() = runBlocking {
        val cache = cache()
        val file = cache.load(small)!!
        cache.clear()
        assertFalse(file.exists())
    }

    @Test fun theScreensOfTheCatalogueTakeThatLink() {
        fun source(path: String) = File("src/main/java/com/sbro/emucorev/$path").readText()
        val catalog = source("ui/catalog/CatalogScreen.kt")
        assertEquals("the card and its menu", 2, Regex("CatalogCoverArt\\(\\s*game\\.coverUrl").findAll(catalog).count())
        assertFalse("covers of our repository in the catalogue", Regex("\\bGameCoverArt\\(").containsMatchIn(catalog))
        val detail = source("ui/detail/GameDetailScreen.kt")
        assertEquals(2, Regex("if \\(game == null\\) CatalogCoverArt\\(catalog\\?\\.coverUrl").findAll(detail).count())
        assertFalse(detail.contains("igdbId = if"))
    }
}
