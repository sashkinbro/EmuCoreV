// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import com.sbro.emucorev.R

private val OFF_ON = R.string.help_preview_off to R.string.help_preview_on

/**
 * Built-in scene effects for the Vita video options, labelled with the real choices the option offers:
 * the resolution multiplier, the sample counts and the screen filter names are shown as the options name them.
 */
internal val vitaKindPreviews: List<KindPreview> = listOf(
    KindPreview(R.string.settings_help_resolution, HelpPreviewKind.Upscale, labelText = previewTexts("1x", "4x")),
    KindPreview(R.string.settings_help_anisotropic, HelpPreviewKind.Anisotropic, labelText = previewTexts("1x", "16x")),
    KindPreview(R.string.settings_help_msaa, HelpPreviewKind.Fxaa, labelText = PreviewLabelText {
        it.getString(R.string.help_preview_off) to "4x"
    }),
    KindPreview(R.string.settings_help_screen_filter, HelpPreviewKind.TextureFiltering,
        labelText = previewTexts("Nearest", "Bilinear")),
    KindPreview(R.string.settings_help_vsync, HelpPreviewKind.VSync, OFF_ON),
    KindPreview(R.string.settings_help_frame_generation, HelpPreviewKind.FrameLimiter, labelText = previewTexts("30", "60")),
    KindPreview(R.string.settings_help_aspect_ratio, HelpPreviewKind.AspectRatio),
    KindPreview(R.string.settings_help_frame_limit, HelpPreviewKind.FrameLimiter, labelText = PreviewLabelText {
        it.getString(R.string.settings_frame_limit_auto) to "30"
    }),
    KindPreview(R.string.game_frame_rate_help, HelpPreviewKind.FrameLimiter, labelText = previewTexts("30", "60"))
)

private val LESS_MORE = R.string.help_preview_less to R.string.help_preview_more
private val SIDE = PreviewLayout.SideBySide

/** A two-picture drawing of a setting; [scene] puts the game scene under it and offers the scene switch. */
private fun side(drawer: PreviewDrawer, labels: Pair<Int, Int>? = OFF_ON, scene: Boolean = false, labelText: PreviewLabelText? = null) =
    CustomPreview(drawer, usesScene = scene, layout = SIDE, labels = if (labelText == null) labels else null, labelText = labelText)

/** Custom previews for options only the Vita app has. */
internal val vitaPreviews: List<Pair<Int, CustomPreview>> by lazy {
    // Settings that reuse another option's picture: the same effect under the Vita option's own help text.
    fun same(help: Int, like: Int, labels: Pair<Int, Int>? = null): Pair<Int, CustomPreview>? =
        CUSTOM_PREVIEWS_BASE.firstOrNull { it.first == like }?.let { (_, p) -> help to if (labels != null) p.labeled(labels = labels) else p }
    listOfNotNull(
        same(R.string.settings_help_gamepad_swap_sticks, R.string.help_input_swap_sticks, OFF_ON),
        same(R.string.settings_help_gamepad_trigger_threshold, R.string.controls_trigger_deadzone_help)
    ) + vitaGraphicsEntries + vitaSystemEntries + vitaAppEntries
}

/** Video, texture, log and driver options. */
private val vitaGraphicsEntries: List<Pair<Int, CustomPreview>> by lazy {
    listOf(
        R.string.settings_help_gpu_driver to side(gfxGpuDriverAdreno, R.string.settings_gpu_driver_system to R.string.settings_gpu_driver_custom),
        R.string.settings_help_gpu_driver_installed to side(gfxGpuDriverAdreno, R.string.settings_gpu_driver_system to R.string.settings_gpu_driver_custom),
        R.string.settings_help_gpu_memory_mapping to side(vpMemoryMapping, labelText = previewTexts("Page Table", "Double Buffer")),
        R.string.settings_help_async_pipeline to side(vpAsyncPipeline),
        R.string.settings_help_shader_cache to side(vpShaderCache),
        R.string.settings_help_shader_compilation_notice to side(vpShaderNotice, scene = true),
        R.string.settings_help_high_accuracy to side(vpHighAccuracy, scene = true),
        R.string.settings_help_import_textures to side(vpImportTextures),
        R.string.settings_help_export_textures to side(vpExportTextures),
        R.string.settings_help_export_as_png to side(vpExportPng, labelText = previewTexts("DDS", "PNG")),
        R.string.settings_help_screenshot_format to side(vpScreenshotFormat, labelText = PreviewLabelText {
            it.getString(R.string.settings_screenshot_format_jpeg) to it.getString(R.string.settings_screenshot_format_png)
        }),
        R.string.settings_help_validation_layer to side(vpLogDrawer(0)),
        R.string.settings_help_log_active_shaders to side(vpLogDrawer(1)),
        R.string.settings_help_compatibility_warnings to side(vpLogDrawer(2)),
        R.string.settings_help_archive_install_log to side(vpLogDrawer(3)),
        // The performance counter: the same drawings as the other apps' overlay options.
        R.string.stats_help_enabled to side(gfxShowFps, scene = true),
        R.string.stats_help_mode to side(gfxFpsMode, R.string.stats_mode_fps to R.string.stats_mode_detailed, scene = true),
        R.string.stats_help_position to side(gfxFpsPosition, scene = true, labelText = PreviewLabelText {
            it.getString(R.string.stats_bottom_left) to listOf(R.string.stats_top_left, R.string.stats_top_right, R.string.stats_bottom_right)
                .joinToString(" · ") { res -> it.getString(res) }
        }),
        R.string.stats_help_size to side(gfxFpsScale, LESS_MORE, scene = true),
        R.string.stats_help to side(gfxFpsMetrics, LESS_MORE, scene = true)
    )
}

