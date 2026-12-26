// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import com.sbro.emucorev.core.LocalTvUiEnvironment
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.focusGroup
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.material3.Text
import com.sbro.emucorev.ui.theme.style.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.platform.LocalInputModeManager
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.common.controllerFocus
import com.sbro.emucorev.ui.theme.neon.neonShape

/**
 * Confirmation dialog drawn inside the overlay composition instead of a separate Dialog window.
 * Separate windows over the immersive SurfaceView activity are unreliable on some OEM builds
 * (black screen / invisible dialog), so in-game confirmations use this scrim + card instead.
 * The confirm button takes initial focus so a controller can confirm; BACK is handled by the
 * overlay back handler (which must dismiss the owning state).
 * It is drawn like the app's branded dialogs (icon tile, app name, divider) so in-game
 * confirmations match the rest of the app.
 */
@Composable
fun OverlayConfirmDialog(
    title: String,
    body: String,
    confirmText: String,
    dismissText: String,
    onConfirm: () -> Unit,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier,
    icon: ImageVector? = null,
    destructive: Boolean = false,
    confirmTestTag: String? = null
) {
    val confirmFocus = remember { FocusRequester() }
    // On a TV the buttons draw a frame themselves.
    val buttonFocus = if (LocalTvUiEnvironment.current.enabled) Modifier else Modifier.controllerFocus(neonShape(16.dp))
    // again when a pad takes over from the finger: nothing can hold the focus in touch mode
    val inputMode = LocalInputModeManager.current.inputMode
    LaunchedEffect(inputMode) { val _ = runCatching { confirmFocus.requestFocus() } }
    val shape = neonShape(30.dp)
    val accent = if (destructive) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.primary
    Box(
        modifier = modifier
            .fillMaxSize()
            // the menu lies behind in the same window: the D-pad must not walk out of the question
            .focusProperties { onExit = { cancelFocusChange() } }
            .focusGroup()
            .background(Color.Black.copy(alpha = 0.6f))
            .focusProperties { canFocus = false }
            .clickable(
                interactionSource = remember { MutableInteractionSource() },
                indication = null,
                onClick = onDismiss
            ),
        contentAlignment = Alignment.Center
    ) {
        Surface(
            modifier = Modifier
                .padding(24.dp)
                .widthIn(max = 520.dp)
                .focusProperties { canFocus = false }
                .clickable(
                    interactionSource = remember { MutableInteractionSource() },
                    indication = null,
                    onClick = {}
                ),
            shape = shape,
            color = MaterialTheme.colorScheme.surface,
            contentColor = MaterialTheme.colorScheme.onSurface,
            tonalElevation = 0.dp
        ) {
            Column(
                modifier = Modifier
                    .verticalScroll(rememberScrollState())
                    .padding(horizontal = 20.dp, vertical = 18.dp),
                verticalArrangement = Arrangement.spacedBy(14.dp)
            ) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    if (icon != null) {
                        Surface(
                            modifier = Modifier.size(52.dp),
                            shape = neonShape(18.dp),
                            color = if (destructive) {
                                MaterialTheme.colorScheme.errorContainer.copy(alpha = 0.78f)
                            } else {
                                MaterialTheme.colorScheme.primaryContainer.copy(alpha = 0.78f)
                            }
                        ) {
                            Box(contentAlignment = Alignment.Center) {
                                Icon(icon, contentDescription = null, tint = accent, modifier = Modifier.size(28.dp))
                            }
                        }
                        Spacer(modifier = Modifier.width(14.dp))
                    }
                    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                        Text(
                            text = stringResource(R.string.app_name_emucorev),
                            style = MaterialTheme.typography.titleSmall,
                            fontWeight = FontWeight.SemiBold,
                            color = MaterialTheme.colorScheme.primary
                        )
                        Text(
                            text = title,
                            style = MaterialTheme.typography.headlineSmall.copy(fontWeight = FontWeight.Bold)
                        )
                    }
                }
                HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.72f))
                Text(
                    text = body,
                    style = MaterialTheme.typography.bodyLarge,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                Row(
                    modifier = Modifier.align(Alignment.End),
                    horizontalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    // an empty dismissText leaves a single-button (acknowledge) dialog
                    if (dismissText.isNotEmpty()) TextButton(
                        onClick = onDismiss,
                        modifier = buttonFocus
                    ) { Text(text = dismissText) }
                    TextButton(
                        onClick = onConfirm,
                        modifier = Modifier
                            .then(if (confirmTestTag != null) Modifier.testTag(confirmTestTag) else Modifier)
                            .focusRequester(confirmFocus)
                            .then(buttonFocus)
                    ) { Text(text = confirmText, color = accent) }
                }
            }
        }
    }
}
