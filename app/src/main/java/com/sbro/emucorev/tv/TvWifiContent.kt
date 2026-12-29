// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import com.sbro.emucorev.ui.common.premiumFilterChipColors
import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.text.TextUtils
import android.text.format.Formatter
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.Downloading
import androidx.compose.material.icons.rounded.WifiOff
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.Button
import com.sbro.emucorev.ui.theme.style.FilterChip
import java.io.File
import java.io.IOException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.awaitCancellation
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import com.sbro.emucorev.ui.theme.style.LinearProgressIndicator

private class Transfer(val name: String, val received: Long, val total: Long)

private sealed interface Connection {
    data object Looking : Connection
    data object None : Connection
    data object Stopped : Connection
    class Ready(val link: String, val host: String, val pin: String) : Connection
}

/** Receiving files from a phone or a computer. The receiver runs only while this is on the screen. */
@Composable
internal fun TvWifiContent(drives: List<TvFileSource>, request: TvFileRequest, onChosen: (List<Uri>) -> Unit) {
    val context = LocalContext.current
    var drive by remember(drives) { mutableStateOf(drives.maxByOrNull { it.root.usableSpace }) }
    var purpose by remember { mutableStateOf(if (request.mode == TvFileMode.MANAGE) TvFilePurpose.GAMES else request.purpose) }
    val folder = remember(drive, purpose) { drive?.let { File(it.root, purpose.folder) } }
    var connection by remember { mutableStateOf<Connection>(Connection.Looking) }
    var transfers by remember { mutableStateOf(emptyMap<String, Transfer>()) }
    var received by remember { mutableStateOf(emptyList<File>()) }
    var starts by remember { mutableIntStateOf(0) }
    val main = remember { android.os.Handler(android.os.Looper.getMainLooper()) }
    val view = LocalView.current

    // A big game takes many minutes, and nobody touches the remote meanwhile.
    DisposableEffect(view) {
        view.keepScreenOn = true
        onDispose { view.keepScreenOn = false }
    }
    LocalNetworkPermission()

    LaunchedEffect(folder, starts) {
        if (folder == null) return@LaunchedEffect
        connection = Connection.Looking
        val address = withContext(Dispatchers.IO) {
            var found = TvFileSources.localAddress(context)
            while (found == null) {
                connection = Connection.None
                delay(2_000)
                found = TvFileSources.localAddress(context)
            }
            found
        }
        val server = TvTransferServer(
            address, TvTransferStore(folder), folder, page = { transferPage(context) },
            listener = object : TvTransferServer.Listener {
                private var shown = 0L
                override fun onProgress(name: String, received: Long, total: Long) {
                    val now = android.os.SystemClock.uptimeMillis()
                    if (received < total && now - shown < 200) return
                    shown = now
                    main.post { transfers = transfers + (name to Transfer(name, received, total)) }
                }

                override fun onReceived(file: File) {
                    main.post {
                        transfers = transfers - file.name
                        // A numbered copy finishes under another name than it started with.
                        transfers = transfers.filterValues { it.received < it.total }
                        received = listOf(file) + received
                    }
                }

                override fun onStopped() {
                    main.post { connection = Connection.Stopped }
                }
            }
        )
        try {
            withContext(Dispatchers.IO) { server.start() }
            connection = Connection.Ready(server.link, server.host, server.pin)
            awaitCancellation()
        } catch (_: IOException) {
            connection = Connection.None
        } finally {
            withContext(NonCancellable + Dispatchers.IO) { server.stop() }
        }
    }

    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(18.dp)) {
        when (val now = connection) {
            Connection.Looking -> Unit
            Connection.None -> TvMessage(Icons.Rounded.WifiOff, stringResource(R.string.tv_files_wifi_none_title), stringResource(R.string.tv_files_wifi_none))
            Connection.Stopped -> TvMessage(Icons.Rounded.WifiOff, stringResource(R.string.tv_files_wifi_stopped), "") {
                Button(onClick = { starts++ }) { Text(stringResource(R.string.tv_files_wifi_restart)) }
            }
            is Connection.Ready -> Invitation(now)
        }
        if (request.mode == TvFileMode.MANAGE || drives.size > 1) {
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
                Text(stringResource(R.string.tv_files_wifi_save_to), style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                if (request.mode == TvFileMode.MANAGE) {
                    listOf(TvFilePurpose.GAMES, TvFilePurpose.FIRMWARE, TvFilePurpose.OTHER).forEach { each ->
                        FilterChip(selected = purpose == each, onClick = { purpose = each }, label = { Text(ownFolderName(each.folder)) }, colors = premiumFilterChipColors())
                    }
                }
                if (drives.size > 1) drives.forEach { each ->
                    FilterChip(selected = drive == each, onClick = { drive = each }, label = { Text(each.drive ?: stringResource(R.string.tv_files_source_app)) }, colors = premiumFilterChipColors())
                }
            }
        }
        if (connection is Connection.Ready || received.isNotEmpty()) {
            Transfers(transfers.values.toList(), received, request, folder, onChosen)
        }
    }
}

/** From Android 17 answering a device in the home network needs the user's word. */
@Composable
private fun LocalNetworkPermission() {
    val context = LocalContext.current
    val picker = LocalTvFilePicker.current ?: return
    LaunchedEffect(Unit) {
        if (Build.VERSION.SDK_INT < 37) return@LaunchedEffect
        if (context.checkSelfPermission(Manifest.permission.ACCESS_LOCAL_NETWORK) == PackageManager.PERMISSION_GRANTED) return@LaunchedEffect
        picker.launchInSystem(ActivityResultContracts.RequestPermission(), Manifest.permission.ACCESS_LOCAL_NETWORK) { }
    }
}

