// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.playtime

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.sbro.emucorev.core.PlayTimeRepository
import com.sbro.emucorev.core.PlayTimeSession
import com.sbro.emucorev.data.InstalledGameRepository
import com.sbro.emucorev.data.InstalledVitaGame
import com.sbro.emucorev.data.PlayTimeSyncCacheRepository
import com.sbro.emucorev.data.PlayerProfileRepository
import com.sbro.emucorev.data.ProfileDocLogic
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.withTimeoutOrNull
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import java.util.Calendar
import kotlin.math.max

data class PlayTimeGameStats(
    val titleId: String,
    val title: String,
    val iconPath: String?,
    val totalMs: Long,
    val sessionCount: Int,
    val lastPlayedAt: Long?
)

data class PlayTimeDayStats(
    val dayStartMs: Long,
    val label: PlayTimeDayLabel,
    val totalMs: Long
)

sealed interface PlayTimeDayLabel {
    data object Today : PlayTimeDayLabel
    data object Yesterday : PlayTimeDayLabel
    data class Date(val text: String) : PlayTimeDayLabel
}

data class PlayTimeUiState(
    val games: List<InstalledVitaGame> = emptyList(),
    val gameStats: List<PlayTimeGameStats> = emptyList(),
    val sessions: List<PlayTimeSession> = emptyList(),
    val dayStats: List<PlayTimeDayStats> = emptyList(),
    val selectedTitleId: String? = null,
    val isLoading: Boolean = true,
    val source: PlayTimeSource = PlayTimeSource.Device,
    /** True when the log includes sessions kept in the profile, not only this device's. */
    val hasProfileSessions: Boolean = false
) {
    val selectedGame: PlayTimeGameStats?
        get() = selectedTitleId?.let { titleId -> gameStats.firstOrNull { it.titleId.equals(titleId, ignoreCase = true) } }

    val visibleSessions: List<PlayTimeSession>
        get() = selectedTitleId
            ?.let { titleId -> sessions.filter { it.titleId.equals(titleId, ignoreCase = true) } }
            ?: sessions

    val totalMs: Long
        get() = (selectedGame?.totalMs ?: gameStats.sumOf { it.totalMs }).coerceAtLeast(0L)

    val sessionCount: Int
        get() = selectedGame?.sessionCount ?: gameStats.sumOf { it.sessionCount }

    val gamesPlayedCount: Int
        get() = gameStats.count { it.totalMs > 0L }
}

class PlayTimeViewModel(application: Application) : AndroidViewModel(application) {
    private val playTimeRepository = PlayTimeRepository(application)
    private val gameRepository = InstalledGameRepository()
    private val profileRepository = PlayerProfileRepository(application)
    private val syncCacheRepository = PlayTimeSyncCacheRepository(application)

    private val _uiState = MutableStateFlow(PlayTimeUiState())
    val uiState: StateFlow<PlayTimeUiState> = _uiState.asStateFlow()

    init {
        refresh()
    }

    fun refresh(focusTitleId: String? = _uiState.value.selectedTitleId) {
        val context = getApplication<Application>()
        viewModelScope.launch(Dispatchers.IO) {
            _uiState.value = _uiState.value.copy(isLoading = true)
            val games = gameRepository.loadInstalledGames(context)
            val deviceSessions = playTimeRepository.loadSessions()
            // Signed in: totals and the chart come from the profile plus what is not uploaded yet, and the
            // profile's recent sessions join this device's log. Unreadable profile: the local log is shown.
            val cloud = if (profileRepository.hasSignedInUser()) loadCloud() else null
            val cloudGames = cloud?.games
            val sessions = PlayTimeCloudMerge.mergeSessionLogs(deviceSessions, cloud?.sessions.orEmpty())
            val source = when {
                cloud == null -> PlayTimeSource.Device
                cloudGames == null -> PlayTimeSource.DeviceFallback
                else -> PlayTimeSource.Profile
            }
            val gameStats = if (cloud != null && cloudGames != null) {
                buildCloudGameStats(games, PlayTimeCloudMerge.mergeGameTotals(cloudGames, cloud.unflushed))
            } else {
                buildGameStats(games, sessions)
            }
            val activity = cloud?.activity
            val dayStats = if (cloud != null && cloudGames != null && activity != null) {
                buildDayStats { dayStarts -> PlayTimeCloudMerge.mergeDayTotals(activity, cloud.unflushed, dayStarts) }
            } else {
                buildDayStats(sessions)
            }
            val selected = focusTitleId
                ?.takeIf { id ->
                    sessions.any { it.titleId.equals(id, ignoreCase = true) } ||
                        games.any { it.titleId.equals(id, ignoreCase = true) } ||
                        gameStats.any { it.titleId.equals(id, ignoreCase = true) }
                }
            _uiState.value = PlayTimeUiState(
                games = games,
                gameStats = gameStats,
                sessions = sessions,
                dayStats = dayStats,
                selectedTitleId = selected,
                isLoading = false,
                source = source,
                hasProfileSessions = cloud?.sessions?.isNotEmpty() == true
            )
        }
    }