/** System, audio, microphone, camera, input and network options. */
private val vitaSystemEntries: List<Pair<Int, CustomPreview>> by lazy {
    listOf(
        R.string.settings_help_firmware_base to side(vpFirmwareBase, R.string.help_preview_before to R.string.help_preview_after),
        R.string.settings_help_firmware_fonts to side(vpFirmwareFonts, R.string.help_preview_before to R.string.help_preview_after),
        R.string.settings_help_ngs_enable to side(vpNgs),
        R.string.settings_help_mic_enable to side(vpMicEnable),
        R.string.settings_help_mic_input_device to side(vpMicDevice, R.string.settings_mic_device_builtin to R.string.settings_mic_device_wired),
        R.string.settings_help_mic_gain to side(vpMicGain, labelText = previewTexts("50%", "200%")),
        R.string.settings_help_camera_source to side(vpCameraSource, labelText = PreviewLabelText {
            (it.getString(R.string.settings_camera_source_solid) + " · " + it.getString(R.string.settings_camera_source_image)) to
                it.getString(R.string.settings_camera_source_real)
        }),
        R.string.settings_help_camera_device to side(vpCameraDevice, R.string.settings_camera_front to R.string.settings_camera_back),
        R.string.settings_help_pstv_mode to side(vpPstv, scene = true),
        R.string.settings_help_confirm_button to side(vpConfirmButton, R.string.settings_confirm_cross to R.string.settings_confirm_circle),
        R.string.settings_help_show_quick_bar to side(vpQuickBar, scene = true),
        R.string.settings_help_psn_signed_in to side(vpPsn),
        R.string.settings_help_http_features to side(vpHttp),
        R.string.settings_help_file_loading_delay to side(vpFileLoadingDelay, labelText = PreviewLabelText {
            it.getString(R.string.settings_file_loading_delay_value, 50) to it.getString(R.string.settings_file_loading_delay_value, 500)
        }),
        R.string.settings_help_show_touch_switch to side(vpTouchSwitch, scene = true),
        R.string.settings_help_gamepad_button_profile to side(vpButtonProfile, labelText = PreviewLabelText {
            it.getString(R.string.settings_gamepad_profile_standard) to
                (it.getString(R.string.settings_gamepad_profile_swap_cross_circle) + " · " + it.getString(R.string.settings_gamepad_profile_nintendo_face))
        }),
        R.string.settings_help_gamepad_invert_x to side(InvertDrawer(vertical = false, aim = true, name = "R")),
        // Motion and rumble reuse the controls drawings.
        R.string.settings_help_disable_motion to side(GyroDrawer(1f, 0f, jitter = false), scene = true),
        R.string.settings_gyro_invert_x_desc to side(GyroInvertDrawer(vertical = false)),
        R.string.settings_gyro_invert_y_desc to side(GyroInvertDrawer(vertical = true)),
        R.string.settings_help_vibration_enable to side(PadRumbleDrawer(buttons = false, ampBefore = 0f, ampAfter = 1f)),
        R.string.settings_help_vibration_strength to
            side(PadRumbleDrawer(buttons = false, ampBefore = 0.35f, ampAfter = 1f, tagBefore = "35%", tagAfter = "100%"), LESS_MORE),
        R.string.settings_help_test_vibration to side(padTestDrawer, null),
        R.string.settings_help_device_vibration_fallback to side(fallbackDrawer)
    )
}

