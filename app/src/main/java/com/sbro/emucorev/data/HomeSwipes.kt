// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

/** What a swipe on the home screen opens, by the way the finger goes; null opens nothing. Off until the user asks for it. */
data class HomeSwipes(
    val on: Boolean = false,
    val left: DrawerItemId? = DrawerItemId.VITA_MODE,
    val right: DrawerItemId? = DrawerItemId.APP_SETTINGS
) {
    companion object {
        /** The places of the side menu a swipe may lead to. */
        val TARGETS = listOf(
            DrawerItemId.APP_SETTINGS, DrawerItemId.VITA_MODE, DrawerItemId.GAME_MANAGER, DrawerItemId.ACHIEVEMENTS,
            DrawerItemId.CATALOG_SEARCH, DrawerItemId.SAVE_STATES, DrawerItemId.PLAY_TIME, DrawerItemId.PROFILE
        )
        const val NOTHING = "NOTHING"

        /** A name from a file of another version may be unknown here: then the usual place. */
        fun target(name: String?, usual: DrawerItemId?): DrawerItemId? =
            if (name == NOTHING) null else TARGETS.firstOrNull { it.name == name } ?: usual
    }
}
