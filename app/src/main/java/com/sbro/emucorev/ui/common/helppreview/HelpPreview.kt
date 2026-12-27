// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import com.sbro.emucorev.core.LocalTvUiEnvironment
import kotlin.math.sin
import android.content.Context
import android.graphics.Canvas
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.AbsoluteAlignment
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.ui.theme.neon.neonShape
import kotlinx.coroutines.launch

/**
 * What a setting's help dialog can show under its text: a live before/after comparison drawn in code
 * (no image or video files). Each kind renders its own effect on a shared miniature game scene.
 */
enum class HelpPreviewKind(internal val layout: PreviewLayout = PreviewLayout.Split) {
    Upscale,
    TextureFiltering,
    Anisotropic,
    Trilinear,
    Fxaa,
    Sharpening,
    AspectRatio(PreviewLayout.SideBySide),
    Widescreen(PreviewLayout.SideBySide),
    Deinterlacing,
    Dithering,
    Brightness,
    Contrast,
    Gamma,
    Saturation,
    VSync,
    FrameSkip,
    FrameLimiter
}

internal enum class PreviewLayout { Split, SideBySide }

/**
 * Draws one state of a custom preview. [after] is false for the "before" side and true for the "after"
 * side of the split (or the left/right picture of a side-by-side preview). [t] is seconds since the
 * dialog opened. [scene] is the race/shooter/RPG scene the user picked, for drawers that put their effect
 * on top of the game picture; drawers that don't use it simply ignore it.
 */
internal fun interface PreviewDrawer {
    fun draw(c: Canvas, w: Float, h: Float, t: Float, after: Boolean, scene: MiniScene, density: Float)
}

/** A preview with its own drawing code, registered for one or more help texts in a family file. */
internal class CustomPreview(
    val drawer: PreviewDrawer,
    /** Whether the drawing shows the game scene, so the race/shooter/RPG switch is offered. */
    val usesScene: Boolean = false,
    val layout: PreviewLayout = PreviewLayout.Split,
    /** Labels for the two sides, as string resources; defaults to "Before" / "After". */
    val labels: Pair<Int, Int>? = null,
    /** Labels built in code, for option names that are numbers or formatted values ("4x", "3 s"); wins over [labels]. */
    val labelText: PreviewLabelText? = null
) {
    /** The same preview with other side labels. */
    fun labeled(labels: Pair<Int, Int>? = this.labels, labelText: PreviewLabelText? = this.labelText) =
        CustomPreview(drawer, usesScene, layout, labels, labelText)
}

/**
 * Side labels built in code. Most labels are plain string resources ([CustomPreview.labels]); this is for the
 * option names that are numbers ("16x", "60%") or need formatting ("3 s").
 */
internal fun interface PreviewLabelText {
    fun resolve(context: Context): Pair<String, String>
}

/** Fixed side labels that need no translation, such as "4x" or "60%". */
internal fun previewTexts(before: String, after: String) = PreviewLabelText { before to after }

/** What a help dialog shows under its text: a scene effect or a custom drawing. */
class HelpPreviewSpec internal constructor(
    internal val kind: HelpPreviewKind?,
    internal val custom: CustomPreview?,
    private val kindLabels: Pair<Int, Int>? = null,
    private val kindLabelText: PreviewLabelText? = null
) {
    internal val layout: PreviewLayout get() = kind?.layout ?: custom!!.layout
    internal val usesScene: Boolean get() = kind != null || custom!!.usesScene
    internal val labels: Pair<Int, Int>? get() = kindLabels ?: custom?.labels
    internal val labelText: PreviewLabelText? get() = kindLabelText ?: custom?.labelText
}

/**
 * A built-in scene effect for one help text, with the names of the two sides. A setting with several options
 * names the two options the picture shows; a switch says Off / On; a slider says Less / More.
 */
internal class KindPreview(
    val help: Int,
    val kind: HelpPreviewKind,
    val labels: Pair<Int, Int>? = null,
    val labelText: PreviewLabelText? = null
)

/** Help texts that have a built-in scene effect; the Vita-specific ones are listed in VitaPreviews.kt. */
internal val PREVIEW_BY_HELP_TEXT: List<KindPreview> by lazy { vitaKindPreviews }

/** Every custom preview, family by family. Each family file owns its own list. */
internal val CUSTOM_PREVIEWS_BASE: List<Pair<Int, CustomPreview>> by lazy {
    controlsPreviews + audioAppPreviews + emulationPreviews + graphicsFixPreviews +
        extraInputPreviews + extraAppPreviews + dualScreenPreviews + miscPreviews + translationPreviews
}