/** App options: cheats, home screen and look. */
private val vitaAppEntries: List<Pair<Int, CustomPreview>> by lazy {
    listOf(
        R.string.cheat_manager_enable_desc to side(aaCheats, scene = true),
        R.string.settings_show_recent_games_desc to side(aaRecentGames),
        R.string.settings_help_home_swipes to side(vaHomeSwipes),
        R.string.settings_help_theme_mode to side(xuTheme, labelText = PreviewLabelText {
            it.getString(R.string.settings_theme_system) to listOf(
                R.string.settings_theme_light, R.string.settings_theme_dark, R.string.settings_theme_neon, R.string.settings_theme_pro
            ).joinToString(" · ") { res -> it.getString(res) }
        }),
        R.string.settings_help_app_font to side(aaAppFont, labelText = PreviewLabelText { it.getString(R.string.customization_font_system) to "Rubik" }),
        R.string.settings_help_text_size to side(aaFontSize, LESS_MORE),
        R.string.settings_help_interface_scale to CustomPreview(aaInterfaceScale, labels = LESS_MORE),
        R.string.settings_help_cover_size to side(aaGridSize, LESS_MORE),
        R.string.settings_customization_background_help to CustomPreview(aaCustomBackground),
        R.string.settings_customization_drawer_help to side(vaDrawerStyle, labelText = PreviewLabelText {
            it.getString(R.string.settings_drawer_style_classic) to listOf(
                R.string.settings_drawer_style_compact, R.string.settings_drawer_style_glass, R.string.settings_drawer_style_console
            ).joinToString(" · ") { res -> it.getString(res) }
        }),
        R.string.settings_game_menu_layout_help to side(vaMenuLayout, labelText = PreviewLabelText {
            it.getString(R.string.settings_game_menu_layout_sidebar) to listOf(
                R.string.settings_game_menu_layout_dashboard, R.string.settings_game_menu_layout_command_center, R.string.settings_game_menu_layout_compact
            ).joinToString(" · ") { res -> it.getString(res) }
        }),
        R.string.settings_help_tv_interface to side(aaTvInterface, R.string.settings_tv_interface_standard to R.string.settings_tv_interface_tv),
        R.string.settings_help_system_language to side(xuLanguage, labelText = previewTexts("EN", "UA · 繁 · AR")),
        R.string.settings_trophy_sound_description to side(raSoundEffects, R.string.settings_trophy_sound_off to R.string.help_preview_on, scene = true),
        // Slang shader chain over the picture.
        R.string.emulation_shaders_help_enable to CustomPreview(gfxShaderEnable, usesScene = true, labels = OFF_ON),
        R.string.settings_help_shader_preset to CustomPreview(gfxShaderPreset, usesScene = true),
        // What friends see in Discord.
        R.string.discord_enabled_desc to side(DiscordCardDrawer(0)),
        R.string.discord_share_title_desc to side(DiscordCardDrawer(1)),
        R.string.discord_share_serial_desc to side(DiscordCardDrawer(2)),
        // Backups on Google Drive.
        R.string.drive_help_include_save_data to side(vaDriveSaves),
        R.string.drive_help_after_game to side(vaDriveAfterGame),
        R.string.drive_help_wifi to side(vaDriveWifi),
        R.string.drive_help_charging to side(vaDriveCharging),
        R.string.drive_help_schedule to side(vaDriveSchedule, labelText = PreviewLabelText {
            it.getString(R.string.drive_manual) to it.getString(R.string.drive_hours, 6)
        }),
        R.string.drive_help_retention to side(vaDriveRetention, labelText = previewTexts("3", "10")),
        // Points of the rear panel.
        R.string.rear_touch_help_inherit to side(OwnSettingsDrawer(remap = true), R.string.rear_touch_global to R.string.rear_touch_game),
        R.string.rear_touch_help_trigger to side(vaRearTrigger, R.string.rear_touch_trigger_hold to R.string.rear_touch_trigger_toggle),
        R.string.rear_touch_help_position to side(vaRearPosition, R.string.rear_touch_fixed to R.string.rear_touch_drag),
        R.string.rear_touch_zone_hint to side(vaRearZone, R.string.rear_touch_zone_full to R.string.rear_touch_zone_left),
        R.string.rear_touch_help_screen to side(vaRearScreenButton, scene = true)
    )
}