    fun selectGame(titleId: String?) {
        _uiState.value = _uiState.value.copy(selectedTitleId = titleId)
    }

    private fun buildGameStats(
        games: List<InstalledVitaGame>,
        sessions: List<PlayTimeSession>
    ): List<PlayTimeGameStats> {
        val installedByTitleId = games.associateBy { it.titleId.lowercase() }
        val titleIds = (games.map { it.titleId } + sessions.map { it.titleId })
            .distinctBy { it.lowercase() }
        return titleIds.map { titleId ->
            val installed = installedByTitleId[titleId.lowercase()]
            val gameSessions = sessions.filter { it.titleId.equals(titleId, ignoreCase = true) }
            PlayTimeGameStats(
                titleId = installed?.titleId ?: titleId,
                title = installed?.title ?: gameSessions.firstOrNull()?.title ?: titleId,
                iconPath = installed?.iconPath,
                totalMs = gameSessions.sumOf { it.effectiveDurationMs() },
                sessionCount = gameSessions.size,
                lastPlayedAt = gameSessions.maxOfOrNull { it.endedAt ?: it.startedAt }
            )
        }.sortedWith(
            compareByDescending<PlayTimeGameStats> { it.totalMs }
                .thenBy { it.title.lowercase() }
        )
    }

    /**
     * Reads what the signed-in profile holds. Each part may fail on its own (offline, timeout): the games
     * map, the activity documents and the queue of play time not uploaded yet.
     */
    private suspend fun loadCloud(): PlayTimeCloudData {
        val uid = profileRepository.currentUid()
        var profileSessions = emptyList<PlayTimeSession>()
        val games = uid?.let {
            readOrNull {
                // A profile document that does not exist yet simply has no games.
                withTimeoutOrNull(CLOUD_TIMEOUT_MS) {
                    val profile = profileRepository.observeProfile(it).first()
                    profileSessions = profile?.recentSessions.orEmpty()
                    profile?.games ?: emptyList()
                }
            }
        }
        val activity = if (games != null) {
            readOrNull { withTimeoutOrNull(CLOUD_TIMEOUT_MS) { profileRepository.loadPlayerActivity(ACTIVITY_DAYS) } }
        } else {
            null
        }
        val unflushed = uid?.let { runCatching { syncCacheRepository.snapshotUnflushed(it) }.getOrNull() }.orEmpty()
        return PlayTimeCloudData(games, activity, unflushed, profileSessions)
    }

    private suspend fun <T> readOrNull(block: suspend () -> T?): T? = try {
        block()
    } catch (cancelled: CancellationException) {
        throw cancelled
    } catch (_: Exception) {
        null
    }

