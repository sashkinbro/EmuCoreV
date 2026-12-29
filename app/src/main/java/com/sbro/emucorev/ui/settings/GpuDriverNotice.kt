// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogProperties
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.common.AppAlertDialog
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import com.sbro.emucorev.ui.theme.style.FilledTonalButton
import java.io.File

/** Says once, on the first visit to the driver screen, when a custom driver is worth trying at all. */
@Composable
internal fun GpuDriverNotice() {
    val context = LocalContext.current
    // Not in the settings: Android brings those back from its backup, and a fresh install has to show the note again.
    val seen = File(context.noBackupFilesDir, "gpu_driver_notice_seen")
    var open by rememberSaveable { mutableStateOf(!seen.exists()) }
    if (!open) return
    fun close() {
        open = false
        val _ = runCatching { seen.createNewFile() }
    }
    AppAlertDialog(
        onDismissRequest = ::close,
        // It never comes back, so a touch beside it must not close it unread.
        properties = DialogProperties(
            usePlatformDefaultWidth = false,
            decorFitsSystemWindows = false,
            dismissOnClickOutside = false
        ),
        title = { Text(stringResource(R.string.settings_gpu_driver_notice_title)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                Text(stringResource(R.string.settings_gpu_driver_notice_first))
                Text(stringResource(R.string.settings_gpu_driver_notice_why))
                Text(stringResource(R.string.settings_gpu_driver_notice_back))
            }
        },
        confirmButton = {
            FilledTonalButton(
                shape = neonButtonShape(),
                // The blue of a chosen tab.
                colors = ButtonDefaults.filledTonalButtonColors(
                    containerColor = MaterialTheme.colorScheme.primaryContainer,
                    contentColor = MaterialTheme.colorScheme.onPrimaryContainer
                ),
                onClick = ::close
            ) {
                Text(stringResource(R.string.settings_gpu_driver_notice_button))
            }
        }
    )
}
