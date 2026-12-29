package com.sbro.emucorev.data

/** Decides which name a player is shown under. */
internal object PlayerName {

    /**
     * [name] is the one kept with the account. Firebase leaves it empty when a Google account joins an
     * older e-mail account, and the start of the e-mail used to take its place for good. The name of the
     * Google account comes first in both cases, unless the player typed that name in themself.
     */
    fun of(name: String?, email: String?, googleName: String?, chosenByPlayer: Boolean): String? {
        val own = name?.trim()?.takeIf { it.isNotEmpty() }
        val google = googleName?.trim()?.takeIf { it.isNotEmpty() }
        if (own == null) return google
        return if (google != null && !chosenByPlayer && isFromEmail(own, email)) google else own
    }

    /** True when [name] is just the part of [email] before the @. */
    fun isFromEmail(name: String, email: String?): Boolean =
        email != null && name.trim().equals(email.substringBefore('@').trim(), ignoreCase = true)
}
