// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import androidx.compose.foundation.layout.systemBars
import kotlinx.coroutines.delay
import com.sbro.emucorev.core.LocalTvUiEnvironment
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.ui.input.pointer.pointerInput

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.displayCutout
import com.sbro.emucorev.ui.theme.style.TextButton
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import android.widget.Toast
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.platform.LocalContext
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.text.appendInlineContent
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material.icons.rounded.Restore
import com.sbro.emucorev.ui.theme.style.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ProvideTextStyle
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.ui.common.AppDialog as Dialog
import androidx.compose.ui.window.DialogProperties
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.theme.neon.neonShape

/**
 * A setting's title with its help dot. The dot always sits right after the title's last word, on the same line,
 * on every screen: it no longer drifts to the far edge on some rows or floats beside a wrapped title on others.
 * Without help text this is a plain title.
 */
@Composable
fun TitleWithHelp(
    text: String,
    helpText: String?,
    modifier: Modifier = Modifier,
    style: androidx.compose.ui.text.TextStyle = androidx.compose.material3.LocalTextStyle.current,
    color: Color = Color.Unspecified,
    fontWeight: FontWeight? = null,
    maxLines: Int = Int.MAX_VALUE,
    overflow: androidx.compose.ui.text.style.TextOverflow = androidx.compose.ui.text.style.TextOverflow.Clip,
    helpTitle: String = text,
    focusRequester: FocusRequester? = null,
    returnFocusRequester: FocusRequester? = null,
    onResetToDefault: (() -> Unit)? = null,
    /** False for a row that has no default to go back to. */
    resetTip: Boolean = true,
    eyebrow: String = stringResource(R.string.settings_help_dialog_eyebrow)
) {
    if (helpText == null) {
        Text(text = text, modifier = modifier, style = style, color = color, fontWeight = fontWeight, maxLines = maxLines, overflow = overflow)
        return
    }
    val dot = if (rememberControllerConnected()) 32.dp else 18.dp
    val reset by rememberUpdatedState(onResetToDefault)
    val canReset = onResetToDefault != null
    val density = LocalDensity.current
    // A no-break space ties the dot to the last word, so it wraps together with it. Both are remembered: a
    // settings page has dozens of these, and rebuilding them on every recomposition is wasted work.
    val annotated = remember(text) {
        androidx.compose.ui.text.buildAnnotatedString {
            append(text)
            append('\u00A0')
            appendInlineContent(HELP_DOT_ID, "(?)")
        }
    }
    val inline = remember(dot, density, helpTitle, helpText, focusRequester, returnFocusRequester, canReset, resetTip, eyebrow) { mapOf(
        HELP_DOT_ID to androidx.compose.foundation.text.InlineTextContent(
            androidx.compose.ui.text.Placeholder(
                width = with(density) { (dot + 2.dp).toSp() },
                height = with(density) { dot.toSp() },
                placeholderVerticalAlign = androidx.compose.ui.text.PlaceholderVerticalAlign.TextCenter
            )
        ) {
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.CenterEnd) {
                SettingHelpButton(
                    title = helpTitle,
                    description = helpText,
                    focusRequester = focusRequester,
                    returnFocusRequester = returnFocusRequester,
                    onResetToDefault = if (canReset) ({ reset?.invoke() }) else null,
                    resetTip = resetTip,
                    eyebrow = eyebrow
                )
            }
        }
    ) }
    Text(
        text = annotated,
        modifier = modifier,
        style = style,
        color = color,
        fontWeight = fontWeight,
        maxLines = maxLines,
        overflow = overflow,
        inlineContent = inline
    )
}

private const val HELP_DOT_ID = "settingHelpDot"

