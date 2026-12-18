package com.sbro.emucorev.ui.store

import com.sbro.emucorev.data.store.StoreFile
import com.sbro.emucorev.data.store.StoreItem
import com.sbro.emucorev.data.store.StoreKind
import org.junit.Assert.assertEquals
import org.junit.Test

class StoreForGamesTest {
    private fun item(id: String, genres: List<String>, featured: Boolean = false, publishedAt: String = "2026-01-01") = StoreItem(
        id = id,
        kind = StoreKind.THEME,
        version = 1,
        featured = featured,
        publishedAt = publishedAt,
        cover = StoreFile("c.webp", "0", 1),
        packageFile = StoreFile("p.zip", "0", 1),
        genres = genres
    )

    @Test
    fun ranksByLibraryGamesPerGenreAndDropsTheRest() {
        val items = listOf(
            item("racer", listOf("Racing")),
            item("brawler", listOf("Fighting", "Hack and slash/Beat 'em up")),
            item("generic", emptyList()),
            item("puzzle", listOf("Puzzle"))
        )
        val counts = mapOf("Racing" to 5, "Fighting" to 2, "Hack and slash/Beat 'em up" to 2)
        assertEquals(listOf("racer", "brawler"), storeItemsForGames(items, counts).map { it.id })
    }

    @Test
    fun tiesGoToFeaturedThenNewer() {
        val items = listOf(
            item("old", listOf("Racing"), publishedAt = "2026-01-01"),
            item("new", listOf("Racing"), publishedAt = "2026-06-01"),
            item("featured", listOf("Racing"), featured = true, publishedAt = "2025-01-01")
        )
        assertEquals(listOf("featured", "new", "old"), storeItemsForGames(items, mapOf("Racing" to 1)).map { it.id })
    }

    @Test
    fun emptyLibraryShowsNothing() {
        assertEquals(emptyList<StoreItem>(), storeItemsForGames(listOf(item("racer", listOf("Racing"))), emptyMap()))
    }
}
