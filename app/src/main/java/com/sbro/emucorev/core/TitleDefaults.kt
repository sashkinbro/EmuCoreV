// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team

package com.sbro.emucorev.core

/**
 * Built-in per-title defaults. The native core owns the list (config/title_defaults.h); TitleDefaultsTableTest fails
 * when this copy differs. Effective value: the user's per-game override, else the global option when on, else the
 * title default.
 */
object TitleDefaults {
    val HIGH_ACCURACY_TITLES: Set<String> = setOf(
        // Injustice: Gods Among Us
        "PCSB00356", "PCSE00271", "PCSG00353",
        // Borderlands 2
        "PCSE00383", "PCSF00570", "PCSF00576", "PCSG00400",
        // Ridge Racer
        "PCSB00048", "PCSE00001", "PCSG00001",
    )

    fun highAccuracy(titleId: String): Boolean = titleId.trim() in HIGH_ACCURACY_TITLES

    /** [global] with the title defaults applied: what a game without a user override runs with. */
    fun applyTo(titleId: String, global: VitaCoreConfig): VitaCoreConfig =
        if (highAccuracy(titleId) && !global.highAccuracy) global.copy(highAccuracy = true) else global
}
