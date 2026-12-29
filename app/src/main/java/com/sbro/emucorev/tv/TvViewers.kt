// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import com.sbro.emucorev.core.motionPageFling
import android.view.KeyEvent
import android.view.ViewGroup
import android.widget.FrameLayout
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.background
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.pager.HorizontalPager
import androidx.compose.foundation.pager.rememberPagerState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.KeyboardArrowLeft
import androidx.compose.material.icons.automirrored.rounded.KeyboardArrowRight
import androidx.compose.material.icons.rounded.Pause
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import com.sbro.emucorev.ui.common.AppDialog as Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.pierfrancescosoffritti.androidyoutubeplayer.core.player.PlayerConstants
import com.pierfrancescosoffritti.androidyoutubeplayer.core.player.YouTubePlayer
import com.pierfrancescosoffritti.androidyoutubeplayer.core.player.listeners.AbstractYouTubePlayerListener
import com.pierfrancescosoffritti.androidyoutubeplayer.core.player.options.IFramePlayerOptions
import com.pierfrancescosoffritti.androidyoutubeplayer.core.player.views.YouTubePlayerView
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlin.time.Duration.Companion.seconds
import com.sbro.emucorev.ui.theme.style.CircularProgressIndicator

/** Pictures over the whole screen for a remote: left and right turn them, Back closes. */
@Composable
internal fun TvImageViewer(
    title: String,
    count: Int,
    start: Int,
    onDismiss: () -> Unit,
    note: (Int) -> String? = { null },
    image: @Composable (Int) -> Unit
) {
    val pager = rememberPagerState(start.coerceIn(0, count - 1)) { count }
    val scope = rememberCoroutineScope()
    var presses by remember { mutableIntStateOf(0) }
    fun turn(step: Int) {
        presses++
        val page = (pager.targetPage + step).coerceIn(0, count - 1)
        scope.launch { pager.animateScrollToPage(page) }
    }
    TvFullScreen(
        onDismiss = onDismiss,
        onKey = { key ->
            when (key) {
                in LEFT_KEYS -> turn(-1)
                in RIGHT_KEYS -> turn(1)
                else -> presses++
            }
        }
    ) {
        HorizontalPager(pager, Modifier.fillMaxSize(), flingBehavior = motionPageFling(pager)) { page ->
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) { image(page) }
        }
        ViewerCaption(visible = shownFor(presses)) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(16.dp), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    CaptionTitle(title)
                    note(pager.currentPage)?.let {
                        Text(it, style = MaterialTheme.typography.bodySmall, color = Color.White.copy(alpha = 0.8f), maxLines = 2, overflow = TextOverflow.Ellipsis)
                    }
                }
                if (count > 1) {
                    CaptionIcon(Icons.AutoMirrored.Rounded.KeyboardArrowLeft, enabled = pager.currentPage > 0)
                    Text("${pager.currentPage + 1} / $count", style = MaterialTheme.typography.titleMedium, color = Color.White)
                    CaptionIcon(Icons.AutoMirrored.Rounded.KeyboardArrowRight, enabled = pager.currentPage < count - 1)
                }
            }
        }
    }
}

/**
 * A YouTube video over the whole screen for a remote: OK pauses, left and right go 10 seconds back and on, up and
 * down change between the videos. One that cannot be played here is offered as a link.
 */