@Composable
private fun Invitation(connection: Connection.Ready) {
    Row(horizontalArrangement = Arrangement.spacedBy(28.dp), verticalAlignment = Alignment.CenterVertically) {
        QrPicture(connection.link, 196.dp)
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Step(1, stringResource(R.string.tv_files_wifi_step_1))
            Step(2, stringResource(R.string.tv_files_wifi_step_2))
            Column(Modifier.padding(start = 40.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(
                    connection.host,
                    style = MaterialTheme.typography.headlineSmall.copy(fontWeight = FontWeight.Bold, fontFamily = FontFamily.Monospace),
                    color = MaterialTheme.colorScheme.primary
                )
                Text(
                    stringResource(R.string.tv_files_wifi_code, connection.pin.chunked(3).joinToString(" ")),
                    style = MaterialTheme.typography.titleLarge.copy(letterSpacing = 1.sp),
                    color = MaterialTheme.colorScheme.onBackground
                )
            }
            Step(3, stringResource(R.string.tv_files_wifi_step_3))
        }
    }
}

@Composable
private fun Step(number: Int, text: String) {
    Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        Box(Modifier.size(28.dp).clip(CircleShape).background(MaterialTheme.colorScheme.primary.copy(alpha = 0.2f)), contentAlignment = Alignment.Center) {
            Text("$number", style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary)
        }
        Text(text, style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.onBackground, modifier = Modifier.weight(1f).padding(top = 2.dp))
    }
}

@Composable
private fun Transfers(running: List<Transfer>, received: List<File>, request: TvFileRequest, folder: File?, onChosen: (List<Uri>) -> Unit) {
    val context = LocalContext.current
    val doneFocus = remember { FocusRequester() }
    val takesFolder = request.mode == TvFileMode.FOLDER || request.mode == TvFileMode.FILES
    val ready = received.isNotEmpty() && running.isEmpty()
    LaunchedEffect(ready) {
        if (!ready || request.mode == TvFileMode.MANAGE) return@LaunchedEffect
        withFrameNanos { }
        val _ = runCatching { doneFocus.requestFocus() }
    }
    Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        if (running.isEmpty() && received.isEmpty()) {
            Text(stringResource(R.string.tv_files_wifi_waiting), style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        if (ready && takesFolder && folder != null) {
            Button(
                onClick = {
                    onChosen(
                        if (request.mode == TvFileMode.FILES) received.map { TvFilesProvider.fileUri(context, it) }
                        else listOf(TvFilesProvider.folderUri(context, folder))
                    )
                },
                modifier = Modifier.heightIn(min = 48.dp).focusRequester(doneFocus)
            ) { Text(stringResource(R.string.tv_files_wifi_use)) }
        }
        running.forEach { transfer ->
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                Icon(Icons.Rounded.Downloading, contentDescription = null, tint = MaterialTheme.colorScheme.primary)
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Text(transfer.name, style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onBackground, maxLines = 1, overflow = TextOverflow.MiddleEllipsis)
                    LinearProgressIndicator(
                        progress = { if (transfer.total > 0) transfer.received.toFloat() / transfer.total else 0f },
                        modifier = Modifier.fillMaxWidth()
                    )
                }
                Text(
                    "${Formatter.formatShortFileSize(context, transfer.received)} / ${Formatter.formatShortFileSize(context, transfer.total)}",
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
        received.take(SHOWN_FILES).forEachIndexed { index, file ->
            TvRow(
                onClick = { if (request.mode == TvFileMode.FILE) onChosen(listOf(TvFilesProvider.fileUri(context, file))) },
                icon = Icons.Rounded.CheckCircle,
                selected = true,
                modifier = if (index == 0 && request.mode == TvFileMode.FILE) Modifier.focusRequester(doneFocus) else Modifier
            ) {
                Text(file.name, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.MiddleEllipsis, modifier = Modifier.weight(1f))
                Text(Formatter.formatShortFileSize(context, file.length()), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}

private const val SHOWN_FILES = 20

/** The page for the phone's browser, in the TV's language. */
private fun transferPage(context: Context): String {
    val texts = mapOf(
        "title" to R.string.tv_web_title,
        "enter" to R.string.tv_web_enter_code,
        "connect" to R.string.tv_web_connect,
        "files" to R.string.tv_web_choose_files,
        "folder" to R.string.tv_web_choose_folder,
        "drop" to R.string.tv_web_drop,
        "ontv" to R.string.tv_web_on_tv,
        "none" to R.string.tv_files_empty,
        "done" to R.string.tv_web_done,
        "failed" to R.string.tv_web_failed,
        "space" to R.string.tv_web_no_space,
        "wrong" to R.string.tv_web_wrong_code,
        "lost" to R.string.tv_web_lost
    )
    val rtl = context.resources.configuration.layoutDirection == android.view.View.LAYOUT_DIRECTION_RTL
    val template = context.assets.open("tv/transfer.html").use { it.readBytes().decodeToString() }
    return texts.entries.fold(template.replace("{{dir}}", if (rtl) "rtl" else "ltr")) { page, (key, text) ->
        page.replace("{{$key}}", TextUtils.htmlEncode(context.getString(text)))
    }
}
