package com.sbro.emucorev.ui.common

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ProReminderPolicyTest {
    private val hour = 60L * 60 * 1000
    private val now = 1_000_000_000_000L

    private fun show(
        last: Long = now - 6 * hour,
        streak: Int = 0,
        pro: Boolean = false,
        canPurchase: Boolean = true,
        review: Long = 0L,
        back: Boolean = true,
        card: Long = 0L
    ) = ProReminderPolicy.shouldShow(now, last, streak, pro, canPurchase, review, back, card)

    @Test
    fun showsAfterInterval() {
        assertTrue(show())
        assertFalse(show(last = now - 2 * hour))
    }

    @Test
    fun aStartWaitsForADayAndComingBackDoesNot() {
        assertFalse(show(last = now - 7 * hour, back = false))
        assertTrue(show(last = now - 25 * hour, back = false))
    }

    @Test
    fun blockedForProOrUnavailableBilling() {
        assertFalse(show(pro = true))
        assertFalse(show(canPurchase = false))
    }

    @Test
    fun neverShownYetIsGracePeriod() {
        assertFalse(show(last = 0L))
    }

    @Test
    fun everyLaterMakesThePauseLongerUpToADay() {
        assertEquals(listOf(5L, 5L, 6L, 8L, 12L, 24L, 24L), (0..6).map { ProReminderPolicy.intervalMs(it) / hour })
        assertEquals(24 * hour, ProReminderPolicy.intervalMs(50))
        assertFalse(show(streak = 5, last = now - 23 * hour))
        assertTrue(show(streak = 5, last = now - 25 * hour))
    }

    @Test
    fun aCardStaysHiddenLongerEachTime() {
        assertEquals(listOf(6L, 12L, 24L, 24L), (1..4).map { ProReminderPolicy.cardIntervalMs(it) / hour })
        assertTrue(ProReminderPolicy.isCardHidden(now, now + hour))
        assertFalse(ProReminderPolicy.isCardHidden(now, now - 1))
        assertFalse(ProReminderPolicy.isCardHidden(now, 0L))
        // The clock was a month ahead when the card was closed.
        assertFalse(ProReminderPolicy.isCardHidden(now, now + 30 * 24 * hour))
    }

    @Test
    fun recentReviewAttemptOrCardAnswerSuppresses() {
        assertFalse(show(review = now - 60_000L))
        assertTrue(show(review = now - 10 * 60_000L))
        assertFalse(show(card = now - 10 * 60_000L))
        assertTrue(show(card = now - 2 * hour))
    }

    @Test
    fun theWindowTellsAboutAnotherPartEachTime() {
        val parts = ProPromoVariant.entries
        assertEquals(ProPromoVariant.LIBRARY, ProReminderPolicy.variantFor(0))
        assertEquals(parts + parts, (0 until parts.size * 2).map(ProReminderPolicy::variantFor))
    }
}
