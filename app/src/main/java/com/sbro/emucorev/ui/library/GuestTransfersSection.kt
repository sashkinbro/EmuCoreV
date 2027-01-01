// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

package com.sbro.emucorev.ui.library

import android.text.format.DateUtils
import android.text.format.Formatter
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.Download
import androidx.compose.material.icons.rounded.ErrorOutline
import androidx.compose.material.icons.rounded.Inventory2
import androidx.compose.material.icons.rounded.Pause
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material3.Icon
import com.sbro.emucorev.ui.theme.style.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.State
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.layout.ContentScale
import coil3.compose.AsyncImage
import java.io.File
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import com.sbro.emucorev.R
import com.sbro.emucorev.core.downloads.GuestDownloads
import com.sbro.emucorev.core.downloads.GuestTransfer
import com.sbro.emucorev.core.downloads.GuestTransferPhase
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.LinearProgressIndicator
import com.sbro.emucorev.ui.theme.style.Surface
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

private const val GUEST_TRANSFER_POLL_MS = 500L

/**
 * Guest (PS Vita app) transfers, polled every 500 ms while the screen is started.
 * [onInstalled] runs when a transfer reaches INSTALLED while the screen watches it.
 */
@Composable
fun rememberGuestTransfers(onInstalled: () -> Unit): State<List<GuestTransfer>> {
    val context = LocalContext.current.applicationContext
    val lifecycleOwner = LocalLifecycleOwner.current
    val transfers = remember { mutableStateOf(emptyList<GuestTransfer>()) }
    LaunchedEffect(lifecycleOwner, context) {
        lifecycleOwner.repeatOnLifecycle(Lifecycle.State.STARTED) {
            var installedKeys: Set<String>? = null
            while (true) {
                val next = withContext(Dispatchers.IO) { GuestDownloads.snapshot(context) }
                val installed = next.filter { it.phase == GuestTransferPhase.INSTALLED }.map { it.key }.toSet()
                val previous = installedKeys
                if (previous != null && !previous.containsAll(installed)) onInstalled()
                installedKeys = installed
                if (next != transfers.value) transfers.value = next
                delay(GUEST_TRANSFER_POLL_MS)
            }
        }
    }
    return transfers
}

@Composable
fun GuestTransfersSection(
    transfers: List<GuestTransfer>,
    onCancel: (String) -> Unit,
    onRetry: (String) -> Unit,
    onDismiss: (String) -> Unit,
    modifier: Modifier = Modifier
) {
    Column(modifier = modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text(
            text = stringResource(R.string.guest_transfers_title),
            style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.SemiBold),
            color = MaterialTheme.colorScheme.onSurface,
            modifier = Modifier.padding(vertical = 4.dp)
        )
        transfers.forEach { transfer ->
            GuestTransferCard(transfer = transfer, onCancel = onCancel, onRetry = onRetry, onDismiss = onDismiss)
        }
    }
}

