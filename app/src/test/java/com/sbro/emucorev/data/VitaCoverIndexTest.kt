package com.sbro.emucorev.data

import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.json.JSONObject

@RunWith(RobolectricTestRunner::class)
@Config(manifest = Config.NONE, sdk = [29])
class VitaCoverIndexTest {
    private val revision = "a".repeat(40)
    private fun fixture(): JSONObject = JSONObject("""{
      "schema_version":2,"asset_revision":"$revision",
      "games":{
        "42":{"path":"covers/42.webp","path_3d":"covers/3d/42.webp","sha256":"${"1".repeat(64)}","sha256_3d":"${"2".repeat(64)}","source_image_id":"coABC","source_url":"https://images.igdb.com/igdb/image/upload/t_original/coABC.jpg"},
        "43":{"path":"covers/43.webp","path_3d":"covers/3d/43.webp","sha256":"${"3".repeat(64)}","sha256_3d":"${"4".repeat(64)}","source_image_id":"coDEF","source_url":"https://images.igdb.com/igdb/image/upload/t_original/coDEF.jpg"}
      },"serials":{"PCSA00001":"42"}
    }""")
    private fun index(json: JSONObject = fixture()) = VitaCoverIndex.fromJson(json.toString())

    @Test fun serialLookupUsesOnlyKnownExactIgdbMappingsInDeterministicOrder() {
        val json = fixture()
        json.getJSONObject("serials").put("PCSB00002", "42").put("PCSA00003", "43").put("PCSA99999", "999")
        assertEquals(listOf("PCSA00001", "PCSB00002"), index(json).serialsForIgdbId(42))
        assertEquals(listOf("PCSA00003"), index(json).serialsForIgdbId(43))
        for (id in listOf(-1L, 0L, 999L, Long.MAX_VALUE)) assertTrue(index(json).serialsForIgdbId(id).isEmpty())
    }

    @Test fun serialLookupNeverResurrectsConflictsOrDerivesNeighboringRegions() {
        val json = fixture()
        json.getJSONObject("serials").put("pcsa-00001", "43").put("PCSE00001", "42")
        assertEquals(listOf("PCSE00001"), index(json).serialsForIgdbId(42))
        assertTrue(index(json).serialsForIgdbId(43).isEmpty())
        assertFalse(index(json).serialsForIgdbId(42).contains("PCSB00001"))
    }

