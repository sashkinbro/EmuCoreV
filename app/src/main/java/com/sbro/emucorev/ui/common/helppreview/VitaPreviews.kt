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
    KindPreview(R.string.settings_help_stretch_display, HelpPreviewKind.AspectRatio, OFF_ON),
    KindPreview(R.string.settings_help_frame_limit, HelpPreviewKind.FrameLimiter, labelText = PreviewLabelText {
        it.getString(R.string.settings_frame_limit_auto) to "30"
    }),
    KindPreview(R.string.game_frame_rate_help, HelpPreviewKind.FrameLimiter, labelText = previewTexts("30", "60"))
)

/** Custom previews for options only the Vita app has. */
internal val vitaPreviews: List<Pair<Int, CustomPreview>> by lazy {
    // Settings that reuse another option's picture: the same effect under the Vita option's own help text.
    fun same(help: Int, like: Int, labels: Pair<Int, Int>? = null): Pair<Int, CustomPreview>? =
        CUSTOM_PREVIEWS_BASE.firstOrNull { it.first == like }?.let { (_, p) -> help to if (labels != null) p.labeled(labels = labels) else p }
    listOfNotNull(
        same(R.string.settings_help_gamepad_swap_sticks, R.string.help_input_swap_sticks, OFF_ON),
        same(R.string.settings_help_gamepad_trigger_threshold, R.string.controls_trigger_deadzone_help)
    )
}
