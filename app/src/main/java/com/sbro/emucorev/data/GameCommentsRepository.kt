// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import com.google.android.gms.tasks.Task
import com.google.firebase.auth.FirebaseAuth
import com.google.firebase.firestore.AggregateField
import com.google.firebase.firestore.AggregateSource
import com.google.firebase.firestore.FieldValue
import com.google.firebase.firestore.FirebaseFirestore
import com.google.firebase.firestore.ListenerRegistration
import com.google.firebase.firestore.Query
import kotlinx.coroutines.suspendCancellableCoroutine
import java.util.Date
import kotlin.coroutines.resume
import kotlin.coroutines.resumeWithException

/** Average player rating of a game and how many ratings it is based on. */
data class CommentRatingSummary(val average: Double, val count: Long)

data class GameComment(
    val id: String,
    val uid: String,
    val displayName: String,
    val photoURL: String = "",
    val text: String,
    val rating: Int,
    val phoneBrand: String = "",
    val phoneId: String = "",
    val phoneModel: String = "",
    val phoneName: String = "",
    val phoneCpu: String = "",
    val phoneRam: String = "",
    val createdAt: Date? = null
) {
    val deviceTitle: String
        get() = DeviceMarketName.corrected(phoneName.ifBlank {
            listOf(phoneBrand, phoneModel)
                .filter { it.isNotBlank() }
                .joinToString(" ")
        })

    val deviceSpecs: String
        get() = listOf(phoneCpu, phoneRam)
            .filter { it.isNotBlank() }
            .joinToString(" • ")
}

data class GameCommentDeviceInfo(
    val phoneBrand: String,
    val phoneId: String,
    val phoneModel: String,
    val phoneName: String,
    val phoneCpu: String,
    val phoneRam: String
)

/**
 * Game comments shared with the EmuCoreV website: one top-level `game_comments` collection keyed by
 * the catalog's IGDB id as a string (the site's `String(igdb_id)`), with the server time in
 * `timestamp`. The field set matches firestore.rules exactly; anything else is rejected.
 */
class GameCommentsRepository(
    private val firestore: FirebaseFirestore = FirebaseFirestore.getInstance(),
    private val auth: FirebaseAuth = FirebaseAuth.getInstance()
) {

    private fun commentsOf(gameId: String): Query =
        firestore.collection(COLLECTION).whereEqualTo(FIELD_GAME_ID, gameId)

    fun observeComments(
        gameId: String,
        onUpdate: (List<GameComment>) -> Unit,
        onError: (Throwable) -> Unit
    ): ListenerRegistration {
        return commentsOf(gameId)
            .orderBy(FIELD_TIMESTAMP, Query.Direction.DESCENDING)
            .limit(PAGE_LIMIT)
            .addSnapshotListener { snapshot, error ->
                if (error != null) {
                    onError(error)
                    return@addSnapshotListener
                }
                val comments = snapshot?.documents?.mapNotNull { document ->
                    val text = document.getString("text")?.trim().orEmpty()
                    if (text.isBlank()) return@mapNotNull null
                    GameComment(
                        id = document.id,
                        uid = document.getString("uid").orEmpty(),
                        displayName = document.getString("displayName")?.trim().orEmpty(),
                        photoURL = document.getString("photoURL").orEmpty(),
                        text = text,
                        rating = (document.getLong("rating") ?: 0L).toInt().coerceIn(0, 5),
                        phoneBrand = document.getString("phoneBrand").orEmpty(),
                        phoneId = document.getString("phoneId").orEmpty(),
                        phoneModel = document.getString("phoneModel").orEmpty(),
                        phoneName = document.getString("phoneName").orEmpty(),
                        phoneCpu = document.getString("phoneCpu").orEmpty(),
                        phoneRam = document.getString("phoneRam").orEmpty(),
                        // A just-posted comment has no server time yet: show it as "now".
                        createdAt = document.getTimestamp(FIELD_TIMESTAMP)?.toDate() ?: Date()
                    )
                }.orEmpty()
                onUpdate(comments)
            }
    }

    suspend fun addComment(
        gameId: String,
        rating: Int,
        text: String,
        device: GameCommentDeviceInfo
    ) {
        val user = auth.currentUser ?: error("Sign in required.")
        val data = commentPayload(
            gameId = gameId,
            rating = rating,
            text = text,
            uid = user.uid,
            displayName = user.displayName,
            email = user.email,
            photoUrl = user.photoUrl?.toString(),
            device = device
        ) + (FIELD_TIMESTAMP to FieldValue.serverTimestamp())
        firestore.collection(COLLECTION).add(data).await()
    }

    /**
     * Average rating and count through one server aggregation (one read per 1000 comments) instead
     * of downloading every comment of the game.
     */
    suspend fun fetchRatingSummary(gameId: String): CommentRatingSummary {
        val rating = AggregateField.average("rating")
        val count = AggregateField.count()
        val snapshot = commentsOf(gameId)
            .aggregate(count, rating)
            .get(AggregateSource.SERVER)
            .await()
        return CommentRatingSummary(
            average = snapshot.getDouble(rating) ?: 0.0,
            count = snapshot.getLong(count) ?: 0L
        )
    }

    private suspend fun <T> Task<T>.await(): T = suspendCancellableCoroutine { continuation ->
        addOnSuccessListener { result -> continuation.resume(result) }
        addOnFailureListener { error -> continuation.resumeWithException(error) }
        addOnCanceledListener { continuation.cancel() }
    }

    companion object {
        const val COLLECTION = "game_comments"
        const val FIELD_GAME_ID = "gameId"
        const val FIELD_TIMESTAMP = "timestamp"
        const val MAX_TEXT_LENGTH = 800
        private const val PAGE_LIMIT = 60L

        /** The site's id for a catalog game: the IGDB id as a decimal string. */
        fun gameIdFor(igdbId: Long): String = igdbId.toString()

        /**
         * Every field firestore.rules allows except `timestamp`, already within its limits. An
         * e-mail address is never published as a name: its local part stands in for a missing name.
         */
        internal fun commentPayload(
            gameId: String,
            rating: Int,
            text: String,
            uid: String,
            displayName: String?,
            email: String?,
            photoUrl: String?,
            device: GameCommentDeviceInfo
        ): Map<String, Any> {
            val cleanText = text.trim()
            require(cleanText.isNotEmpty()) { "Comment text is required." }
            require(cleanText.length <= MAX_TEXT_LENGTH) { "Comment is too long." }
            val name = displayName?.trim()?.takeIf { it.isNotEmpty() }
                ?.let { if ('@' in it) it.substringBefore('@').trim() else it }
                ?.takeIf { it.isNotEmpty() }
                ?: email?.substringBefore('@')?.trim()?.takeIf { it.isNotEmpty() }
                ?: "Player"
            // Rule: a brand needs a device id, so drop the brand when the id is unknown.
            val phoneId = device.phoneId.take(80)
            return mapOf(
                FIELD_GAME_ID to gameId,
                "rating" to rating.coerceIn(1, 5),
                "text" to cleanText,
                "uid" to uid,
                "displayName" to name.take(120),
                "photoURL" to photoUrl.orEmpty().take(500),
                "phoneBrand" to if (phoneId.isEmpty()) "" else device.phoneBrand.take(80),
                "phoneId" to phoneId,
                "phoneModel" to device.phoneModel.take(160),
                "phoneName" to device.phoneName.take(200),
                "phoneCpu" to device.phoneCpu.take(160),
                "phoneRam" to device.phoneRam.take(80)
            )
        }
    }
}
