// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

package com.sbro.emucorev.ui.common

import androidx.annotation.StringRes
import com.sbro.emucorev.R

/** Name of a frame generation mode; null is the per-game choice to follow the general settings. */
@StringRes
fun frameGenerationLabel(mode: String?): Int = when (mode) {
    null -> R.string.settings_frame_generation_global
    "performance" -> R.string.settings_frame_generation_performance
    "quality" -> R.string.settings_frame_generation_quality
    else -> R.string.settings_frame_generation_off
}
