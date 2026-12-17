package com.sbro.emucorev.ui.playtime

import com.sbro.emucorev.core.PlayTimeSession
import com.sbro.emucorev.data.PlayerActivityDay
import com.sbro.emucorev.data.PlayerGamePlayStat
import com.sbro.emucorev.data.PlayerPlayTimeDelta
import org.junit.Assert.assertEquals
import org.junit.Test
import java.util.Calendar

class PlayTimeCloudMergeTest {
    private fun session(id: String, startedAt: Long, duration: Long = 60_000L) = PlayTimeSession(
        id = id,
        titleId = "PCSB00001",
        title = "Game",
        startedAt = startedAt,
        endedAt = startedAt + duration,
        durationMs = duration
    )

    @Test
    fun profileSessionsJoinTheDeviceLogNewestFirstWithoutDuplicates() {
        val device = listOf(session("a", 100L), session("b", 300L))
        val profile = listOf(session("b", 300L), session("c", 200L), session("d", 400L))

        val merged = PlayTimeCloudMerge.mergeSessionLogs(device, profile)

        assertEquals(listOf("d", "b", "c", "a"), merged.map { it.id })
    }

    @Test
    fun unflushedTimeIsAddedToTheProfileGameOnce() {
        val cloud = listOf(
            PlayerGamePlayStat("PCSB00001", "Game", "PCSB00001", null, 3_600_000L, 4, 1_000L),
            PlayerGamePlayStat("PCSE00002", "Other", "PCSE00002", null, 0L, 0, null)
        )
        val unflushed = listOf(
            PlayerPlayTimeDelta("pcsb00001", "Game", null, 600_000L, 1L, 5_000L, "uid"),
            PlayerPlayTimeDelta("PCSG00003", "New", null, 120_000L, 1L, 6_000L, "uid"),
            PlayerPlayTimeDelta("PCSG00004", "Zero", null, 0L, 1L, 6_000L, "uid")
        )

        val merged = PlayTimeCloudMerge.mergeGameTotals(cloud, unflushed).associateBy { it.gameKey }

        assertEquals(setOf("PCSB00001", "PCSG00003"), merged.keys)
        assertEquals(4_200_000L, merged.getValue("PCSB00001").totalMs)
        assertEquals(5, merged.getValue("PCSB00001").sessionCount)
        assertEquals(5_000L, merged.getValue("PCSB00001").lastPlayedAt)
        assertEquals("PCSG00003", merged.getValue("PCSG00003").titleId)
    }

    @Test
    fun dayTotalsAddUnflushedTimeOnTheDayItWasLastPlayed() {
        val today = Calendar.getInstance().apply {
            set(Calendar.HOUR_OF_DAY, 0); set(Calendar.MINUTE, 0); set(Calendar.SECOND, 0); set(Calendar.MILLISECOND, 0)
        }.timeInMillis
        val yesterday = Calendar.getInstance().apply { timeInMillis = today; add(Calendar.DAY_OF_MONTH, -1) }.timeInMillis
        val activity = listOf(
            PlayerActivityDay(PlayTimeCloudMerge.dayKey(yesterday), 1_000L, 1, emptyList()),
            PlayerActivityDay(PlayTimeCloudMerge.dayKey(today), 2_000L, 1, emptyList())
        )
        val unflushed = listOf(PlayerPlayTimeDelta("PCSB00001", "Game", null, 500L, 1L, today + 60_000L, "uid"))

        assertEquals(listOf(1_000L, 2_500L), PlayTimeCloudMerge.mergeDayTotals(activity, unflushed, listOf(yesterday, today)))
    }
}
