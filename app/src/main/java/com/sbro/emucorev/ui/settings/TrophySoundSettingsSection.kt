// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import com.sbro.emucorev.ui.common.TitleWithHelp
import com.sbro.emucorev.ui.common.tvFocusGroup
import com.sbro.emucorev.data.store.StoreSoundPacks
import com.sbro.emucorev.data.store.StoreKind
import androidx.compose.ui.platform.LocalContext
import androidx.compose.runtime.produceState
import androidx.compose.runtime.getValue
import com.sbro.emucorev.ui.common.fadingHorizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import com.sbro.emucorev.ui.theme.style.Button
import com.sbro.emucorev.ui.theme.style.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import com.sbro.emucorev.ui.theme.style.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.data.TrophySoundMode
import com.sbro.emucorev.data.TrophySoundSettings
import com.sbro.emucorev.ui.common.horizontalBleed
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import com.sbro.emucorev.ui.theme.neon.neonChipShape

@Composable
internal fun TrophySoundSettingsSection(
    settings: TrophySoundSettings,
    selectionError: Boolean,
    onModeSelected: (TrophySoundMode) -> Unit,
    onChooseAudio: () -> Unit,
    onPreview: () -> Unit,
    onHubSoundApplied: () -> Unit = {},
    modifier: Modifier = Modifier
) {
    Column(
        // Row inset of the other Audio rows, so the title and chips line up with them.
        modifier = modifier.fillMaxWidth().padding(horizontal = SettingsRowHorizontalPadding, vertical = 8.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        TitleWithHelp(stringResource(R.string.settings_trophy_sound_title), stringResource(R.string.settings_trophy_sound_description), resetTip = false, style = MaterialTheme.typography.titleSmall)
        Text(stringResource(R.string.settings_trophy_sound_description), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        // Sounds from the Hub, used through the slot of the user's own sound: that chip is not selected then.
        val context = LocalContext.current
        val hubSounds = rememberHubChoices(StoreKind.SOUNDS) { app, id -> StoreSoundPacks.file(app, id, "achievement") }
        val customPath = settings.customUri?.takeIf { settings.mode == TrophySoundMode.CUSTOM && it.scheme == "file" }?.path
        val appliedHubId by produceState<String?>(null, hubSounds, customPath, settings.customName) {
            value = StoreSoundPacks.appliedAchievementId(context, customPath)
        }
        val chooseHubSound = rememberHubChooser(onApplied = onHubSoundApplied)
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .horizontalBleed(SettingsRowHorizontalPadding + 14.dp)
                .tvFocusGroup().fadingHorizontalScroll(rememberScrollState())
                .padding(horizontal = SettingsRowHorizontalPadding + 14.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            hubSounds.orEmpty().forEach { sound ->
                HubChoiceChip(sound, selected = sound.id == appliedHubId) { chooseHubSound(sound) }
            }
            FilterChip(
                colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                selected = settings.mode == TrophySoundMode.SYSTEM,
                onClick = { onModeSelected(TrophySoundMode.SYSTEM) },
                shape = neonChipShape(),
                label = { Text(stringResource(R.string.settings_trophy_sound_system)) }
            )
            FilterChip(
                colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                selected = settings.mode == TrophySoundMode.OFF,
                onClick = { onModeSelected(TrophySoundMode.OFF) },
                shape = neonChipShape(),
                label = { Text(stringResource(R.string.settings_trophy_sound_off)) }
            )
            FilterChip(
                colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                selected = settings.mode == TrophySoundMode.CUSTOM && appliedHubId == null,
                onClick = {
                    if (settings.customUri == null) onChooseAudio()
                    else onModeSelected(TrophySoundMode.CUSTOM)
                },
                shape = neonChipShape(),
                label = { Text(stringResource(R.string.settings_trophy_sound_custom)) }
            )
        }
        settings.customName?.let { name ->
            Text(
                text = stringResource(R.string.settings_trophy_sound_selected, name),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
        if (settings.customUnavailable) {
            Text(stringResource(R.string.settings_trophy_sound_unavailable), color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
        }
        if (selectionError) {
            Text(stringResource(R.string.settings_trophy_sound_pick_error), color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
        }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Button(onClick = onChooseAudio, shape = neonButtonShape()) {
                Text(stringResource(R.string.settings_trophy_sound_choose))
            }
            TextButton(onClick = onPreview) {
                Text(stringResource(R.string.settings_trophy_sound_preview))
            }
        }
    }
}
