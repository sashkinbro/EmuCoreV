/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 */
package com.sbro.emucorev.ui.emulation

/** Title id of the PKGj homebrew (its vita-toolchain TITLE_ID, unchanged across releases). */
private const val PKGJ_TITLE_ID = "PKGJ00000"

/** The single PKGj detector: the title id, or (when the id is unknown) the exact param.sfo name. */
internal fun isPkgjTitle(titleId: String?, appName: String? = null): Boolean {
    val id = titleId?.trim()
    if (!id.isNullOrEmpty()) return id.equals(PKGJ_TITLE_ID, ignoreCase = true)
    return appName?.trim().equals("PKGj", ignoreCase = true)
}

/**
 * Controls PKGj reads: d-pad (list navigation), cross/circle (confirm/cancel), triangle and
 * square (menus/options) and start/select. Start and select are kept because their use in
 * every PKGj release is not verified; sticks, L/R shoulders and the touch switch are not read.
 */
internal val PKGJ_TOUCH_CONTROL_IDS: Set<String> = setOf(
    TouchControlIds.DPAD_UP, TouchControlIds.DPAD_DOWN, TouchControlIds.DPAD_LEFT, TouchControlIds.DPAD_RIGHT,
    TouchControlIds.CROSS, TouchControlIds.CIRCLE, TouchControlIds.TRIANGLE, TouchControlIds.SQUARE,
    TouchControlIds.START, TouchControlIds.SELECT
)

/** Drops every control PKGj does not use (also custom copies/combos bound to unused actions). */
internal fun filterTouchLayoutForTitle(
    layout: List<TouchControlElement>, titleId: String?, appName: String? = null
): List<TouchControlElement> {
    if (!isPkgjTitle(titleId, appName)) return layout
    return layout.filter { element ->
        element.actionId in PKGJ_TOUCH_CONTROL_IDS &&
            (element.secondaryActionId == null || element.secondaryActionId in PKGJ_TOUCH_CONTROL_IDS)
    }
}
