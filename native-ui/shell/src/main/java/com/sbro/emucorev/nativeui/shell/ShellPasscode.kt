// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.nativeui.shell

import android.content.SharedPreferences
import android.util.Base64
import java.security.MessageDigest
import java.security.SecureRandom

/** The passcode of the screen lock: only a salted hash is kept, and how often it was entered wrong. */
internal class PasscodeStore(private val prefs: SharedPreferences) {
    val isSet: Boolean get() = prefs.contains(HASH)

    /** Tries left before the screen stays locked for a while. */
    val triesLeft: Int get() = MAX_TRIES - prefs.getInt(TRIES, 0)
    /** True while entering is refused after too many wrong tries. */
    val blocked: Boolean
        get() {
            val since = System.currentTimeMillis() - prefs.getLong(BLOCKED_AT, Long.MIN_VALUE / 2)
            return since in 0 until BLOCK_MILLIS
        }

    fun set(passcode: String) {
        val salt = ByteArray(16).also(SecureRandom()::nextBytes)
        prefs.edit().putString(SALT, encode(salt)).putString(HASH, encode(hash(salt, passcode)))
            .remove(TRIES).remove(BLOCKED_AT).apply()
    }

    fun clear() = prefs.edit().remove(SALT).remove(HASH).remove(TRIES).remove(BLOCKED_AT).apply()

    /** Counts a wrong passcode; after the last try entering is refused for [BLOCK_MILLIS]. */
    fun check(passcode: String): Boolean {
        val salt = prefs.getString(SALT, null)?.let { Base64.decode(it, Base64.NO_WRAP) } ?: return true
        val stored = prefs.getString(HASH, null)?.let { Base64.decode(it, Base64.NO_WRAP) } ?: return true
        if (MessageDigest.isEqual(stored, hash(salt, passcode))) {
            prefs.edit().remove(TRIES).remove(BLOCKED_AT).apply()
            return true
        }
        val tries = prefs.getInt(TRIES, 0) + 1
        if (tries < MAX_TRIES) prefs.edit().putInt(TRIES, tries).apply()
        else prefs.edit().remove(TRIES).putLong(BLOCKED_AT, System.currentTimeMillis()).apply()
        return false
    }

    private fun hash(salt: ByteArray, passcode: String): ByteArray =
        MessageDigest.getInstance("SHA-256").apply { update(salt) }.digest(passcode.toByteArray())

    private fun encode(bytes: ByteArray) = Base64.encodeToString(bytes, Base64.NO_WRAP)

    private companion object {
        const val SALT = "passcode_salt"
        const val HASH = "passcode_hash"
        const val TRIES = "passcode_tries"
        const val BLOCKED_AT = "passcode_blocked_at"
        // PROVISIONAL: the console's number of tries and its waiting time are not known.
        const val MAX_TRIES = 5
        const val BLOCK_MILLIS = 60_000L
    }
}

/**
 * One run of the passcode dialog (passcode_pad.h asks and shows, this decides): setting a passcode takes it twice,
 * entering one compares it. Texts are those of auth_plugin.rco. Called on one thread only.
 */
internal class PasscodeFlow(
    private val purpose: Purpose,
    private val store: PasscodeStore,
    private val screen: Screen,
    private val done: () -> Unit,
) {
    enum class Purpose { SET, CHANGE, ENTER, UNLOCK }

    interface Screen {
        fun ask(text: Int)
        fun message(text: Int, vararg arguments: Any)
        fun finish(accepted: Boolean)
        /** The phone has a lock of its own, so its owner can prove to be one. */
        val ownerKnown: Boolean
        /** Too many wrong tries: the owner of the phone may take the passcode away. */
        fun offerReset()
        /** The passcode was deleted. */
        fun cleared()
    }

    private var first: String? = null
    private var refused = false
    private var deleting = false

    fun start() {
        if (entering && store.blocked) refuse() else question()
    }

    fun digits(entered: String) {
        if (entering) {
            when {
                store.check(entered) -> accept()
                store.blocked -> refuse()
                else -> screen.message(R.string.native_ui_pass_wrong_left, store.triesLeft)
            }
            return
        }
        val before = first
        when {
            before == null -> {
                first = entered
                screen.ask(if (purpose == Purpose.CHANGE) R.string.native_ui_pass_again_new else R.string.native_ui_pass_again)
            }
            before == entered -> { store.set(entered); accept() }
            // The first one is asked for again (real console).
            else -> { first = null; screen.message(R.string.native_ui_pass_mismatch) }
        }
    }

    /** OK of a message. */
    fun confirmed() {
        when {
            !refused -> question()
            // Nobody is shut out for good by a forgotten passcode.
            deleting -> { store.clear(); screen.cleared(); screen.finish(purpose == Purpose.UNLOCK) }
            screen.ownerKnown -> { screen.finish(false); screen.offerReset() }
            else -> { deleting = true; screen.message(R.string.native_ui_pass_deleted) }
        }
    }

    fun canceled() = screen.finish(false)

    private fun accept() {
        screen.finish(true)
        done()
    }

    private val entering get() = purpose == Purpose.ENTER || purpose == Purpose.UNLOCK

    private fun question() = screen.ask(
        when (purpose) {
            Purpose.SET -> R.string.native_ui_pass_set
            Purpose.CHANGE -> R.string.native_ui_pass_set_new
            Purpose.ENTER -> R.string.native_ui_pass_enter_current
            Purpose.UNLOCK -> R.string.native_ui_pass_unlock
        }
    )

    private fun refuse() {
        refused = true
        screen.message(R.string.native_ui_pass_wait)
    }
}
