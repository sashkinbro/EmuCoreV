// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.CloudDownload
import androidx.compose.material.icons.rounded.FolderOpen
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material.icons.rounded.Memory
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.SystemUpdateAlt
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.core.EmulatorStorage
import com.sbro.emucorev.core.FirmwareInstallState
import com.sbro.emucorev.core.FirmwareKind
import com.sbro.emucorev.ui.common.SectionCard
import com.sbro.emucorev.ui.common.SettingsStyledDialog
import com.sbro.emucorev.ui.common.TitleWithHelp
import com.sbro.emucorev.ui.onboarding.FirmwareDownloadStatus
import com.sbro.emucorev.ui.onboarding.FirmwareDownloadViewModel
import com.sbro.emucorev.ui.onboarding.firmwareDownloadStatusText
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import com.sbro.emucorev.ui.theme.style.Button
import com.sbro.emucorev.ui.theme.style.LinearProgressIndicator
import com.sbro.emucorev.ui.theme.style.OutlinedButton
import com.sbro.emucorev.ui.theme.style.TextButton

/** What the settings need to install the firmware; the navigation owns the download and the installer. */
@Immutable
class FirmwareSetup(
    val baseInstalled: Boolean,
    val fontsInstalled: Boolean,
    val downloads: FirmwareDownloadViewModel,
    val onChooseFile: () -> Unit
)

val LocalFirmwareSetup = staticCompositionLocalOf<FirmwareSetup?> { null }

/**
 * The firmware and the font package: what is installed, and both ways to install it, at any time. The first setup is
 * passed only once, and the packages can be gone after it (the app was installed again, another storage was chosen).
 */
@Composable
internal fun FirmwareSection(storagePath: String) {
    val setup = LocalFirmwareSetup.current ?: return
    val context = LocalContext.current
    val installed = remember(storagePath, setup.baseInstalled, setup.fontsInstalled) {
        val root = EmulatorStorage.vitaRoot(context)
        mapOf(
            FirmwareKind.Base to FirmwareInstallState.isFirmwareInstalled(root),
            FirmwareKind.Update to FirmwareInstallState.isFontPackageInstalled(root)
        ) to FirmwareInstallState.installedVersion(root)
    }
    SectionCard(
        title = stringResource(R.string.setup_pill_firmware),
        contentPadding = PaddingValues(SettingsSectionContentPadding)
    ) {
        FirmwareRow(
            setup = setup,
            kind = FirmwareKind.Base,
            icon = Icons.Rounded.Memory,
            title = stringResource(R.string.onboarding_firmware_title),
            help = stringResource(R.string.settings_help_firmware_base),
            installed = installed.first.getValue(FirmwareKind.Base),
            version = installed.second
        )
        FirmwareRow(
            setup = setup,
            kind = FirmwareKind.Update,
            icon = Icons.Rounded.SystemUpdateAlt,
            title = stringResource(R.string.onboarding_firmware_update_title),
            help = stringResource(R.string.settings_help_firmware_fonts),
            installed = installed.first.getValue(FirmwareKind.Update),
            version = null
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun FirmwareRow(
    setup: FirmwareSetup,
    kind: FirmwareKind,
    icon: ImageVector,
    title: String,
    help: String,
    installed: Boolean,
    version: String?
) {
    val download by setup.downloads.state.collectAsState()
    val anyDownload = download.status == FirmwareDownloadStatus.Running
    val downloading = anyDownload && download.kind == kind
    val news = firmwareDownloadStatusText(kind, download)
    var reinstall by rememberSaveable { mutableStateOf(false) }

    Column(
        modifier = Modifier.fillMaxWidth().padding(horizontal = SettingsRowHorizontalPadding, vertical = 6.dp)
            .settingsJumpAnchor(title),
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(icon, contentDescription = null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(24.dp))
            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                TitleWithHelp(
                    text = title,
                    helpText = help,
                    style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Medium),
                    color = MaterialTheme.colorScheme.onSurface,
                    resetTip = false
                )
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                    val color = if (installed) MaterialTheme.colorScheme.tertiary else MaterialTheme.colorScheme.error
                    Icon(
                        imageVector = if (installed) Icons.Rounded.CheckCircle else Icons.Rounded.Info,
                        contentDescription = null,
                        tint = color,
                        modifier = Modifier.size(16.dp)
                    )
                    Text(
                        text = when {
                            installed -> listOfNotNull(stringResource(R.string.cheat_catalog_installed), version).joinToString(" · ")
                            kind == FirmwareKind.Base -> stringResource(R.string.onboarding_status_install_firmware)
                            else -> stringResource(R.string.onboarding_status_install_firmware_update)
                        },
                        style = MaterialTheme.typography.bodyMedium,
                        color = color
                    )
                }
            }
        }
        if (downloading) {
            LinearProgressIndicator(progress = { download.progress }, modifier = Modifier.fillMaxWidth())
        }
        if (news != null) {
            Text(
                text = news,
                style = MaterialTheme.typography.bodySmall,
                color = if (downloading) MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.error
            )
        }
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp)
        ) {
            when {
                downloading -> OutlinedButton(onClick = setup.downloads::cancel, shape = neonButtonShape()) {
                    ButtonLabel(Icons.Rounded.Close, stringResource(R.string.onboarding_firmware_cancel_download))
                }
                installed -> OutlinedButton(onClick = { reinstall = true }, enabled = !anyDownload, shape = neonButtonShape()) {
                    ButtonLabel(Icons.Rounded.Refresh, stringResource(R.string.cheat_catalog_reinstall))
                }
                else -> {
                    Button(onClick = { setup.downloads.start(kind) }, enabled = !anyDownload, shape = neonButtonShape()) {
                        ButtonLabel(Icons.Rounded.CloudDownload, stringResource(R.string.onboarding_firmware_download))
                    }
                    OutlinedButton(onClick = setup.onChooseFile, shape = neonButtonShape()) {
                        ButtonLabel(Icons.Rounded.FolderOpen, stringResource(R.string.tv_files_title_file))
                    }
                }
            }
        }
    }

    if (reinstall) {
        SettingsStyledDialog(
            title = title,
            eyebrow = stringResource(R.string.cheat_catalog_reinstall),
            icon = icon,
            onDismissRequest = { reinstall = false }
        ) {
            Text(
                text = stringResource(R.string.settings_firmware_reinstall_message),
                style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            Button(
                onClick = {
                    reinstall = false
                    setup.downloads.start(kind)
                },
                modifier = Modifier.fillMaxWidth(),
                shape = neonButtonShape()
            ) {
                ButtonLabel(Icons.Rounded.CloudDownload, stringResource(R.string.onboarding_firmware_download))
            }
            OutlinedButton(
                onClick = {
                    reinstall = false
                    setup.onChooseFile()
                },
                modifier = Modifier.fillMaxWidth(),
                shape = neonButtonShape()
            ) {
                ButtonLabel(Icons.Rounded.FolderOpen, stringResource(R.string.tv_files_title_file))
            }
            TextButton(onClick = { reinstall = false }, modifier = Modifier.fillMaxWidth()) {
                Text(stringResource(R.string.common_close))
            }
        }
    }
}

@Composable
private fun ButtonLabel(icon: ImageVector, text: String) {
    Icon(icon, contentDescription = null, modifier = Modifier.size(18.dp))
    Text(text, modifier = Modifier.padding(start = 8.dp))
}
