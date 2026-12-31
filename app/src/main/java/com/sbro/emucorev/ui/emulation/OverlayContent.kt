// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

package com.sbro.emucorev.ui.emulation

/** What the overlay may draw in the game's own window, besides the menu and the keyboard of the system (windows of their own). */
internal data class OverlayContent(
    val menuOpen: Boolean,
    val systemKeyboard: Boolean,
    val builtInKeyboard: Boolean,
    /** The bar at the top stays over an open menu. */
    val quickBar: Boolean,
    val controlsEditor: Boolean,
    val guide: Boolean,
    val question: Boolean,
    /** Saving, loading, starting or leaving: all of them say so on the screen. */
    val busy: Boolean
) {
    /**
     * Nothing at all is drawn there, so the display need not read that window. Only said of the two states in which the
     * controls, the handle and the statistics are away: during play something of them is nearly always in sight.
     */
    val nothing: Boolean
        get() = (menuOpen || systemKeyboard) && !builtInKeyboard && !controlsEditor && !guide && !busy &&
            (menuOpen || !question) && (systemKeyboard || !quickBar)
}
