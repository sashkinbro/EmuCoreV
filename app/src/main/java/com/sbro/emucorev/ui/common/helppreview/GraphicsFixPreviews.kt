// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import com.sbro.emucorev.R

private val OFF_ON = R.string.help_preview_off to R.string.help_preview_on
private val LESS_MORE = R.string.help_preview_less to R.string.help_preview_more
private val SYSTEM_CUSTOM_DRIVER = R.string.settings_gpu_driver_system to R.string.settings_gpu_driver_custom

private fun onScene(drawer: PreviewDrawer, labels: Pair<Int, Int>? = null) =
    CustomPreview(drawer, usesScene = true, labels = labels)

private fun onSceneSideBySide(drawer: PreviewDrawer, labels: Pair<Int, Int>? = null) =
    CustomPreview(drawer, usesScene = true, layout = PreviewLayout.SideBySide, labels = labels)

private fun diagram(drawer: PreviewDrawer, labels: Pair<Int, Int>? = null) =
    CustomPreview(drawer, usesScene = false, layout = PreviewLayout.SideBySide, labels = labels)

/** Help previews for: Renderer fixes and extra graphics options: hardware fixes, sprites, upscaling fixes, shaders, overlays, frame rate. */
internal val graphicsFixPreviews: List<Pair<Int, CustomPreview>> = listOf(
    // Renderer and presentation.
)
