// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import android.content.Context
import android.content.Intent
import android.widget.Toast
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.QrCode2
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.platform.UriHandler
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.core.net.toUri
import com.sbro.emucorev.R
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.ui.common.AppAlertDialog
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.Button
import com.sbro.emucorev.ui.theme.style.TextButton

/**
 * Links in the TV interface. Few TVs have a browser, so a link shows a QR code for the phone, and opens on the
 * TV itself only where some app can do that. Outside the TV interface links open as always.
 */
@Composable
internal fun TvLinks(content: @Composable () -> Unit) {
    val usual = LocalUriHandler.current
    val tv = LocalTvUiEnvironment.current.enabled
    var link by remember { mutableStateOf<String?>(null) }
    val handler = remember(tv, usual) {
        if (!tv) usual else object : UriHandler {
            override fun openUri(uri: String) {
                link = uri
            }
        }
    }
    CompositionLocalProvider(LocalUriHandler provides handler, content = content)
    link?.let { TvLinkDialog(it, onDismiss = { link = null }) }
}

@Composable
internal fun TvLinkDialog(link: String, onDismiss: () -> Unit) {
    val context = LocalContext.current
    val view = remember(link) { viewer(context, link) }
    val failed = stringResource(R.string.projects_open_failed)
    AppAlertDialog(
        onDismissRequest = onDismiss,
        icon = { androidx.compose.material3.Icon(Icons.Rounded.QrCode2, contentDescription = null, tint = MaterialTheme.colorScheme.primary) },
        title = { Text(stringResource(R.string.tv_link_title)) },
        text = {
            Row(horizontalArrangement = Arrangement.spacedBy(24.dp), verticalAlignment = Alignment.CenterVertically) {
                QrPicture(link, 168.dp)
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    Text(stringResource(R.string.tv_link_text), style = MaterialTheme.typography.bodyLarge)
                    Text(
                        link.removePrefix("https://"),
                        style = MaterialTheme.typography.titleMedium,
                        color = MaterialTheme.colorScheme.primary,
                        maxLines = 4,
                        overflow = TextOverflow.Ellipsis
                    )
                }
            }
        },
        dismissButton = view?.let {
            {
                TextButton(onClick = {
                    if (runCatching { context.startActivity(it) }.isFailure) Toast.makeText(context, failed, Toast.LENGTH_SHORT).show()
                    onDismiss()
                }) { Text(stringResource(R.string.tv_link_open_here)) }
            }
        },
        confirmButton = { Button(onClick = onDismiss) { Text(stringResource(R.string.close)) } }
    )
}

/** A QR code on its white card; nothing where [text] is too long for one. */
@Composable
internal fun QrPicture(text: String, size: Dp) {
    val code = remember(text) { runCatching { QrCode.encode(text) }.getOrNull() } ?: return
    Box(Modifier.clip(neonShape(20.dp)).background(Color.White).padding(16.dp)) {
        Canvas(Modifier.size(size)) {
            // Whole pixels: a hairline between modules would confuse a camera.
            val module = kotlin.math.floor(this.size.width / code.size)
            val start = kotlin.math.floor((this.size.width - module * code.size) / 2)
            code.forEachIndexed { y, row ->
                row.forEachIndexed { x, dark ->
                    if (dark) drawRect(Color.Black, Offset(start + x * module, start + y * module), Size(module, module))
                }
            }
        }
    }
}

/** What opens [link] on this TV, or null: Android TV answers for a missing browser with a stub that only says so. */
private fun viewer(context: Context, link: String): Intent? {
    val intent = Intent(Intent.ACTION_VIEW, link.toUri()).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
    val app = runCatching { intent.resolveActivity(context.packageManager) }.getOrNull()?.packageName ?: return null
    return intent.takeUnless { app.endsWith("frameworkpackagestubs") }
}
