// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.storage.StorageVolume
import android.provider.DocumentsContract
import android.util.Log
import android.widget.Toast
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.FolderOpen
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.res.stringResource
import androidx.core.net.toUri
import androidx.documentfile.provider.DocumentFile
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.common.AppAlertDialog
import com.sbro.emucorev.ui.theme.style.TextButton

/** Offers a file manager from the store where the TV has none; the browser itself does not need it. */
@Composable
internal fun TvFileManagerPrompt(context: Context, onDismiss: () -> Unit) {
    val storeUnavailable = stringResource(R.string.tv_storage_picker_store_unavailable)
    AppAlertDialog(
        onDismissRequest = onDismiss,
        icon = { Icon(Icons.Rounded.FolderOpen, contentDescription = null) },
        title = { Text(stringResource(R.string.tv_storage_picker_install_title)) },
        text = { Text(stringResource(R.string.tv_storage_picker_install_message)) },
        dismissButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.cancel)) } },
        confirmButton = {
            TextButton(
                onClick = {
                    onDismiss()
                    if (!TvStorageAccess.openFileManagerStorePage(context)) {
                        Toast.makeText(context, storeUnavailable, Toast.LENGTH_LONG).show()
                    }
                }
            ) { Text(stringResource(R.string.tv_storage_picker_install_confirm)) }
        }
    )
}

/** The system's folder picker, or a file manager that can stand in for it. */
internal object TvStorageAccess {
    private const val TAG = "TvStoragePicker"

    fun createCompatiblePickerIntent(
        context: Context,
        volume: StorageVolume?
    ): Intent? {
        val candidates = pickerCandidates(context, volume)

        candidates.firstOrNull { hasCompatiblePicker(context, it) }?.let { intent ->
            val resolved = intent.component
                ?: context.packageManager
                    .resolveActivity(intent, PackageManager.MATCH_DEFAULT_ONLY)
                    ?.activityInfo?.packageName
            Log.d(TAG, "Using storage picker: $resolved")
            return intent
        }

        // Some TV variants of AnExplorer implement folder selection but accidentally omit the
        // OPEN_DOCUMENT_TREE manifest filter. Reuse its exported document activity explicitly
        // only when Android has no real tree picker of its own.
        val anExplorerActivity = findAnExplorerDocumentActivity(context)
        if (anExplorerActivity != null) {
            Log.d(TAG, "Using storage picker fallback: $anExplorerActivity")
            return Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                .setComponent(anExplorerActivity)
                .withPickerFlags()
        }
        Log.w(TAG, "No compatible storage picker found on this device")
        return null
    }

    /** True when at least one app can answer a folder-picking intent on this device. */
    fun isPickerAvailable(context: Context): Boolean {
        return pickerCandidates(context, volume = null).any { hasCompatiblePicker(context, it) } ||
            findAnExplorerDocumentActivity(context) != null
    }

    /**
     * Opens the Play Store listing of the file manager recommended for TV boxes without a system
     * picker. Returns false when neither the store nor a browser can handle the link.
     */
    fun openFileManagerStorePage(context: Context): Boolean {
        val storeLinks = listOf(
            "market://details?id=$ANEXPLORER_PACKAGE",
            "https://play.google.com/store/apps/details?id=$ANEXPLORER_PACKAGE"
        )
        for (link in storeLinks) {
            val intent = Intent(Intent.ACTION_VIEW, link.toUri())
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            val resolvable = runCatching {
                intent.resolveActivity(context.packageManager) != null
            }.getOrDefault(false)
            if (!resolvable) continue
            if (runCatching { context.startActivity(intent) }.isSuccess) return true
        }
        return false
    }

    private fun pickerCandidates(context: Context, volume: StorageVolume?): List<Intent> {
        val baseIntent = volume
            ?.let { runCatching { it.createOpenDocumentTreeIntent() }.getOrNull() }
            ?: Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
        return buildList {
            // Known pickers go before the bare intent: on Android TV the framework documents stub
            // still answers OPEN_DOCUMENT_TREE, which would otherwise make the system chooser
            // appear next to the real file manager.
            knownTreePickerComponents(context).forEach { component ->
                add(Intent(baseIntent).setComponent(component))
            }
            add(baseIntent)
        }.map { intent -> intent.withPickerFlags() }
    }

    private fun Intent.withPickerFlags(): Intent = addFlags(
        Intent.FLAG_GRANT_READ_URI_PERMISSION or
            Intent.FLAG_GRANT_WRITE_URI_PERMISSION or
            Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION or
            Intent.FLAG_GRANT_PREFIX_URI_PERMISSION
    )

    @Suppress("DEPRECATION")
    private fun knownTreePickerComponents(context: Context): List<ComponentName> {
        return context.packageManager
            .queryIntentActivities(Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), 0)
            .mapNotNull { resolveInfo ->
                val activityInfo = resolveInfo.activityInfo ?: return@mapNotNull null
                val rank = KNOWN_PICKER_PACKAGES.indexOf(activityInfo.packageName)
                if (activityInfo.exported && rank >= 0) {
                    rank to ComponentName(activityInfo.packageName, activityInfo.name)
                } else {
                    null
                }
            }
            .sortedBy { (rank, _) -> rank }
            .map { (_, component) -> component }
    }

    @Suppress("DEPRECATION")
    fun hasCompatiblePicker(context: Context, intent: Intent): Boolean {
        return context.packageManager
            .queryIntentActivities(intent, PackageManager.MATCH_DEFAULT_ONLY)
            .any { resolveInfo ->
                resolveInfo.activityInfo?.packageName?.let { it != TV_FRAMEWORK_STUB_PACKAGE } == true
            }
    }

    @Suppress("DEPRECATION")
    private fun findAnExplorerDocumentActivity(context: Context): ComponentName? {
        val probeIntent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "*/*"
        }
        return context.packageManager
            .queryIntentActivities(probeIntent, PackageManager.MATCH_DEFAULT_ONLY)
            .firstNotNullOfOrNull { resolveInfo ->
                val activityInfo = resolveInfo.activityInfo ?: return@firstNotNullOfOrNull null
                if (activityInfo.packageName == ANEXPLORER_PACKAGE && activityInfo.exported) {
                    ComponentName(activityInfo.packageName, activityInfo.name)
                } else {
                    null
                }
            }
    }

    private const val TV_FRAMEWORK_STUB_PACKAGE = "com.android.tv.frameworkpackagestubs"
    private const val ANEXPLORER_PACKAGE = "dev.dworks.apps.anexplorer"
    private val KNOWN_PICKER_PACKAGES = listOf(
        "com.android.documentsui",
        "com.google.android.documentsui",
        ANEXPLORER_PACKAGE
    )
}