internal val CUSTOM_PREVIEWS: List<Pair<Int, CustomPreview>> by lazy { CUSTOM_PREVIEWS_BASE + vitaPreviews }

/** The preview for a help dialog, found by its (already localized) description text. */
@Composable
fun rememberHelpPreview(description: String): HelpPreviewSpec? {
    val context = LocalContext.current
    return remember(description) { findHelpPreview(context, description) }
}

private val NAMED_PLACE = Regex("%\\d+\\\$s")

/** The text with anything in the places left for names: a help that mentions a button by the name it has on the screen. */
private fun filled(text: String) =
    Regex(text.split(NAMED_PLACE).joinToString("[^\n]+") { Regex.escape(it) })

/** Some rows show "short summary, blank line, help"; the help, which may have blank lines itself, is what a preview is filed under. */
internal fun findHelpPreview(context: Context, description: String): HelpPreviewSpec? {
    fun matches(help: Int) = context.getString(help).let {
        it == description || description.endsWith("\n\n" + it) || (NAMED_PLACE.containsMatchIn(it) && filled(it).matches(description))
    }
    return PREVIEW_BY_HELP_TEXT.firstOrNull { matches(it.help) }?.let { HelpPreviewSpec(it.kind, null, it.labels, it.labelText) }
        ?: CUSTOM_PREVIEWS.firstOrNull { matches(it.first) }?.let { HelpPreviewSpec(null, it.second) }
}

