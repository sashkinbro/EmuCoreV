// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

package com.sbro.emucorev.ui.common

import androidx.annotation.StringRes
import com.sbro.emucorev.R

/** A game's own choice for touches on the on-screen buttons; null follows the general settings. */
@StringRes
fun touchThroughLabel(choice: Boolean?): Int = when (choice) {
    null -> R.string.settings_frame_generation_global
    true -> R.string.controls_touch_through_on
    false -> R.string.settings_frame_generation_off
}