    /** Profile totals per game, joined with the installed games so their names and icons show. */
    private fun buildCloudGameStats(
        games: List<InstalledVitaGame>,
        cloudGames: List<PlayTimeCloudGame>
    ): List<PlayTimeGameStats> {
        val installedByKey = games.associateBy { ProfileDocLogic.buildGameKey(it.titleId) }
        val played = cloudGames.map { cloud ->
            val installed = installedByKey[cloud.gameKey]
            PlayTimeGameStats(
                titleId = installed?.titleId ?: cloud.titleId,
                title = installed?.title ?: cloud.title,
                iconPath = installed?.iconPath,
                totalMs = cloud.totalMs,
                sessionCount = cloud.sessionCount,
                lastPlayedAt = cloud.lastPlayedAt
            )
        }
        val playedKeys = cloudGames.mapTo(HashSet()) { it.gameKey }
        val unplayed = games.filter { ProfileDocLogic.buildGameKey(it.titleId) !in playedKeys }.map { installed ->
            PlayTimeGameStats(
                titleId = installed.titleId,
                title = installed.title,
                iconPath = installed.iconPath,
                totalMs = 0L,
                sessionCount = 0,
                lastPlayedAt = null
            )
        }
        return (played + unplayed).sortedWith(
            compareByDescending<PlayTimeGameStats> { it.totalMs }
                .thenBy { it.title.lowercase() }
        )
    }

    private fun buildDayStats(sessions: List<PlayTimeSession>): List<PlayTimeDayStats> {
        val now = System.currentTimeMillis()
        val today = startOfDay(now)
        val firstDay = addDays(today, -13)
        val totals = mutableMapOf<Long, Long>()

        sessions.forEach { session ->
            val sessionEnd = session.effectiveEndMs(now)
            var cursor = max(session.startedAt, firstDay)
            while (cursor < sessionEnd) {
                val dayStart = startOfDay(cursor)
                val dayEnd = addDays(dayStart, 1)
                val sliceEnd = minOf(sessionEnd, dayEnd)
                if (dayStart >= firstDay) {
                    totals[dayStart] = (totals[dayStart] ?: 0L) + max(0L, sliceEnd - cursor)
                }
                cursor = sliceEnd
            }
        }

        return (0..13).map { offset ->
            val dayStart = addDays(firstDay, offset)
            PlayTimeDayStats(
                dayStartMs = dayStart,
                label = dayLabel(dayStart, now),
                totalMs = totals[dayStart] ?: 0L
            )
        }
    }

    /** The last 14 days with totals from [totalsFor], which gets the day starts oldest first. */
    private fun buildDayStats(totalsFor: (List<Long>) -> List<Long>): List<PlayTimeDayStats> {
        val now = System.currentTimeMillis()
        val firstDay = addDays(startOfDay(now), -13)
        val dayStarts = (0..13).map { addDays(firstDay, it) }
        val totals = totalsFor(dayStarts)
        return dayStarts.mapIndexed { index, dayStart ->
            PlayTimeDayStats(
                dayStartMs = dayStart,
                label = dayLabel(dayStart, now),
                totalMs = totals.getOrElse(index) { 0L }
            )
        }
    }

    /** Calendar arithmetic: a day is 23 or 25 hours long where the clocks change. */
    private fun addDays(dayStartMs: Long, days: Int): Long {
        return Calendar.getInstance().apply {
            timeInMillis = dayStartMs
            add(Calendar.DAY_OF_MONTH, days)
        }.timeInMillis
    }

    private fun startOfDay(timeMs: Long): Long {
        return Calendar.getInstance().apply {
            timeInMillis = timeMs
            set(Calendar.HOUR_OF_DAY, 0)
            set(Calendar.MINUTE, 0)
            set(Calendar.SECOND, 0)
            set(Calendar.MILLISECOND, 0)
        }.timeInMillis
    }

    private fun dayLabel(dayStartMs: Long, now: Long): PlayTimeDayLabel {
        val calendar = Calendar.getInstance().apply { timeInMillis = dayStartMs }
        val today = startOfDay(now)
        return when (dayStartMs) {
            today -> PlayTimeDayLabel.Today
            addDays(today, -1) -> PlayTimeDayLabel.Yesterday
            else -> PlayTimeDayLabel.Date("${calendar.get(Calendar.DAY_OF_MONTH)}/${calendar.get(Calendar.MONTH) + 1}")
        }
    }

    private companion object {
        const val CLOUD_TIMEOUT_MS = 6_000L
        const val ACTIVITY_DAYS = 16L
    }
}
