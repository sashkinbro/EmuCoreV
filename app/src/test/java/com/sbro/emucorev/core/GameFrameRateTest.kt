package com.sbro.emucorev.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class GameFrameRateTest {
    private val sample = """
        # Killzone Mercenary
        [PCSF00243, eboot.bin, 0x8659827D] # [EU 1.12]
        [PCSA00107, eboot.bin, 0x0F9D3B7C] # [US 1.12]
        @IB
        1:0xD728 uint32(ib_w)
        @FPS
        0:0x9706A4 uint32(vblank)

        # Persona 4 Golden
        [PCSB00245, eboot.bin, 0x4BB9AE7C]
        @IB
        1:0xDBCFC fl32(ib_w)

        # God of War Collection
        [PCSA00126, GOW1.self, 0x126F65C5]
        @FB
        0:0x9E36E t2_mov(1, 4, fb_w)
        @FPS
        0:0x9E384 t1_mov(0, vblank)
    """.trimIndent()

    @Test
    fun `only titles with an FPS section are listed, including every header of a shared block`() {
        assertEquals(setOf("PCSF00243", "PCSA00107", "PCSA00126"), GameFrameRate.parseFpsTitles(sample))
    }

    @Test
    fun `a header after patch lines starts a new block`() {
        val text = """
            [PCSA00001, eboot.bin]
            @FPS
            0:0x10 nop
            [PCSA00002, eboot.bin]
            @IB
            0:0x20 nop
        """.trimIndent()
        assertEquals(setOf("PCSA00001"), GameFrameRate.parseFpsTitles(text))
    }

    @Test
    fun `patch list check rejects html and lists without frame-rate patches`() {
        assertTrue(GameFrameRate.looksLikePatchlist(sample))
        assertFalse(GameFrameRate.looksLikePatchlist("<!DOCTYPE html><html>rate limited</html>"))
        assertFalse(GameFrameRate.looksLikePatchlist("[PCSB00245, eboot.bin]\n@IB\n0:0x1 nop"))
        assertFalse(GameFrameRate.looksLikePatchlist(""))
    }

    @Test
    fun `mode and outcome files round-trip and reject unknown values`() {
        assertEquals(GameFrameRateMode.FPS_60, GameFrameRateMode.fromFileValue("60\n"))
        assertEquals(GameFrameRateMode.FPS_30, GameFrameRateMode.fromFileValue("30"))
        assertEquals(GameFrameRateMode.DEFAULT, GameFrameRateMode.fromFileValue("45"))
        assertEquals(GameFrameRateMode.DEFAULT, GameFrameRateMode.fromFileValue(null))
        assertEquals(GameFrameRateOutcome.PATCH, GameFrameRateOutcome.fromFileValue("patch"))
        assertEquals(GameFrameRateOutcome.HACK, GameFrameRateOutcome.fromFileValue("hack"))
        assertEquals(null, GameFrameRateOutcome.fromFileValue("other"))
    }

    @Test
    fun `title ids are validated before they become file names`() {
        assertTrue(GameFrameRate.isValidTitleId("PCSA00126"))
        assertFalse(GameFrameRate.isValidTitleId("../../x"))
        assertFalse(GameFrameRate.isValidTitleId("pcsa00126"))
        assertFalse(GameFrameRate.isValidTitleId("PCSA0012"))
    }

    @Test
    fun `patch list comes only from the authors' repository`() {
        assertTrue(GameFrameRate.PATCHLIST_URLS.all { "Electry/VitaGrafixPatchlist" in it })
        assertEquals(3, GameFrameRate.PATCHLIST_URLS.size)
    }
}