@Composable
fun SettingHelpButton(
    title: String,
    description: String,
    modifier: Modifier = Modifier,
    focusRequester: FocusRequester? = null,
    returnFocusRequester: FocusRequester? = null,
    onResetToDefault: (() -> Unit)? = null,
    resetTip: Boolean = true,
    eyebrow: String = stringResource(R.string.settings_help_dialog_eyebrow)
) {
    val showDialog = rememberSaveable(title, description) { mutableStateOf(false) }
    val interactionSource = remember { MutableInteractionSource() }
    val tvUiEnabled = rememberControllerConnected()
    val focusShape = neonShape(999.dp)

    Box(
        modifier = modifier
            .then(
                if (tvUiEnabled && focusRequester != null) {
                    Modifier
                        .focusRequester(focusRequester)
                        .focusProperties {
                            returnFocusRequester?.let { left = it }
                        }
                } else {
                    Modifier
                }
            )
            .size(if (tvUiEnabled) 32.dp else 18.dp)
            .gamepadFocusableCard(
                shape = focusShape,
                interactionSource = interactionSource,
                addFocusTarget = false
            )
            .clickable(
                interactionSource = interactionSource,
                indication = null,
                onClick = { showDialog.value = true }
            ),
        contentAlignment = Alignment.Center
    ) {
        Icon(
            imageVector = Icons.Rounded.Info,
            contentDescription = stringResource(R.string.settings_help_content_description),
            tint = MaterialTheme.colorScheme.primary.copy(alpha = 0.92f),
            modifier = Modifier.size(if (tvUiEnabled) 18.dp else 14.dp)
        )
    }

    if (showDialog.value) {
        SettingsStyledDialog(
            title = title,
            eyebrow = eyebrow,
            icon = Icons.Rounded.Info,
            onDismissRequest = { showDialog.value = false },
        ) {
            Text(
                text = description,
                style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )

            // A live before/after comparison of what the option changes, for options that have one.
            com.sbro.emucorev.ui.common.helppreview.rememberHelpPreview(description)?.let { spec ->
                com.sbro.emucorev.ui.common.helppreview.HelpPreviewPanel(spec)
            }

            // With a remote there is no long press on the name to tell about: the button is right here.
            if (tvUiEnabled) {
                TvHelpActions(title, onResetToDefault) { showDialog.value = false }
                return@SettingsStyledDialog
            }
            if (resetTip) Surface(
                modifier = Modifier.fillMaxWidth(),
                shape = neonShape(18.dp),
                color = MaterialTheme.colorScheme.primaryContainer.copy(alpha = 0.26f),
                border = BorderStroke(
                    1.dp,
                    MaterialTheme.colorScheme.primary.copy(alpha = 0.22f)
                )
            ) {
                Row(
                    modifier = Modifier.padding(horizontal = 14.dp, vertical = 13.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(12.dp)
                ) {
                    Icon(
                        imageVector = Icons.Rounded.Restore,
                        contentDescription = null,
                        tint = MaterialTheme.colorScheme.primary,
                        modifier = Modifier.size(22.dp)
                    )
                    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                        Text(
                            text = stringResource(R.string.settings_help_reset_tip_title),
                            style = MaterialTheme.typography.titleSmall,
                            fontWeight = FontWeight.SemiBold,
                            color = MaterialTheme.colorScheme.onSurface
                        )
                        Text(
                            text = stringResource(R.string.settings_help_reset_tip_body),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                }
            }

            Button(
                onClick = { showDialog.value = false },
                modifier = Modifier.fillMaxWidth(),
                shape = neonShape(18.dp),
                colors = ButtonDefaults.buttonColors(
                    containerColor = MaterialTheme.colorScheme.primary,
                    contentColor = MaterialTheme.colorScheme.onPrimary
                )
            ) {
                Text(
                    text = stringResource(R.string.common_close),
                    style = MaterialTheme.typography.titleMedium,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.padding(vertical = 6.dp)
                )
            }
        }
    }
}

@Composable
private fun TvHelpActions(title: String, onResetToDefault: (() -> Unit)?, onClose: () -> Unit) {
    val context = LocalContext.current
    val resetToast = stringResource(R.string.settings_reset_toast, title)
    val closeFocus = remember { FocusRequester() }
    LaunchedEffect(Unit) { val _ = runCatching { closeFocus.requestFocus() } }
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(12.dp, Alignment.End)) {
        if (onResetToDefault != null) {
            TextButton(
                onClick = {
                    onResetToDefault()
                    Toast.makeText(context, resetToast, Toast.LENGTH_SHORT).show()
                    onClose()
                }
            ) {
                Icon(Icons.Rounded.Restore, contentDescription = null, modifier = Modifier.size(20.dp))
                Text(stringResource(R.string.tv_reset_to_default), modifier = Modifier.padding(start = 8.dp))
            }
        }
        Button(onClick = onClose, shape = neonButtonShape(), modifier = Modifier.focusRequester(closeFocus)) { Text(stringResource(R.string.common_close)) }
    }
}

@Composable
fun SettingsStyledDialog(
    title: String,
    eyebrow: String,
    icon: ImageVector,
    onDismissRequest: () -> Unit,
    edgeToEdgeContent: Boolean = false,
    content: @Composable ColumnScope.() -> Unit
) {
    StyledDialogScaffold(
        onDismissRequest = onDismissRequest,
        eyebrow = eyebrow,
        icon = {
            Icon(
                imageVector = icon,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary
            )
        },
        title = {
            Text(
                text = title,
                style = MaterialTheme.typography.headlineSmall,
                fontWeight = FontWeight.Bold,
                color = MaterialTheme.colorScheme.onSurface
            )
        },
        edgeToEdgeContent = edgeToEdgeContent,
        content = content
    )
}

/**
 * Side inset of setting rows (toggle, slider, choice rows). Screens keep the screen padding; a dialog already
 * pads its content, so inside AppAlertDialog the rows use the dialog's own padding and line up with its text.
 */
val LocalSettingItemInset = androidx.compose.runtime.staticCompositionLocalOf { com.sbro.emucorev.ui.theme.ScreenHorizontalPadding }

/**
 * Branded replacement for Material 3 [androidx.compose.material3.AlertDialog].
 *
 * Keeping the familiar slot API lets every small in-app confirmation use the same adaptive
 * layout without duplicating dialog sizing, scrolling and header styling. Android-owned file
 * and folder pickers remain system UI and intentionally do not use this component.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun AppAlertDialog(
    onDismissRequest: () -> Unit,
    confirmButton: @Composable () -> Unit,
    modifier: Modifier = Modifier,
    showEyebrow: Boolean = true,
    showIconContainer: Boolean = true,
    iconContainerColor: Color? = null,
    dismissButton: (@Composable () -> Unit)? = null,
    icon: (@Composable () -> Unit)? = null,
    title: (@Composable () -> Unit)? = null,
    text: (@Composable () -> Unit)? = null,
    shape: Shape = neonShape(30.dp),
    containerColor: Color = MaterialTheme.colorScheme.surface,
    properties: DialogProperties = DialogProperties(
        usePlatformDefaultWidth = false,
        decorFitsSystemWindows = false
    ),
    compact: Boolean = false
) {
    StyledDialogScaffold(
        onDismissRequest = onDismissRequest,
        modifier = modifier,
        eyebrow = stringResource(R.string.app_name_emucorev),
        showEyebrow = showEyebrow,
        showIconContainer = showIconContainer,
        iconContainerColor = iconContainerColor,
        icon = icon ?: {
            Icon(
                imageVector = Icons.Rounded.Info,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary
            )
        },
        title = title ?: {
            Text(text = stringResource(R.string.app_name_emucorev))
        },
        shape = shape,
        containerColor = containerColor,
        properties = properties,
        compact = compact
    ) {
        if (text != null) {
            CompositionLocalProvider(
                androidx.compose.material3.LocalContentColor provides MaterialTheme.colorScheme.onSurfaceVariant,
                LocalSettingItemInset provides 0.dp
            ) {
                ProvideTextStyle(MaterialTheme.typography.bodyLarge) {
                    text()
                }
            }
        }

        // Wraps instead of squeezing: long localized labels used to break mid-word on phones.
        FlowRow(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.End),
            verticalArrangement = Arrangement.spacedBy(4.dp),
            itemVerticalAlignment = Alignment.CenterVertically
        ) {
            dismissButton?.invoke()
            confirmButton()
        }
    }
}

/**
 * Confirmation for an action that destroys or resets user data: error-tinted icon tile, and the
 * confirm action as a filled error button so it never reads like a plain link next to "Cancel".
 */
@Composable
fun DestructiveConfirmDialog(
    title: String,
    message: String,
    confirmLabel: String,
    onConfirm: () -> Unit,
    onDismissRequest: () -> Unit,
    icon: ImageVector = Icons.Rounded.Restore
) {
    val scheme = MaterialTheme.colorScheme
    AppAlertDialog(
        onDismissRequest = onDismissRequest,
        iconContainerColor = scheme.errorContainer,
        icon = { Icon(icon, contentDescription = null, tint = scheme.onErrorContainer) },
        title = { Text(title) },
        text = { Text(message) },
        dismissButton = {
            TextButton(onClick = onDismissRequest) { Text(stringResource(R.string.cancel)) }
        },
        confirmButton = {
            Button(
                onClick = onConfirm,
                shape = neonButtonShape(),
                colors = ButtonDefaults.buttonColors(containerColor = scheme.error, contentColor = scheme.onError)
            ) { Text(confirmLabel) }
        },
        compact = true
    )
}

/** Compact adaptive variant for short confirmations, with the same branded dialog styling. */
@Composable
fun CompactAppAlertDialog(
    onDismissRequest: () -> Unit,
    confirmButton: @Composable () -> Unit,
    modifier: Modifier = Modifier,
    dismissButton: (@Composable () -> Unit)? = null,
    icon: (@Composable () -> Unit)? = null,
    title: (@Composable () -> Unit)? = null,
    text: (@Composable () -> Unit)? = null,
    shape: Shape = neonShape(30.dp),
    containerColor: Color = MaterialTheme.colorScheme.surface,
    properties: DialogProperties = DialogProperties(
        usePlatformDefaultWidth = false,
        decorFitsSystemWindows = false
    )
) {
    AppAlertDialog(
        onDismissRequest = onDismissRequest,
        confirmButton = confirmButton,
        modifier = modifier,
        dismissButton = dismissButton,
        icon = icon,
        title = title,
        text = text,
        shape = shape,
        containerColor = containerColor,
        properties = properties,
        compact = true
    )
}

private const val HEADING_BACK_MS = 250L

@Composable
private fun StyledDialogScaffold(
    onDismissRequest: () -> Unit,
    eyebrow: String,
    icon: @Composable () -> Unit,
    title: @Composable () -> Unit,
    modifier: Modifier = Modifier,
    showEyebrow: Boolean = true,
    showIconContainer: Boolean = true,
    iconContainerColor: Color? = null,
    shape: Shape = neonShape(30.dp),
    containerColor: Color = MaterialTheme.colorScheme.surface,
    properties: DialogProperties = DialogProperties(
        usePlatformDefaultWidth = false,
        decorFitsSystemWindows = false
    ),
    compact: Boolean = false,
    edgeToEdgeContent: Boolean = false,
    content: @Composable ColumnScope.() -> Unit
) {
    val containerSize = LocalWindowInfo.current.containerSize
    val density = LocalDensity.current
    val windowWidth = with(density) { containerSize.width.toDp() }
    val windowHeight = with(density) { containerSize.height.toDp() }
    val isLandscape = windowWidth > windowHeight
    val maxDialogHeight = if (isLandscape) {
        (windowHeight - 40.dp).coerceAtLeast(250.dp)
    } else {
        (windowHeight - 64.dp).coerceAtLeast(540.dp)
    }
    val dialogWidthFraction = when {
        compact && isLandscape -> 0.78f
        compact -> 0.90f
        isLandscape -> 0.98f
        else -> 0.94f
    }
    val tvUiEnabled = LocalTvUiEnvironment.current.enabled
    val dialogMaxWidth = when {
        // Read from the sofa, a dialog is a card in the middle, not a banner across the screen.
        tvUiEnabled -> if (compact) 560.dp else 720.dp
        compact && isLandscape -> 600.dp
        compact -> 520.dp
        // Phones in landscape are short, so dialogs go wide to avoid scrolling. Tablets have the
        // height to spare: a 1600dp-wide confirmation there reads as a full-screen banner.
        isLandscape && windowHeight >= 600.dp -> 840.dp
        isLandscape -> 1600.dp
        else -> 720.dp
    }
    val contentHorizontalPadding = when {
        compact && isLandscape -> 18.dp
        compact -> 20.dp
        isLandscape -> 20.dp
        else -> 22.dp
    }
    val contentTopPadding = when {
        compact && isLandscape -> 14.dp
        compact -> 18.dp
        isLandscape -> 18.dp
        else -> 22.dp
    }
    val contentBottomPadding = when {
        compact && isLandscape -> 16.dp
        compact -> 20.dp
        isLandscape -> 24.dp
        else -> 28.dp
    }
    val contentSpacing = when {
        compact && isLandscape -> 10.dp
        compact -> 14.dp
        isLandscape -> 14.dp
        else -> 18.dp
    }
    val iconTileSize = when {
        compact && isLandscape -> 48.dp
        compact -> 52.dp
        isLandscape -> 52.dp
        else -> 58.dp
    }
    val iconSize = when {
        compact && isLandscape -> 26.dp
        compact -> 28.dp
        isLandscape -> 28.dp
        else -> 30.dp
    }

    Dialog(
        onDismissRequest = onDismissRequest,
        properties = properties
    ) {
        BoxWithConstraints(
            modifier = Modifier
                .fillMaxSize()
                // The box fills the dialog window, so the platform never sees a tap "outside" the
                // dialog: dismiss on a tap beside the card here (the card itself swallows its taps).
                .pointerInput(properties.dismissOnClickOutside) {
                    if (properties.dismissOnClickOutside) detectTapGestures { onDismissRequest() }
                }
                // Only the dialog card keeps clear of the camera cutout (in landscape it sits on a side
                // edge and covered the text field); screens behind stay edge-to-edge.
                .dialogCutoutPadding()
                .padding(
                    start = if (isLandscape) 10.dp else 14.dp,
                    top = if (isLandscape) 10.dp else 14.dp,
                    end = if (isLandscape) 10.dp else 14.dp,
                    bottom = if (isLandscape) 4.dp else 8.dp
                ),
            contentAlignment = Alignment.Center
        ) {
            Surface(
                // fillMaxWidth() fixes the width, so a widthIn(max) after it never applied and every
                // dialog stretched to the window fraction. Resolve min(fraction of window, max) instead.
                // The cap is taken from the space left after the cutout and the margins, not the whole
                // window: in landscape the cutout inset would otherwise push the card off-centre.
                modifier = modifier
                    .width(minOf(maxWidth * dialogWidthFraction, dialogMaxWidth))
                    .pointerInput(Unit) { detectTapGestures { } },
                shape = shape,
                color = containerColor
            ) {
                val scroll = rememberScrollState()
                if (tvUiEnabled) {
                    // The first focus may push the heading a little out of view though everything has room.
                    LaunchedEffect(Unit) {
                        delay(HEADING_BACK_MS)
                        if (scroll.value in 1..(scroll.viewportSize * 0.14f).toInt()) scroll.animateScrollTo(0)
                    }
                }
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(max = maxDialogHeight)
                        .tvDialogContent()
                        .fadingVerticalScroll(scroll)
                        .padding(
                            start = if (edgeToEdgeContent) 0.dp else contentHorizontalPadding,
                            top = contentTopPadding,
                            end = if (edgeToEdgeContent) 0.dp else contentHorizontalPadding,
                            bottom = contentBottomPadding
                        ),
                    verticalArrangement = Arrangement.spacedBy(contentSpacing)
                ) {
                    // On a TV the heading starts on the same line as the text under it.
                    val headerPadding = if (tvUiEnabled && !edgeToEdgeContent) 0.dp else contentHorizontalPadding
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = headerPadding),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        if (showIconContainer) {
                            Surface(
                                modifier = Modifier.size(iconTileSize),
                                shape = neonShape(18.dp),
                                color = iconContainerColor ?: MaterialTheme.colorScheme.primaryContainer.copy(alpha = 0.78f)
                            ) {
                                Box(contentAlignment = Alignment.Center) {
                                    Box(
                                        modifier = Modifier.size(iconSize),
                                        contentAlignment = Alignment.Center
                                    ) {
                                        icon()
                                    }
                                }
                            }
                        } else {
                            Box(
                                modifier = Modifier.size(iconTileSize),
                                contentAlignment = Alignment.Center
                            ) {
                                icon()
                            }
                        }
                        Spacer(modifier = Modifier.width(14.dp))
                        Column(
                            modifier = Modifier.weight(1f),
                            verticalArrangement = Arrangement.spacedBy(2.dp)
                        ) {
                            if (showEyebrow) {
                                Text(
                                    text = eyebrow,
                                    style = MaterialTheme.typography.titleSmall,
                                    fontWeight = FontWeight.SemiBold,
                                    color = MaterialTheme.colorScheme.primary
                                )
                            }
                            CompositionLocalProvider(
                                androidx.compose.material3.LocalContentColor provides MaterialTheme.colorScheme.onSurface
                            ) {
                                ProvideTextStyle(
                                    MaterialTheme.typography.headlineSmall.copy(fontWeight = FontWeight.Bold)
                                ) {
                                    title()
                                }
                            }
                        }
                    }

                    HorizontalDivider(
                        modifier = Modifier.padding(horizontal = headerPadding),
                        color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.72f)
                    )
                    content()
                }
            }
        }
    }
}

