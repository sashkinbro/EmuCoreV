// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import com.sbro.emucorev.R

private val OFF_ON = R.string.help_preview_off to R.string.help_preview_on
private val LESS_MORE = R.string.help_preview_less to R.string.help_preview_more
private val SIDE = PreviewLayout.SideBySide

/** Help previews for options that got their help text later (Input side). */
internal val extraInputPreviews: List<Pair<Int, CustomPreview>> = listOf(
    // Touch stick feel and idle dimming.
    R.string.help_input_floating_left_stick to
        CustomPreview(FloatingStickDrawer(right = false), usesScene = true, layout = SIDE, labels = OFF_ON),
    R.string.help_input_touch_stick_snap8 to CustomPreview(snap8Drawer, layout = SIDE, labels = OFF_ON),
    R.string.help_input_feel_game_own to CustomPreview(OwnSettingsDrawer(remap = false), layout = SIDE, labels = OFF_ON),

    // Remap profile.
    R.string.help_input_remap_game_own to CustomPreview(OwnSettingsDrawer(remap = true), layout = SIDE, labels = OFF_ON),
    R.string.help_input_swap_confirm to CustomPreview(SwapPairDrawer(shoulders = false), layout = SIDE, labels = OFF_ON),
    R.string.help_input_swap_shoulders to CustomPreview(SwapPairDrawer(shoulders = true), layout = SIDE, labels = OFF_ON),
    R.string.help_input_swap_sticks to CustomPreview(swapSticksDrawer, layout = SIDE, labels = OFF_ON),
    R.string.help_input_dpad_as_stick to CustomPreview(dpadAsStickDrawer, layout = SIDE, labels = OFF_ON),
    R.string.help_input_stick_as_dpad to CustomPreview(DpadStickDrawer(), layout = SIDE, labels = OFF_ON),
    R.string.help_input_turbo to CustomPreview(TurboDrawer(rateBefore = 0, rateAfter = 10), layout = SIDE, labels = OFF_ON),
    R.string.help_input_toggle_buttons to CustomPreview(racingModeDrawer, usesScene = true, layout = SIDE, labels = OFF_ON),
    R.string.help_input_digital_triggers to CustomPreview(digitalTriggerDrawer, layout = SIDE, labels = OFF_ON),

    // Keyboard and mouse.
    R.string.help_input_keyboard_input to CustomPreview(keyboardInputDrawer, layout = SIDE, labels = OFF_ON),
    R.string.help_input_mouse_input to CustomPreview(MouseButtonsDrawer(leftHanded = false), layout = SIDE, labels = OFF_ON),
    R.string.help_input_mouse_capture to CustomPreview(mouseCaptureDrawer, usesScene = true, layout = SIDE, labels = OFF_ON),
    R.string.help_input_mouse_left_handed to CustomPreview(MouseButtonsDrawer(leftHanded = true), layout = SIDE, labels = OFF_ON),
    R.string.help_input_mouse_sensitivity to CustomPreview(MouseGainDrawer(vertical = false), layout = SIDE, labels = LESS_MORE),
    R.string.help_input_mouse_smoothing to CustomPreview(mouseSmoothingDrawer, layout = SIDE, labels = LESS_MORE),
    R.string.help_input_mouse_invert_x to CustomPreview(MouseInvertDrawer(vertical = false), layout = SIDE, labels = OFF_ON),
    R.string.help_input_mouse_invert_y to CustomPreview(MouseInvertDrawer(vertical = true), layout = SIDE, labels = OFF_ON),

    // Game menu handle.
)