@Composable
internal fun TvVideoPlayer(title: String, videoIds: List<String>, start: Int, onDismiss: () -> Unit) {
    val context = LocalContext.current
    val owner = LocalLifecycleOwner.current
    val links = LocalUriHandler.current
    var index by remember { mutableIntStateOf(start.coerceIn(0, videoIds.lastIndex)) }
    var player by remember { mutableStateOf<YouTubePlayer?>(null) }
    var playing by remember { mutableStateOf(false) }
    var position by remember { mutableFloatStateOf(0f) }
    var length by remember { mutableFloatStateOf(0f) }
    var failed by remember { mutableStateOf(false) }
    var presses by remember { mutableIntStateOf(0) }
    val view = remember {
        YouTubePlayerView(context).apply {
            enableAutomaticInitialization = false
            layoutParams = FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
            // The keys are for the player around it, not for the web page inside.
            descendantFocusability = ViewGroup.FOCUS_BLOCK_DESCENDANTS
        }
    }
    DisposableEffect(owner, view) {
        owner.lifecycle.addObserver(view)
        view.initialize(
            object : AbstractYouTubePlayerListener() {
                override fun onReady(youTubePlayer: YouTubePlayer) {
                    player = youTubePlayer
                }

                override fun onStateChange(youTubePlayer: YouTubePlayer, state: PlayerConstants.PlayerState) {
                    playing = state == PlayerConstants.PlayerState.PLAYING
                }

                override fun onCurrentSecond(youTubePlayer: YouTubePlayer, second: Float) {
                    position = second
                }

                override fun onVideoDuration(youTubePlayer: YouTubePlayer, duration: Float) {
                    length = duration
                }

                override fun onError(youTubePlayer: YouTubePlayer, error: PlayerConstants.PlayerError) {
                    failed = true
                }
            },
            IFramePlayerOptions.Builder(context).controls(0).build()
        )
        onDispose {
            owner.lifecycle.removeObserver(view)
            view.release()
        }
    }
    LaunchedEffect(player, index) {
        position = 0f
        length = 0f
        player?.loadVideo(videoIds[index], 0f)
    }
    LaunchedEffect(failed) {
        if (!failed) return@LaunchedEffect
        onDismiss()
        links.openUri("https://www.youtube.com/watch?v=${videoIds[index]}")
    }
    fun seek(seconds: Int) {
        position = (position + seconds).coerceIn(0f, length.coerceAtLeast(0f))
        player?.seekTo(position)
    }
    TvFullScreen(
        onDismiss = onDismiss,
        onKey = { key ->
            presses++
            when (key) {
                in OK_KEYS, KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE -> if (playing) player?.pause() else player?.play()
                KeyEvent.KEYCODE_MEDIA_PLAY -> player?.play()
                KeyEvent.KEYCODE_MEDIA_PAUSE -> player?.pause()
                in LEFT_KEYS, KeyEvent.KEYCODE_MEDIA_REWIND -> seek(-SEEK_SECONDS)
                in RIGHT_KEYS, KeyEvent.KEYCODE_MEDIA_FAST_FORWARD -> seek(SEEK_SECONDS)
                KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_MEDIA_PREVIOUS -> index = (index - 1).coerceAtLeast(0)
                KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_MEDIA_NEXT -> index = (index + 1).coerceAtMost(videoIds.lastIndex)
            }
        }
    ) {
        AndroidView(factory = { view }, modifier = Modifier.align(Alignment.Center).fillMaxHeight().aspectRatio(16f / 9f))
        if (player == null) CircularProgressIndicator(Modifier.align(Alignment.Center), color = Color.White)
        // Above the marks YouTube itself puts in the corners.
        ViewerCaption(visible = shownFor(presses) || !playing, bottom = 64.dp) {
            Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                CaptionTitle(if (videoIds.size > 1) "$title  ·  ${index + 1} / ${videoIds.size}" else title)
                Row(horizontalArrangement = Arrangement.spacedBy(14.dp), verticalAlignment = Alignment.CenterVertically) {
                    CaptionIcon(if (playing) Icons.Rounded.Pause else Icons.Rounded.PlayArrow)
                    Text(clock(position), style = MaterialTheme.typography.labelLarge, color = Color.White)
                    Box(Modifier.weight(1f).height(5.dp).clip(CircleShape).background(Color.White.copy(alpha = 0.28f))) {
                        val part = if (length > 0f) (position / length).coerceIn(0f, 1f) else 0f
                        Box(Modifier.fillMaxHeight().fillMaxWidth(part).background(MaterialTheme.colorScheme.primary))
                    }
                    Text(clock(length), style = MaterialTheme.typography.labelLarge, color = Color.White)
                }
            }
        }
    }
}

/** A black screen that takes every key but Back; [onKey] gets the key codes. */
@Composable
private fun TvFullScreen(onDismiss: () -> Unit, onKey: (Int) -> Unit, content: @Composable BoxScope.() -> Unit) {
    Dialog(onDismiss, DialogProperties(usePlatformDefaultWidth = false, decorFitsSystemWindows = false)) {
        val focus = remember { FocusRequester() }
        LaunchedEffect(Unit) { val _ = runCatching { focus.requestFocus() } }
        Box(
            Modifier
                .fillMaxSize()
                .background(Color.Black)
                .onPreviewKeyEvent { event ->
                    val key = event.nativeKeyEvent
                    when (key.keyCode) {
                        KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_ESCAPE -> false
                        KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_2 -> {
                            if (key.action == KeyEvent.ACTION_DOWN) onDismiss()
                            true
                        }
                        else -> {
                            if (key.action == KeyEvent.ACTION_DOWN && (key.repeatCount == 0 || key.keyCode !in OK_KEYS)) onKey(key.keyCode)
                            !key.isSystem || key.keyCode in MEDIA_KEYS
                        }
                    }
                }
                .focusRequester(focus)
                .focusable(),
            content = content
        )
    }
}

/** True for a few seconds after each press. */
@Composable
private fun shownFor(presses: Int): Boolean {
    var shown by remember { mutableStateOf(true) }
    LaunchedEffect(presses) {
        shown = true
        delay(CAPTION_TIME)
        shown = false
    }
    return shown
}

@Composable
private fun BoxScope.ViewerCaption(visible: Boolean, bottom: Dp = 30.dp, content: @Composable () -> Unit) {
    val alpha by animateFloatAsState(if (visible) 1f else 0f, tween(260), label = "tvCaption")
    Box(
        Modifier
            .align(Alignment.BottomCenter)
            .fillMaxWidth()
            .alpha(alpha)
            .background(Brush.verticalGradient(listOf(Color.Transparent, Color.Black.copy(alpha = 0.82f))))
            .padding(start = 48.dp, end = 48.dp, top = 56.dp, bottom = bottom)
    ) { content() }
}

@Composable
private fun CaptionTitle(text: String) {
    Text(text, style = MaterialTheme.typography.titleLarge, color = Color.White, maxLines = 1, overflow = TextOverflow.Ellipsis)
}

@Composable
private fun CaptionIcon(icon: ImageVector, enabled: Boolean = true) {
    Icon(icon, contentDescription = null, tint = Color.White.copy(alpha = if (enabled) 1f else 0.3f), modifier = Modifier.size(28.dp))
}

private fun clock(seconds: Float): String {
    val all = seconds.toInt()
    return if (all >= 3600) "%d:%02d:%02d".format(all / 3600, all / 60 % 60, all % 60) else "%d:%02d".format(all / 60, all % 60)
}

private val LEFT_KEYS = setOf(KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_BUTTON_L1)
private val RIGHT_KEYS = setOf(KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_BUTTON_R1)
private val MEDIA_KEYS = KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE..KeyEvent.KEYCODE_MEDIA_PAUSE

private const val SEEK_SECONDS = 10
private val CAPTION_TIME = 4.seconds