@Composable
private fun GuestTransferCard(
    transfer: GuestTransfer,
    onCancel: (String) -> Unit,
    onRetry: (String) -> Unit,
    onDismiss: (String) -> Unit
) {
    val context = LocalContext.current
    val phase = transfer.phase
    val active = phase == GuestTransferPhase.QUEUED || phase == GuestTransferPhase.DOWNLOADING ||
        phase == GuestTransferPhase.PAUSED
    val failed = phase == GuestTransferPhase.DOWNLOAD_FAILED || phase == GuestTransferPhase.INSTALL_FAILED
    val name = transfer.title.ifBlank { transfer.titleId }.ifBlank { transfer.contentId }
        .ifBlank { stringResource(R.string.guest_transfer_untitled) }
    val (icon: ImageVector, phaseText: Int) = when (phase) {
        GuestTransferPhase.QUEUED -> Icons.Rounded.Download to R.string.guest_transfer_phase_queued
        GuestTransferPhase.DOWNLOADING -> Icons.Rounded.Download to R.string.guest_transfer_phase_downloading
        GuestTransferPhase.PAUSED -> Icons.Rounded.Pause to R.string.guest_transfer_phase_paused
        GuestTransferPhase.DOWNLOAD_FAILED -> Icons.Rounded.ErrorOutline to R.string.guest_transfer_phase_download_failed
        GuestTransferPhase.DOWNLOADED -> Icons.Rounded.CheckCircle to R.string.guest_transfer_phase_downloaded
        GuestTransferPhase.INSTALLING -> Icons.Rounded.Inventory2 to R.string.guest_transfer_phase_installing
        GuestTransferPhase.INSTALLED -> Icons.Rounded.CheckCircle to R.string.guest_transfer_phase_installed
        GuestTransferPhase.INSTALL_FAILED -> Icons.Rounded.ErrorOutline to R.string.guest_transfer_phase_install_failed
    }
    val progress: Float? = when {
        phase == GuestTransferPhase.INSTALLING -> transfer.installPercent.coerceIn(0, 100) / 100f
        phase == GuestTransferPhase.INSTALLED -> 1f
        active && transfer.bytesTotal > 0 -> (transfer.bytesDone.toFloat() / transfer.bytesTotal).coerceIn(0f, 1f)
        else -> null
    }
    val detail: String? = when {
        phase == GuestTransferPhase.INSTALLING ->
            stringResource(R.string.install_dialog_percent, transfer.installPercent.coerceIn(0, 100))
        transfer.bytesTotal > 0 && phase != GuestTransferPhase.INSTALLED -> listOfNotNull(
            stringResource(
                R.string.guest_transfer_bytes,
                Formatter.formatFileSize(context, transfer.bytesDone.coerceAtLeast(0L)),
                Formatter.formatFileSize(context, transfer.bytesTotal)
            ),
            if (phase == GuestTransferPhase.DOWNLOADING && transfer.bytesPerSecond > 0)
                stringResource(R.string.guest_transfer_speed, Formatter.formatFileSize(context, transfer.bytesPerSecond))
            else null,
            if (phase == GuestTransferPhase.DOWNLOADING && transfer.etaSeconds >= 0)
                stringResource(R.string.guest_transfer_time_left, DateUtils.formatElapsedTime(transfer.etaSeconds))
            else null,
        ).joinToString(" \u00B7 ")
        transfer.bytesDone > 0 && active -> Formatter.formatFileSize(context, transfer.bytesDone)
        else -> null
    }
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = neonShape(22.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.38f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.42f))
    ) {
        Row(
            modifier = Modifier.padding(start = 16.dp, top = 12.dp, bottom = 12.dp, end = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            if (transfer.iconPath.isNotBlank()) {
                // the title's own icon; the phase shows in the text and the progress bar
                AsyncImage(
                    model = File(transfer.iconPath),
                    contentDescription = null,
                    contentScale = ContentScale.Crop,
                    modifier = Modifier
                        .size(48.dp)
                        .clip(neonShape(12.dp))
                )
            } else {
                Icon(
                    imageVector = icon,
                    contentDescription = null,
                    tint = if (failed) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(24.dp)
                )
            }
            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(
                    text = name,
                    style = MaterialTheme.typography.titleSmall.copy(fontWeight = FontWeight.SemiBold),
                    color = MaterialTheme.colorScheme.onSurface,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Text(
                    text = when {
                        transfer.unsupported -> stringResource(R.string.guest_transfer_unsupported)
                        transfer.storageNeeded > 0L ->
                            stringResource(R.string.install_dialog_firmware_no_space, (transfer.storageNeeded + 999_999L) / 1_000_000L)
                        else -> stringResource(phaseText)
                    },
                    style = MaterialTheme.typography.bodySmall,
                    color = if (failed || transfer.storageNeeded > 0L) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = if (transfer.storageNeeded > 0L) 3 else 1,
                    overflow = TextOverflow.Ellipsis
                )
                if (progress != null) {
                    LinearProgressIndicator(
                        progress = { progress },
                        modifier = Modifier
                            .fillMaxWidth()
                            .height(8.dp)
                            .clip(CircleShape),
                        trackColor = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.82f)
                    )
                } else if (active) {
                    LinearProgressIndicator(
                        modifier = Modifier
                            .fillMaxWidth()
                            .height(8.dp)
                            .clip(CircleShape),
                        trackColor = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.82f)
                    )
                }
                if (detail != null) {
                    Text(
                        text = detail,
                        style = MaterialTheme.typography.labelMedium.copy(fontWeight = FontWeight.SemiBold),
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1
                    )
                }
            }
            if (transfer.retryable) {
                IconButton(onClick = { onRetry(transfer.key) }) {
                    Icon(Icons.Rounded.Refresh, contentDescription = stringResource(R.string.guest_transfer_retry_install))
                }
            }
            when {
                active -> IconButton(onClick = { onCancel(transfer.key) }) {
                    Icon(Icons.Rounded.Close, contentDescription = stringResource(R.string.guest_transfer_cancel))
                }
                phase != GuestTransferPhase.INSTALLING -> IconButton(onClick = { onDismiss(transfer.key) }) {
                    Icon(Icons.Rounded.Close, contentDescription = stringResource(R.string.guest_transfer_dismiss))
                }
            }
        }
    }
}