    private fun withOwn() = fixture().put("own", JSONObject("""{
        "PKGJ00000":{"revision":"${"b".repeat(40)}","path":"covers/PKGJ00000.webp","path_3d":"covers/3d/PKGJ00000.webp","sha256":"${"5".repeat(64)}","sha256_3d":"${"6".repeat(64)}"},
        "PCSA00001":{"revision":"${"b".repeat(40)}","path":"covers/PCSA00001.webp","path_3d":"covers/3d/PCSA00001.webp","sha256":"${"5".repeat(64)}","sha256_3d":"${"6".repeat(64)}"},
        "ABCD12345":{"revision":"${"b".repeat(40)}","path":"covers/42.webp","path_3d":"covers/3d/42.webp","sha256":"${"5".repeat(64)}","sha256_3d":"${"6".repeat(64)}"}
    }"""))
    @Test fun anApplicationWithoutAnIgdbEntryHasItsOwnCover() {
        val cover = index(withOwn()).find("PKGJ00000")!!
        assertNull(cover.igdbId)
        // its own revision: the covers that are on the device already stay where they are
        assertEquals("https://raw.githubusercontent.com/sashkinbro/EmuCoreV-Covers/${"b".repeat(40)}/covers/3d/PKGJ00000.webp", cover.url)
        assertEquals("covers/PKGJ00000.webp", index(withOwn()).find("PKGJ00000", style = VitaCoverStyle.FLAT)!!.relativePath)
        assertEquals(cover, index(withOwn()).find(candidateUrl = cover.url))
        assertEquals(cover, index(withOwn()).find("PKGJ00000", candidateUrl = cover.url))
        assertNull(index(withOwn()).find("PKGJ00000", 42))
        assertNull(index(withOwn()).find("PCSA00001", candidateUrl = cover.url))
        assertNull(index().find("PKGJ00000"))
    }
    @Test fun anOwnCoverTakesNoGameOver() {
        assertEquals(42L, index(withOwn()).find("PCSA00001")!!.igdbId)
        assertNull(index(withOwn()).find("ABCD12345"))
    }
    /** The list that is in the app: what was missing once does not get lost again. */
    @Test fun theCoversOfTheAppAreAllThere() {
        val shipped = VitaCoverIndex.fromJson(java.io.File("src/main/assets/catalog/vita_covers.json").readText())
        listOf("PCSA00098", "PCSF00271", "PCSD00069").forEach { assertEquals(it, 222127L, shipped.find(it)?.igdbId) }
        VitaCoverStyle.entries.forEach { assertEquals("PKGJ00000", shipped.find("PKGJ00000", style = it)?.name) }
        // Editions of a game, named by the edition only: they had no cover, and a Japanese one was in the top of games.
        mapOf(27920L to "PCSG01126 PCSH10059 PCSH10079 PCSE01171", 6363L to "PCSD00077 PCSF00463", 1869L to "PCSF00387",
            11774L to "PCSG01161", 88895L to "PCSC00020").forEach { (game, serials) ->
            serials.split(' ').forEach { assertEquals(it, game, shipped.find(it)?.igdbId) }
        }
        assertNull("an application without artwork of its own", shipped.find("PCSA00062"))
        assertTrue(shipped.serialsForIgdbId(222127).containsAll(listOf("PCSA00098", "PCSF00271", "PCSD00069")))
    }
    @Test fun exactIdentityAndStyles() {
        val cover = index().find("pcsa-00001")
        assertNotNull(cover)
        assertEquals(42L, cover!!.igdbId)
        assertEquals("https://raw.githubusercontent.com/sashkinbro/EmuCoreV-Covers/$revision/covers/3d/42.webp", cover.url)
        val flat = index().find(igdbId = 42, style = VitaCoverStyle.FLAT)!!
        assertNotEquals(cover.cacheKey, flat.cacheKey)
    }
    @Test fun unknownOrMalformedSuppliedSerialAlwaysFailsClosed() {
        assertNull(index().find("PCSA99999", 42))
        assertNull(index().find("", 42))
        assertNull(index().find("../PCSA00001", 42))
        assertNull(index().find("PCSA00001 suffix", 42))
    }
    @Test fun conflictingIdsAndLegacyImageFailClosed() {
        assertNull(index().find("PCSA00001", 43))
        assertNull(index().find(igdbId = 0))
        assertNull(index().find("PCSA00001", candidateUrl = "https://images.igdb.com/igdb/image/upload/t_cover_big/coDEF.jpg"))
        assertNull(index().find(igdbId = 43, candidateUrl = "https://images.igdb.com/igdb/image/upload/t_cover_big/coABC.jpg"))
    }
    @Test fun uniqueLegacyImageAndPinnedRepoUrlResolve() {
        assertEquals(42L, index().find(candidateUrl = "https://images.igdb.com/igdb/image/upload/t_cover_big/coABC.jpg")!!.igdbId)
        assertEquals(42L, index().find(candidateUrl = "https://raw.githubusercontent.com/sashkinbro/EmuCoreV-Covers/$revision/covers/42.webp")!!.igdbId)
        assertNull(index().find(candidateUrl = "https://images.igdb.com.evil/igdb/image/upload/t_cover_big/coABC.jpg"))
        assertNull(index().find(candidateUrl = "https://raw.githubusercontent.com/sashkinbro/EmuCoreV-Covers/main/covers/42.webp"))
    }
    @Test fun ambiguousImageIdIsNeverUsedForIdentity() {
        val json = fixture()
        json.getJSONObject("games").getJSONObject("43").put("source_image_id", "coABC")
            .put("source_url", "https://images.igdb.com/igdb/image/upload/t_original/coABC.jpg")
        assertNull(index(json).find(candidateUrl = "https://images.igdb.com/igdb/image/upload/t_cover_big/coABC.jpg"))
        assertEquals(42L, index(json).find("PCSA00001")!!.igdbId)
    }
    @Test fun invalidRevisionSchemaAndRecordAreRejected() {
        for (value in listOf("main", "../bad", "f".repeat(39))) {
            assertNull(index(fixture().put("asset_revision", value)).find(igdbId = 42))
        }
        assertNull(index(fixture().put("schema_version", 1)).find(igdbId = 42))
        for ((key, value) in listOf("path" to "covers/../42.webp", "path_3d" to "covers/3d/43.webp",
            "sha256" to "missing", "source_url" to "https://evil.test/coABC.jpg")) {
            val json = fixture()
            json.getJSONObject("games").getJSONObject("42").put(key, value)
            assertNull(index(json).find(igdbId = 42))
        }
    }
    @Test fun conflictingNormalizedSerialsRejectBothMappings() {
        val json = fixture()
        json.getJSONObject("serials").put("pcsa-00001", "43")
        assertNull(index(json).find("PCSA00001"))
    }
}
