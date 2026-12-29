// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import com.sbro.emucorev.core.AppMotion
import com.sbro.emucorev.core.InterfaceScale
import android.app.Activity
import android.content.ClipData
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.Modifier
import com.sbro.emucorev.ui.common.ImmersiveMode
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.core.TvEntry
import com.sbro.emucorev.core.TvUiEnvironment
import com.sbro.emucorev.core.TvUiPolicy
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.ui.theme.EmuCoreVTheme
import com.sbro.emucorev.ui.theme.rememberAppliedThemePackage
import com.sbro.emucorev.ui.theme.style.Surface

/**
 * The TV file browser for what is not a screen of the app: a running game and the native Vita library ask for
 * files with plain intents. It takes the same intent and gives the same result as the system's picker. A link of
 * the native library is shown here too.
 */
class TvPickerActivity : ComponentActivity() {
    override fun attachBaseContext(newBase: Context) = super.attachBaseContext(InterfaceScale.wrap(newBase))

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        ImmersiveMode.apply(window)
        AppMotion.applyToDialogs(this)
        setResult(RESULT_CANCELED)
        val preferences = AppPreferences(this)
        setContent {
            CompositionLocalProvider(LocalTvUiEnvironment provides TvUiEnvironment(enabled = true)) {
                EmuCoreVTheme(themeMode = preferences.themeMode, themePackage = rememberAppliedThemePackage(preferences)) {
                    Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
                        val link = intent.dataString.takeIf { intent.action == Intent.ACTION_VIEW }
                        if (link != null) {
                            TvLinkDialog(link, onDismiss = ::finish)
                        } else {
                            TvSupport {
                                val picker = LocalTvFilePicker.current
                                LaunchedEffect(picker) { picker?.open(request(picker)) }
                            }
                        }
                    }
                }
            }
        }
    }

    private fun request(picker: TvFilePicker): TvFileRequest {
        val mode = when (intent.action) {
            Intent.ACTION_OPEN_DOCUMENT_TREE -> TvFileMode.FOLDER
            Intent.ACTION_CREATE_DOCUMENT -> TvFileMode.SAVE
            else -> if (intent.getBooleanExtra(Intent.EXTRA_ALLOW_MULTIPLE, false)) TvFileMode.FILES else TvFileMode.FILE
        }
        val types = intent.getStringArrayExtra(Intent.EXTRA_MIME_TYPES)?.toList() ?: listOfNotNull(intent.type)
        return TvFileRequest(
            mode = mode,
            mimeTypes = if (mode == TvFileMode.SAVE) emptyList() else types.filterNot { it == "*/*" },
            name = intent.getStringExtra(Intent.EXTRA_TITLE),
            onOtherApp = { onChosen ->
                val system = Intent(intent).setComponent(null)
                picker.launchInSystem(ActivityResultContracts.StartActivityForResult(), system) { result ->
                    onChosen(if (result.resultCode == RESULT_OK) uris(result.data) else emptyList())
                }
            },
            onResult = ::answer
        )
    }

    private fun uris(data: Intent?): List<Uri> {
        val clip = data?.clipData
        return if (clip != null) List(clip.itemCount) { clip.getItemAt(it).uri } else listOfNotNull(data?.data)
    }

    private fun answer(chosen: List<Uri>) {
        if (chosen.isNotEmpty()) {
            val result = Intent().setData(chosen.first()).addFlags(
                Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
            )
            if (chosen.size > 1) {
                result.clipData = ClipData.newRawUri(null, chosen.first()).apply {
                    chosen.drop(1).forEach { addItem(ClipData.Item(it)) }
                }
            }
            setResult(RESULT_OK, result)
        }
        finish()
    }

    companion object {
        private val ACTIONS = setOf(
            Intent.ACTION_OPEN_DOCUMENT, Intent.ACTION_GET_CONTENT,
            Intent.ACTION_OPEN_DOCUMENT_TREE, Intent.ACTION_CREATE_DOCUMENT
        )

        /** [intent] for the app's own browser in the TV interface, null where the system's picker is to answer. */
        fun intent(activity: Activity, intent: Intent): Intent? {
            if (intent.action !in ACTIONS || !isTv(activity)) return null
            return Intent(intent).setClass(activity, TvPickerActivity::class.java)
        }

        /** [url] for the TV interface, null where links open as always. */
        fun link(activity: Activity, url: String): Intent? =
            if (isTv(activity)) Intent(Intent.ACTION_VIEW, Uri.parse(url), activity, TvPickerActivity::class.java) else null

        fun isTv(activity: Activity): Boolean {
            val context: Context = activity.applicationContext
            return TvUiPolicy.resolve(context, AppPreferences(context).tvInterfaceMode, TvEntry.of(activity)).enabled
        }
    }
}
