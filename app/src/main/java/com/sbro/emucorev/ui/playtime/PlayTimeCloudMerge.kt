// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.playtime

import com.sbro.emucorev.core.PlayTimeSession
import com.sbro.emucorev.data.PlayerActivityDay
import com.sbro.emucorev.data.PlayerGamePlayStat
import com.sbro.emucorev.data.PlayerPlayTimeDelta
import com.sbro.emucorev.data.ProfileDocLogic
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** Where the play-time totals come from. */
enum class PlayTimeSource {
    /** Signed out: the local session log of this device. */
    Device,
    /** Signed in: the player profile plus play time not uploaded yet. */
    Profile,
    /** Signed in, but the profile could not be read: the local log is shown instead. */
    DeviceFallback
}

/** What could be read for a signed-in player; a null part could not be read (offline, timeout). */
data class PlayTimeCloudData(
    val games: List<PlayerGamePlayStat>?,
    val activity: List<PlayerActivityDay>?,
    val unflushed: List<PlayerPlayTimeDelta>,
    /** Finished sessions kept in the profile, from every device the account played on. */
    val sessions: List<PlayTimeSession> = emptyList()
)

/** One game's totals from the profile plus its unflushed play time. */
data class PlayTimeCloudGame(
    val gameKey: String,
    val titleId: String,
    val title: String,
    val totalMs: Long,
    val sessionCount: Int,
    val lastPlayedAt: Long?
)

internal object PlayTimeCloudMerge {
    /** This device's log plus the profile's sessions, newest first; the same session is listed once. */
    fun mergeSessionLogs(device: List<PlayTimeSession>, profile: List<PlayTimeSession>): List<PlayTimeSession> {
        val known = device.mapTo(HashSet()) { it.id }
        return (device + profile.filter { it.id !in known }).sortedByDescending { it.startedAt }
    }

    /** Unflushed entries as the profile upload would book them: bounded and merged per game. */
    private fun uploadable(unflushed: List<PlayerPlayTimeDelta>): List<Pair<String, PlayerPlayTimeDelta>> =
        ProfileDocLogic.groupByGame(ProfileDocLogic.boundDeltas(unflushed))

    /**
     * Profile per-game totals plus the play time that has not reached the cloud yet. [unflushed] holds only
     * queued entries; anything uploaded is already inside [cloudGames], so every millisecond is counted once.
     */
    fun mergeGameTotals(cloudGames: List<PlayerGamePlayStat>, unflushed: List<PlayerPlayTimeDelta>): List<PlayTimeCloudGame> {
        val merged = LinkedHashMap<String, PlayTimeCloudGame>()
        cloudGames.forEach { game ->
            merged[game.gameKey] = PlayTimeCloudGame(
                gameKey = game.gameKey,
                titleId = game.serial?.takeIf { it.isNotBlank() } ?: game.gameKey,
                title = game.title,
                totalMs = game.totalPlayTimeMs.coerceAtLeast(0L),
                sessionCount = game.sessions.coerceAtLeast(0),
                lastPlayedAt = game.lastPlayedAtMs
            )
        }
        uploadable(unflushed).forEach { (key, entry) ->
            val existing = merged[key]
            merged[key] = if (existing == null) {
                PlayTimeCloudGame(
                    gameKey = key,
                    titleId = entry.titleId,
                    title = entry.title.ifBlank { entry.titleId },
                    totalMs = entry.durationMs,
                    sessionCount = entry.sessionCount.toInt(),
                    lastPlayedAt = entry.lastPlayedAtMs.takeIf { it > 0L }
                )
            } else {
                existing.copy(
                    totalMs = existing.totalMs + entry.durationMs,
                    sessionCount = existing.sessionCount + entry.sessionCount.toInt(),
                    lastPlayedAt = maxOf(existing.lastPlayedAt ?: 0L, entry.lastPlayedAtMs).takeIf { it > 0L }
                )
            }
        }
        return merged.values.filter { it.totalMs > 0L }
    }

    /** Profile activity per day plus unflushed entries, booked on the day of their last play as the upload does. */
    fun mergeDayTotals(activity: List<PlayerActivityDay>, unflushed: List<PlayerPlayTimeDelta>, dayStarts: List<Long>): List<Long> {
        val byKey = HashMap<String, Long>()
        activity.forEach { day -> byKey[day.day] = (byKey[day.day] ?: 0L) + day.playTimeMs.coerceAtLeast(0L) }
        uploadable(unflushed).forEach { (_, entry) ->
            val key = dayKey(entry.lastPlayedAtMs)
            byKey[key] = (byKey[key] ?: 0L) + entry.durationMs
        }
        return dayStarts.map { byKey[dayKey(it)] ?: 0L }
    }

    /** The profile's activity documents are named yyyy-MM-dd in the device time zone. */
    fun dayKey(timeMs: Long): String = SimpleDateFormat("yyyy-MM-dd", Locale.US).format(Date(timeMs))
}
