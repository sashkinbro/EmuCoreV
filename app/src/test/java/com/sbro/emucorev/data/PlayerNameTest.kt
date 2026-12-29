package com.sbro.emucorev.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class PlayerNameTest {
    private val email = "player1997@example.com"

    @Test
    fun `the Google name takes the place of an empty name and of the start of the e-mail`() {
        assertEquals("Ada Lovelace", PlayerName.of(null, email, "Ada Lovelace", false))
        assertEquals("Ada Lovelace", PlayerName.of(" ", email, "Ada Lovelace", false))
        assertEquals("Ada Lovelace", PlayerName.of("player1997", email, " Ada Lovelace ", false))
    }

    @Test
    fun `a name of the player's own stays`() {
        assertEquals("Ada", PlayerName.of("Ada", email, "Ada Lovelace", false))
        assertEquals("player1997", PlayerName.of("player1997", email, "Ada Lovelace", true))
    }

    @Test
    fun `without a Google name nothing changes`() {
        assertEquals("player1997", PlayerName.of("player1997", email, null, false))
        assertNull(PlayerName.of(null, email, "", false))
    }

    @Test
    fun `only the whole start of the e-mail counts`() {
        assertTrue(PlayerName.isFromEmail("Player1997", email))
        assertFalse(PlayerName.isFromEmail("player", email))
        assertFalse(PlayerName.isFromEmail("player1997", null))
    }
}
