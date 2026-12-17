package com.sbro.emucorev.data

import com.sbro.emucorev.ui.detail.publicCommentName
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test

/** The app writes the same `game_comments` documents as the website, within firestore.rules. */
class GameCommentsPayloadTest {
    private val device = GameCommentDeviceInfo("Google", "tangorpro", "Pixel Tablet", "Google Pixel Tablet", "Tensor G2", "7.5 GB")

    private fun payload(
        text: String = " Runs great ",
        displayName: String? = "Vita Fan",
        email: String? = "fan@example.com",
        device: GameCommentDeviceInfo = this.device
    ) = GameCommentsRepository.commentPayload("1234", 7, text, "uid1", displayName, email, null, device)

    @Test fun fieldsMatchTheRulesWhitelistWithoutTimestamp() {
        val expected = setOf(
            "gameId", "rating", "text", "uid", "displayName", "photoURL",
            "phoneBrand", "phoneId", "phoneModel", "phoneName", "phoneCpu", "phoneRam"
        )
        val data = payload()
        assertEquals(expected, data.keys)
        assertEquals("1234", data["gameId"])
        assertEquals(5, data["rating"])
        assertEquals("Runs great", data["text"])
        assertEquals("", data["photoURL"])
    }

    @Test fun gameIdIsTheSitesIgdbString() {
        assertEquals("118920", GameCommentsRepository.gameIdFor(118920L))
    }

    @Test fun anEmailIsNeverPublishedAsAName() {
        assertEquals("fan", payload(displayName = null)["displayName"])
        assertEquals("fan", payload(displayName = "fan@example.com")["displayName"])
        assertEquals("Player", payload(displayName = " ", email = null)["displayName"])
        assertEquals("someone", publicCommentName("someone@mail.com"))
    }

    @Test fun aBrandWithoutDeviceIdIsDropped() {
        val data = payload(device = device.copy(phoneId = ""))
        assertEquals("", data["phoneBrand"])
    }

    @Test fun blankOrLongTextIsRejected() {
        assertThrows(IllegalArgumentException::class.java) { payload(text = "   ") }
        assertThrows(IllegalArgumentException::class.java) { payload(text = "x".repeat(801)) }
    }
}