/** The before/after panel. Split previews can be compared by dragging the divider. */
@Composable
fun HelpPreviewPanel(spec: HelpPreviewSpec, modifier: Modifier = Modifier) {
    val kind = spec
    var time by remember { mutableFloatStateOf(0f) }
    LaunchedEffect(kind) {
        val start = withFrameNanos { it }
        while (true) {
            withFrameNanos { now -> time = (now - start) / 1_000_000_000f }
        }
    }
    val renderer = remember(kind) { HelpPreviewRenderer(spec.kind, spec.custom) }
    val context = LocalContext.current
    val preferences = remember(context) { AppPreferences(context) }
    val sceneKey by preferences.helpPreviewSceneFlow.collectAsState(initial = preferences.helpPreviewScene)
    val style = SceneStyle.fromKey(sceneKey)
    val scope = rememberCoroutineScope()
    val shape = neonShape(16.dp)
    val outline = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.7f)
    // Diagrams follow the theme: a light theme (custom ones too) gets the light stage. Previews of the game
    // picture keep the game's own colours.
    val lightTone = MaterialTheme.colorScheme.background.luminance() > 0.5f && !spec.usesScene
    val panelColor = if (lightTone) Color(PreviewTone.STAGE_BOTTOM) else Color.Black
    val texts = spec.labelText?.resolve(context)
    val before = texts?.first ?: stringResource(spec.labels?.first ?: R.string.help_preview_before)
    val after = texts?.second ?: stringResource(spec.labels?.second ?: R.string.help_preview_after)
    val named = texts != null || spec.labels != null

    // Never let the picture take over the dialog: its height stays within a share of the screen height,
    // so in landscape (or on a short window) it shrinks and centres instead of filling the screen.
    val screenHeight = LocalConfiguration.current.screenHeightDp
    val landscape = LocalConfiguration.current.screenWidthDp > screenHeight
    val maxPictureWidth = (screenHeight * (if (landscape) 0.66f else 0.3f) * 16f / 9f).dp
    val tv = LocalTvUiEnvironment.current.enabled

    Column(
        modifier = modifier.fillMaxWidth(),
        verticalArrangement = Arrangement.spacedBy(6.dp),
        horizontalAlignment = Alignment.CenterHorizontally
    ) {
        when (spec.layout) {
            PreviewLayout.Split -> {
                var split by remember(kind) { mutableFloatStateOf(0.5f) }
                Surface(
                    // On a TV the whole dialog fits the screen: a remote would have to scroll it.
                    modifier = Modifier.widthIn(max = if (tv) (screenHeight * 0.36f * 16f / 9f).dp else maxPictureWidth),
                    shape = shape,
                    color = panelColor,
                    border = BorderStroke(1.dp, outline)
                ) {
                    Box(
                        modifier = Modifier
                            .fillMaxWidth()
                            .aspectRatio(16f / 9f)
                            .clip(shape)
                            .pointerInput(kind) {
                                detectHorizontalDragGestures { change, _ ->
                                    change.consume()
                                    split = (change.position.x / size.width).coerceIn(0.08f, 0.92f)
                                }
                            }
                    ) {
                        Canvas(Modifier.fillMaxSize()) {
                            val t = time
                            renderer.setStyle(style)
                            drawIntoCanvas { canvas ->
                                PreviewTone.light = lightTone
                                // Without a finger to drag it the divider moves to and fro by itself.
                                val divider = if (tv) 0.5f + 0.36f * sin(t * 0.8f) else split
                                renderer.drawSplit(canvas.nativeCanvas, size.width, size.height, t, divider, density)
                                PreviewTone.light = false
                            }
                        }
                        // Each label keeps to its own half, so long option names wrap instead of meeting.
                        Box(Modifier.align(AbsoluteAlignment.TopLeft).fillMaxWidth(0.5f).padding(8.dp)) {
                            PreviewChip(before, Modifier.align(AbsoluteAlignment.TopLeft))
                        }
                        Box(Modifier.align(AbsoluteAlignment.TopRight).fillMaxWidth(0.5f).padding(8.dp)) {
                            PreviewChip(after, Modifier.align(AbsoluteAlignment.TopRight))
                        }
                    }
                }
                if (spec.usesScene) {
                    SceneSwitch(style) { picked -> preferences.helpPreviewScene = picked.key }
                }
                if (!tv) Text(
                    text = stringResource(R.string.help_preview_drag_hint),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            PreviewLayout.SideBySide -> {
                val labels = if (named) before to after else renderer.sideLabels() ?: (before to after)
                Row(
                    modifier = Modifier.widthIn(max = maxPictureWidth * 1.4f),
                    horizontalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    listOf(false, true).forEach { second ->
                        Column(
                            modifier = Modifier.weight(1f),
                            verticalArrangement = Arrangement.spacedBy(6.dp),
                            horizontalAlignment = Alignment.CenterHorizontally
                        ) {
                            Surface(shape = shape, color = panelColor, border = BorderStroke(1.dp, outline)) {
                                Canvas(
                                    Modifier
                                        .fillMaxWidth()
                                        .aspectRatio(16f / 9f)
                                        .clip(shape)
                                ) {
                                    val t = time
                                    renderer.setStyle(style)
                                    drawIntoCanvas { canvas ->
                                        PreviewTone.light = lightTone
                                        renderer.drawSide(canvas.nativeCanvas, size.width, size.height, t, second, density)
                                        PreviewTone.light = false
                                    }
                                }
                            }
                            Text(
                                text = if (second) labels.second else labels.first,
                                style = MaterialTheme.typography.labelLarge,
                                fontWeight = FontWeight.SemiBold,
                                color = MaterialTheme.colorScheme.onSurface
                            )
                        }
                    }
                }
                if (spec.usesScene) {
                    SceneSwitch(style) { picked -> preferences.helpPreviewScene = picked.key }
                }
            }
        }
    }
}

/** Race, shooter or RPG: which miniature game every preview is drawn on. Remembered for all of them. */
@Composable
private fun SceneSwitch(selected: SceneStyle, onPick: (SceneStyle) -> Unit) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(6.dp, Alignment.CenterHorizontally)
    ) {
        SceneStyle.entries.forEach { style ->
            val on = style == selected
            val label = stringResource(
                when (style) {
                    SceneStyle.Race -> R.string.help_preview_scene_race
                    SceneStyle.Shooter -> R.string.help_preview_scene_shooter
                    SceneStyle.Rpg -> R.string.help_preview_scene_rpg
                }
            )
            Surface(
                onClick = { onPick(style) },
                shape = RoundedCornerShape(50),
                color = if (on) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.6f),
                contentColor = if (on) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurfaceVariant,
                border = if (on) null else BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.6f))
            ) {
                Text(
                    text = label,
                    modifier = Modifier.padding(horizontal = 14.dp, vertical = 7.dp),
                    style = MaterialTheme.typography.labelLarge,
                    fontWeight = if (on) FontWeight.Bold else FontWeight.Medium
                )
            }
        }
    }
}

@Composable
private fun PreviewChip(text: String, modifier: Modifier) {
    Surface(
        modifier = modifier,
        shape = neonShape(8.dp),
        color = Color.Black.copy(alpha = 0.55f),
        contentColor = Color.White
    ) {
        Text(
            text = text,
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 3.dp),
            style = MaterialTheme.typography.labelMedium,
            fontWeight = FontWeight.SemiBold,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis
        )
    }
}