/**
 * Keeps a dialog card clear of a side camera cutout. Dialog windows drawn edge-to-edge
 * (decorFitsSystemWindows = false) otherwise let the card slide under the camera in landscape;
 * screens behind stay edge-to-edge. Both sides get the larger cutout inset, so the card stays
 * centred on screen instead of being pushed towards the edge opposite the camera.
 *
 * Above and below, the card also keeps clear of a camera and of the bars that are shown, with a
 * hundredth of the screen's height to spare on each side.
 */
@Composable
fun Modifier.dialogCutoutPadding(): Modifier {
    val cutout = androidx.compose.foundation.layout.WindowInsets.displayCutout
    val density = androidx.compose.ui.platform.LocalDensity.current
    val direction = androidx.compose.ui.platform.LocalLayoutDirection.current
    val side = with(density) {
        maxOf(cutout.getLeft(density, direction), cutout.getRight(density, direction)).toDp()
    }
    if (com.sbro.emucorev.core.LocalTvUiEnvironment.current.enabled) return this.padding(horizontal = side)
    val bars = androidx.compose.foundation.layout.WindowInsets.systemBars
    val spare = androidx.compose.ui.platform.LocalWindowInfo.current.containerSize.height / 100
    return with(density) {
        this@dialogCutoutPadding.padding(
            start = side,
            top = (maxOf(cutout.getTop(density), bars.getTop(density)) + spare).toDp(),
            end = side,
            bottom = (maxOf(cutout.getBottom(density), bars.getBottom(density)) + spare).toDp()
        )
    }
}
