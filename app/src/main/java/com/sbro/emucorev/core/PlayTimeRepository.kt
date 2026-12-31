// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.UUID
import kotlin.math.max
import kotlin.math.min

/** Closed sessions shorter than this are dropped when read; see readSessionsLocked. */
private const val MIN_SESSION_MS = 1_000L

data class PlayTimeSession(
    val id: String,
    val titleId: String,
    val title: String,
    val startedAt: Long,
    val endedAt: Long?,
    val durationMs: Long,
    val lastSeenAt: Long = startedAt
) {
    fun effectiveEndMs(now: Long = System.currentTimeMillis()): Long {
        if (endedAt != null) return endedAt
        val lastKnownAlive = max(startedAt, lastSeenAt)
        return min(now, lastKnownAlive + STALE_SESSION_GRACE_MS)
    }

    fun effectiveDurationMs(now: Long = System.currentTimeMillis()): Long {
        return if (endedAt == null) {
            max(0L, effectiveEndMs(now) - startedAt)
        } else {
            durationMs
        }
    }

    companion object {
        const val STALE_SESSION_GRACE_MS = 2L * 60_000L
    }
}

class PlayTimeRepository(private val context: Context) {
    private val playTimeFile: File
        get() = File(EmulatorStorage.runtimeRoot(context), "play_time.json")

    @Synchronized
    fun loadSessions(): List<PlayTimeSession> = readSessionsLocked()

    @Synchronized
    fun startSession(titleId: String, title: String, startedAt: Long = System.currentTimeMillis()): PlayTimeSession? {
        val normalizedTitleId = titleId.trim()
        if (normalizedTitleId.isBlank()) return null
        val sessions = readSessionsLocked().toMutableList()
        val closedSessions = sessions.map { session ->
            if (session.endedAt == null) {
                val recoveredEnd = recoveredEnd(session, startedAt)
                session.copy(
                    endedAt = recoveredEnd,
                    durationMs = max(0L, recoveredEnd - session.startedAt)
                )
            } else {
                session
            }
        }.toMutableList()
        val session = PlayTimeSession(
            id = "${normalizedTitleId}_${startedAt}_${UUID.randomUUID()}",
            titleId = normalizedTitleId,
            title = title.ifBlank { normalizedTitleId },
            startedAt = startedAt,
            endedAt = null,
            durationMs = 0L,
            lastSeenAt = startedAt
        )
        closedSessions += session
        writeSessionsLocked(closedSessions)
        return session
    }

    /** Closes the open session [sessionId]; returns it as stored, or null when it was not open. */
    @Synchronized
    fun finishSession(sessionId: String?, endedAt: Long = System.currentTimeMillis()): PlayTimeSession? {
        if (sessionId.isNullOrBlank()) return null
        val sessions = readSessionsLocked()
        var finished: PlayTimeSession? = null
        val updated = sessions.map { session ->
            if (session.id == sessionId && session.endedAt == null) {
                session.copy(
                    endedAt = endedAt,
                    durationMs = max(0L, endedAt - session.startedAt)
                ).also { finished = it }
            } else {
                session
            }
        }
        writeSessionsLocked(updated)
        return finished
    }

    @Synchronized
    fun finishOpenSessions(endedAt: Long = System.currentTimeMillis()): List<PlayTimeSession> {
        val sessions = readSessionsLocked()
        val recovered = mutableListOf<PlayTimeSession>()
        val updated = sessions.map { session ->
            if (session.endedAt == null) {
                val recoveredEnd = recoveredEnd(session, endedAt)
                session.copy(
                    endedAt = recoveredEnd,
                    durationMs = max(0L, recoveredEnd - session.startedAt)
                ).also { recovered += it }
            } else {
                session
            }
        }
        if (recovered.isNotEmpty()) writeSessionsLocked(updated)
        return recovered
    }

    @Synchronized
    fun touchSession(sessionId: String?, seenAt: Long = System.currentTimeMillis()) {
        if (sessionId.isNullOrBlank()) return
        val sessions = readSessionsLocked()
        var changed = false
        val updated = sessions.map { session ->
            if (session.id == sessionId && session.endedAt == null && seenAt > session.lastSeenAt) {
                changed = true
                session.copy(lastSeenAt = seenAt)
            } else {
                session
            }
        }
        if (changed) writeSessionsLocked(updated)
    }

    private fun recoveredEnd(session: PlayTimeSession, candidateEnd: Long): Long {
        val lowerBound = session.startedAt
        val upperBound = max(lowerBound, candidateEnd)
        return session.lastSeenAt.coerceIn(lowerBound, upperBound)
    }

    private fun readSessionsLocked(): List<PlayTimeSession> {
        if (!playTimeFile.exists()) return emptyList()
        return runCatching {
            val root = JSONObject(playTimeFile.readText())
            val sessions = root.optJSONArray("sessions") ?: JSONArray()
            buildList {
                for (index in 0 until sessions.length()) {
                    val item = sessions.optJSONObject(index) ?: continue
                    val titleId = item.optString("titleId").trim()
                    val startedAt = item.optLong("startedAt", 0L)
                    if (titleId.isBlank() || startedAt <= 0L) continue
                    val endedAt = item.takeIf { it.has("endedAt") && !it.isNull("endedAt") }?.optLong("endedAt")
                    val durationMs = max(0L, item.optLong("durationMs", endedAt?.minus(startedAt) ?: 0L))
                    // A closed session under a second is a boot that never got going (the game failed to load
                    // or the app was stopped right away): it would only show up as a "0s" row.
                    if (endedAt != null && durationMs < MIN_SESSION_MS) continue
                    add(
                        PlayTimeSession(
                            id = item.optString("id").ifBlank { "${titleId}_${startedAt}_legacy" },
                            titleId = titleId,
                            title = item.optString("title").ifBlank { titleId },
                            startedAt = startedAt,
                            endedAt = endedAt,
                            durationMs = durationMs,
                            lastSeenAt = item.optLong("lastSeenAt", startedAt).coerceAtLeast(startedAt)
                        )
                    )
                }
            }
        }.getOrDefault(emptyList())
    }

    private fun writeSessionsLocked(sessions: List<PlayTimeSession>) {
        val root = JSONObject()
        val array = JSONArray()
        sessions.sortedBy { it.startedAt }.forEach { session ->
            array.put(
                JSONObject()
                    .put("id", session.id)
                    .put("titleId", session.titleId)
                    .put("title", session.title)
                    .put("startedAt", session.startedAt)
                    .put("durationMs", session.durationMs)
                    .put("endedAt", session.endedAt)
                    .put("lastSeenAt", session.lastSeenAt)
            )
        }
        root.put("sessions", array)
        // A list that cannot be written (storage full, file of another user) costs a row, never the game that is starting.
        // Written beside and moved over, so the hours already played stay whole.
        runCatching { AtomicTextFile.write(playTimeFile, root.toString()) }
            .onFailure { Log.w("PlayTimeRepository", "The play time was not written", it) }
    }
}
