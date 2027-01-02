// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

package com.sbro.emucorev.ui.common

import androidx.annotation.StringRes
import androidx.compose.runtime.Composable
import androidx.compose.ui.res.stringResource
import com.sbro.emucorev.R

/** Name of a frame generation mode; null is a game that follows the general settings, see [helpWithAuto]. */
@StringRes
fun frameGenerationLabel(mode: String?): Int = when (mode) {
    null -> R.string.settings_frame_limit_auto
    "performance" -> R.string.settings_frame_generation_performance
    "quality" -> R.string.settings_frame_generation_quality
    else -> R.string.settings_frame_generation_off
}

/** The help of a choice that a game may leave to the general settings: says first what "Auto" stands for there. */
@Composable
fun helpWithAuto(@StringRes help: Int): String =
    stringResource(R.string.setting_auto_is_general) + "\n\n" + stringResource(help)
