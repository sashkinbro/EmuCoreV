// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.nativeui.shell

import android.annotation.SuppressLint
import android.app.NativeActivity
import android.app.SearchManager
import android.content.Intent
import android.media.AudioManager
import android.os.Bundle
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.view.RoundedCorner
import android.view.View
import android.view.WindowInsets
import android.view.WindowManager
import android.window.OnBackInvokedCallback
import android.window.OnBackInvokedDispatcher
import com.sbro.emucorev.nativeui.DeviceStatusSource
import com.sbro.emucorev.nativeui.BundledImages
import com.sbro.emucorev.nativeui.FirmwarePack
import com.sbro.emucorev.nativeui.GameManual
import com.sbro.emucorev.nativeui.NativeUiSoundBank
import com.sbro.emucorev.nativeui.ShellSessionStore
import com.sbro.emucorev.nativeui.pafBold
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.net.Uri
import android.text.format.DateFormat
import android.util.Log
import android.widget.Toast
import java.io.File
import java.util.Locale
import java.util.TimeZone
import java.util.concurrent.CancellationException
import java.util.concurrent.Executors
import java.util.concurrent.Future
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Native PS Vita shell host. It loads only our native UI library; the
 * application subclasses it to supply the installed-game catalog and to act on
 * user intentions (launching a title, leaving the shell). Browsing never
 * initialises the emulator core.
 */
@Suppress("DEPRECATION")
open class NativeShellActivity : NativeActivity() {
    private lateinit var deviceStatus: DeviceStatusSource
    @Volatile private lateinit var images: BundledImages
    private lateinit var startupImages: BundledImages
    @Volatile private var soundBank: NativeUiSoundBank? = null
    private var requestedScene = 2
    @Volatile private var ready = false
    private val closed = AtomicBoolean(false)
    private var resumed = false
    private var startupTask: Future<*>? = null
    private val startupExecutor = Executors.newSingleThreadExecutor { runnable ->
        Thread(runnable, "native-shell-startup").apply { isDaemon = true }
    }
    private val mainHandler = Handler(Looper.getMainLooper())
    private val nativeBridgeLock = Any()
    private external fun nativeImage(id: Int, width: Int, height: Int, rgba: ByteArray)
    private external fun nativePreviewScene(scene: Int)
    private external fun nativeSetWaveTheme(theme: String)
    private external fun nativeSetDefaultFolderTitle(title: String)
    private external fun nativePreviewLoading(loading: Boolean)
    private external fun nativePreviewReady(scene: Int)
    private external fun nativePreviewFailed()
    private external fun nativeResourceRoot(path: String)
    private external fun nativeHomeCatalog(
        ids: Array<String>, titles: Array<String>, contentIds: Array<String>,
        iconImageIds: IntArray, labelImageIds: IntArray, flags: IntArray,
    )
    private external fun nativeHomeDialog(action: String, titleId: String, contentWidth: Int, contentHeight: Int, buttons: Int)
    private external fun nativeHomeDialogClose()
    private external fun nativeHomeTitleDeleted(titleId: String)
    private external fun nativeFolderRenamed(folderId: String, name: String)
    private external fun nativeFolderEditEnded()
    private external fun nativeQuickMenuValues(brightness: Float, music: Float, micDisabled: Boolean)
    private external fun nativeEnterHomeEditMode()
    private external fun nativeSetNotificationAlerts(on: Boolean)
    private external fun nativeSetBatteryPercent(on: Boolean)
    private external fun nativeSetRemoteMode(on: Boolean)
    private external fun nativeShowVolume(level: Float)
    private external fun nativeManual(pages: Int)
    private external fun nativePasscode(kind: Int, width: Int, height: Int)
    private external fun nativePasscodeLock(on: Boolean)
    private external fun nativeRelock()
    private external fun nativeManualPage(page: Int, width: Int, height: Int)
    private external fun nativeManualLabel(width: Int, bubbleWidth: Int)
    private external fun nativeLastInputUptime(): Long
    private external fun nativeHomeLiveArea(
        titleId: String, backgroundId: Int, backgroundRect: FloatArray,
        gateId: Int, gateRect: FloatArray, gateStartLabelImageId: Int, gateControlImageId: Int,
        frameImageIds: IntArray, frameRects: FloatArray,
        textImageIds: IntArray, textRects: FloatArray, textColors: IntArray,
        targetIds: Array<String>, targetRects: FloatArray,
    )
    private external fun nativeReleaseHomeCallback()
    private external fun nativeBackRequested()
    private external fun nativeSafeArea(area: FloatArray)
    private external fun nativeLoadHomeLayout(layout: String)
    private external fun nativeAppPage(
        app: String, key: Int, transition: Int, background: Int, header: Int, headerRect: FloatArray,
        listRect: FloatArray, rowImages: IntArray, rowPlates: IntArray, rowGlows: IntArray,
        rowGeometry: FloatArray, rowSelectable: BooleanArray, focus: Int, options: Boolean,
        cornerColor: Int,
    )
    private external fun nativeAppPopup(labels: IntArray, row: Int, minWidth: Float, focus: Int)
    private external fun nativeAppClose()
    private external fun nativeWaveThemes(): Array<String>
    private external fun nativeWaveTile(effect: String): Long
    private external fun nativeSetDisplayArea(mode: Int)
    private external fun nativeSetHomeTheme(wallpapers: IntArray, pageWaves: Array<String>, themeImages: IntArray,
        barColor: Int)
    private external fun nativeSessionState(): String
    private external fun nativeRestoreSession(state: String)
    private external fun nativeResetSession()
    private external fun nativeLaunchTransition(active: Boolean)
    private external fun nativeTransfers(
        keys: Array<String>, titleIds: Array<String>, phases: IntArray,
        bytesDone: LongArray, bytesTotal: LongArray, installPercent: IntArray, textImageIds: IntArray,
        iconImageIds: IntArray, retryable: BooleanArray,
    )

    /**
     * A title is being started from the shell: the shell fades out behind the firmware busy
     * indicator until the game takes the display; false when the launch did not happen.
     */
    protected fun showLaunchTransition(active: Boolean) {
        synchronized(nativeBridgeLock) { if (!closed.get()) nativeLaunchTransition(active) }
    }
    private var lastLiveAreaTarget: String? = null
    // Unlocked/Home focus/open LiveAreas, kept on disk: the shell process is often killed while a game
    // runs and must not come back on the lock screen (B048).
    private val sessionStore by lazy {
        ShellSessionStore(File(noBackupFilesDir, ShellSessionStore.FILE_NAME), ::bootId)
    }
    /** LiveAreas the restored session had open; their images are loaded once the shell is ready. */
    private var restoredTitles: List<String> = emptyList()

    private fun bootId(): Long {
        val count = runCatching {
            android.provider.Settings.Global.getInt(contentResolver, android.provider.Settings.Global.BOOT_COUNT, 0)
        }.getOrDefault(0)
        // Without a boot counter the (rounded) boot time still tells restarts apart.
        return if (count > 0) count.toLong()
        else (System.currentTimeMillis() - android.os.SystemClock.elapsedRealtime()) / 120_000L
    }

    private fun persistSession() {
        if (isFinishing || closed.get()) return
        // Nothing published yet (not unlocked / window not up) must not erase the stored session.
        val _ = runCatching {
            nativeSessionState().takeIf { it.isNotBlank() }?.let { session ->
                // The open application comes back too (B160); native ignores the line.
                val app = activeApp?.let { id -> apps[id]?.let { ShellSessionStore.appLine(id, it.sessionState()) } }
                sessionStore.save(session + app.orEmpty())
            }
        }
    }
    /** Application the restored session had open, reopened where it was once the shell is ready. */
    private var restoredApp: Pair<String, String>? = null
    /** Set when the shell went to the background with an application open. */
    private var returnToApp = false
    @Volatile private var catalogEntries: List<BundledImages.HomeCatalogEntry> = emptyList()
    private val requestedLiveAreas = java.util.Collections.synchronizedSet(HashSet<String>())

    /** Root of the installed Vita file system (vs0, sa0, ...) the resource pack is built from. */
    protected open fun firmwareRoot(): File? = null

    /** Home bubbles, in catalog order. Runs on a worker thread. */
    protected open fun loadCatalog(): List<BundledImages.HomeCatalogSource> = emptyList()

    /** A LiveArea gate/Start or one of its live items was activated. */
    protected open fun onLiveAreaTarget(titleId: String, target: String) = Unit

    /**
     * Home options of a title (shell.cpp catalog_flag_*): [TITLE_DELETABLE] for a title the user
     * installed (the firmware's app.db "deletable" bit), [TITLE_UPDATE_HISTORY] when its patch has
     * sce_sys/changeinfo/changeinfo.xml. Worker thread; cheap, asked for every catalog entry.
     */
    protected open fun titleMenuFlags(titleId: String): Int = 0

    /** Rows of the title's Information dialog. Worker thread. Null: its name only. */
    protected open fun titleInformation(titleId: String): ShellTitleInformation? = null

    /** The title's update history (changeinfo.xml), newest first. Worker thread. */
    protected open fun titleUpdateHistory(titleId: String): List<ShellUpdateHistoryEntry> = emptyList()

    /** Deletes the title and all its data; false when it could not be deleted. Worker thread. */
    protected open fun deleteTitle(titleId: String): Boolean = false

    /**
     * Built-in system applications, after the games as on a fresh Vita Home.
     * Icons/LiveAreas come from the prepared pack (system-apps/<title id>).
     */
    private fun systemCatalog(resources: File): List<BundledImages.HomeCatalogSource> =
        SYSTEM_APPS.mapNotNull { (id, title) ->
            // Applications the host does not provide (the installer outside the app) have no bubble.
            if (id !in apps) return@mapNotNull null
            val root = File(resources, "system-apps/$id")
            val icon = File(root, "icon0.png").takeIf(File::isFile) ?: return@mapNotNull null
            BundledImages.HomeCatalogSource(id, getString(title), "", icon,
                File(root, "livearea/contents").takeIf(File::isDirectory))
        }

    /** Back reached the idle shell (nothing left to close). Default: leave. */
    protected open fun onExitRequested() = finish()

    /**
     * String resource of a confirmation shown (as the shell's own dialog, Cancel / OK buttons) before
     * [onExitRequested] runs; null leaves without asking.
     */
    protected open val exitConfirmation: Int? get() = null

    /** A message in the shell's own dialog, closed with OK. Any thread. */
    protected fun showMessage(message: String) = runApp {
        showHomeDialog("message", "", { it.message(message) }, listOf(getString(R.string.native_ui_ok)))
    }

    /** Leaving the shell, asking first when the host wants a confirmation. Any thread. */
    private fun requestExit() {
        val message = exitConfirmation
        if (message == null) {
            mainHandler.post { if (!closed.get() && !isFinishing) onExitRequested() }
            return
        }
        runApp {
            showHomeDialog(EXIT_ACTION, "", { it.message(getString(message)) },
                listOf(getString(R.string.native_ui_cancel), getString(R.string.native_ui_ok)))
        }
    }

    @Suppress("unused")
    fun onNativeExitRequested(reason: String) {
        // The edit-mode wallpaper tool of a Home page ("wallpaper:<page>"): choose that page's background.
        if (reason.startsWith("wallpaper")) {
            val page = reason.substringAfter(':', "0").toIntOrNull()?.coerceIn(0, MAX_HOME_PAGES - 1) ?: 0
            // applauncher e1a6c0f1 "Choose the background for the page.": native draws the list (an image, the
            // theme's own image, the 32 waves) and reports "page_background:<choice>".
            runApp {
                showHomeDialog(PAGE_BACKGROUND_ACTION, page.toString(),
                    { it.pagePrompt(getString(R.string.native_ui_page_background_prompt)) }, emptyList())
            }
            return
        }
        // Edit mode put an empty page before page <n>: the backgrounds of the later pages move with them. The layout
        // that native saves right after this call writes the new numbers.
        if (reason.startsWith("page_inserted:")) {
            val inserted = reason.substringAfter(':').toIntOrNull() ?: return
            pageBackgrounds = pageBackgrounds.mapKeys { (page, _) -> if (page >= inserted) page + 1 else page }
                .filterKeys { it < MAX_HOME_PAGES }
            runApp { applyTheme() }
            return
        }
        requestExit()
    }

    /** Real trophy data for the Trophy Collection application (read only). */
    protected open fun trophySource(): ShellTrophySource = ShellTrophySource { emptyList() }

    /** Full-screen applications reachable from their LiveArea gate. */
    private val settingsApp by lazy { SettingsApp(settingsActions) }

    /** Save states for the Quick Saves application (EmuCoreV addition). */
    protected open fun saveSource(): ShellSaveSource = object : ShellSaveSource {
        override fun load(): List<ShellSaveGame> = emptyList()
        override fun resume(titleId: String, slot: Int) = Unit
    }

    protected open fun shellApps(): List<ShellApp> =
        listOf(TrophyCollectionApp(trophySource()), settingsApp, QuickSavesApp(saveSource()))

    protected val shellThemes by lazy { ShellThemes(this) }
    @Volatile private var lastStatus: DeviceStatusSource.Snapshot? = null

    /**
     * Applies the active theme / chosen photos: Home page backgrounds (or the
     * wave), Start screen image and date colour, information bar colour.
     * Runs on the shell worker.
     */
    private fun applyTheme() {
        val loader = if (::images.isInitialized) images else return
        val theme = shellThemes.active()
        migrateHomePhoto()
        // Each page: its own background (chosen in edit mode), else the theme's page image (a theme with
        // fewer images repeats its last), else 0 = the wave.
        val backgrounds = pageBackgrounds
        val themeIds = theme?.homeBackgrounds.orEmpty().mapIndexed { i, file ->
            ShellThemes.decode(file)?.let { bitmap ->
                try { loader.uploadBitmap(THEME_IMAGE_BASE + i, bitmap) } finally { bitmap.recycle() }
                THEME_IMAGE_BASE + i
            } ?: 0
        }
        // A page with a wave of its own (WAVE_BACKGROUND) has no image; an image that cannot be read falls back to the theme.
        val pageWaves = Array(MAX_HOME_PAGES) { "" }
        val ids = List(MAX_HOME_PAGES) { page ->
            val own = backgrounds[page]
            if (own != null && own.startsWith(WAVE_BACKGROUND)) {
                pageWaves[page] = own.removePrefix(WAVE_BACKGROUND)
                return@List 0
            }
            own?.let { name ->
                ShellThemes.decode(shellThemes.pageBackground(name))?.let { bitmap ->
                    val id = THEME_IMAGE_BASE + MAX_HOME_PAGES + page
                    try { loader.uploadBitmap(id, bitmap) } finally { bitmap.recycle() }
                    pageWaves[page] = PHOTO_BACKGROUND
                    id
                }
            } ?: themeIds.getOrElse(page) { themeIds.lastOrNull() ?: 0 }
        }
        // The wave follows the theme's m_waveType (libpaf table), otherwise the Default theme's.
        val wave = if (theme != null) theme.waveType?.let(ShellThemes::waveEffect)
            ?: ShellSettings.DEFAULT_THEME else shellSettings.waveTheme
        synchronized(nativeBridgeLock) { if (!closed.get()) nativeSetWaveTheme(wave) }
        val start = if (shellThemes.startPhoto.isFile) shellThemes.startPhoto else theme?.startScreen
        loader.setLockTheme(start?.let { ShellThemes.decode(it) }, theme?.dateColor)
        lastStatus?.let(loader::updateLockClock)
        prepareMusic(theme?.bgm?.takeIf { shellSettings.systemMusic })
        synchronized(nativeBridgeLock) {
            if (!closed.get()) nativeSetHomeTheme(ids.toIntArray(), pageWaves, themeIds.toIntArray(),
                theme?.barColor ?: 0)
        }
    }

    // ---- Quick menu (shell.cpp quick menu): window brightness and the shell music volume.
    private val quickMenuPrefs by lazy { getSharedPreferences("native_shell_quick_menu", MODE_PRIVATE) }
    @Volatile private var musicVolume = 1f

    /** Brightness: the window's own (system brightness until the quick menu set one). */
    private fun publishQuickMenuValues() {
        musicVolume = quickMenuPrefs.getFloat("music_volume", 1f)
        val stored = quickMenuPrefs.getFloat("brightness", -1f)
        if (stored >= 0f) window.attributes = window.attributes.apply { screenBrightness = stored.coerceIn(0.01f, 1f) }
        val brightness = if (stored >= 0f) stored else runCatching {
            android.provider.Settings.System.getInt(contentResolver, android.provider.Settings.System.SCREEN_BRIGHTNESS) / 255f
        }.getOrDefault(0.5f)
        val micDisabled = runCatching { quickMenuMicDisabled() }.getOrDefault(false)
        synchronized(nativeBridgeLock) { if (!closed.get()) nativeQuickMenuValues(brightness, musicVolume, micDisabled) }
    }

    /** Disable Microphone: whether the emulator's microphone (games' mic input) is off. */
    protected open fun quickMenuMicDisabled(): Boolean = false

    /** Disable Microphone toggled in the quick menu. Main thread. */
    protected open fun setQuickMenuMicDisabled(disabled: Boolean) = Unit

    /** A volume key: the media volume moves without the system's own panel, the shell draws its bar. */
    private fun stepVolume(step: Int) {
        mainHandler.post {
            val audio = getSystemService(AudioManager::class.java) ?: return@post
            val stream = AudioManager.STREAM_MUSIC
            runCatching {
                audio.adjustStreamVolume(stream, if (step > 0) AudioManager.ADJUST_RAISE else AudioManager.ADJUST_LOWER, 0)
            }.onFailure { Log.w(TAG, "Volume not changed", it) }
            val level = audio.getStreamVolume(stream).toFloat() / audio.getStreamMaxVolume(stream).coerceAtLeast(1)
            synchronized(nativeBridgeLock) { if (!closed.get()) nativeShowVolume(level) }
        }
    }

    private fun quickMenuAction(action: String, value: String) {
        mainHandler.post {
            if (closed.get() || isFinishing) return@post
            when (action) {
                "qm_brightness" -> value.toFloatOrNull()?.let { v ->
                    window.attributes = window.attributes.apply { screenBrightness = v.coerceIn(0.01f, 1f) }
                    quickMenuPrefs.edit().putFloat("brightness", v).apply()
                }
                "qm_music" -> value.toFloatOrNull()?.let { v ->
                    musicVolume = v.coerceIn(0f, 1f)
                    val _ = music?.runCatching { setVolume(musicVolume, musicVolume) }
                    quickMenuPrefs.edit().putFloat("music_volume", musicVolume).apply()
                }
                "qm_mic" -> setQuickMenuMicDisabled(value == "1")
                // An application cannot switch the radios: the phone's own panel does.
                "qm_flight" -> startOutside(Intent(android.provider.Settings.ACTION_AIRPLANE_MODE_SETTINGS), Intent(android.provider.Settings.ACTION_WIRELESS_SETTINGS))
                "qm_wifi" -> startOutside(Intent(android.provider.Settings.Panel.ACTION_WIFI), Intent(android.provider.Settings.ACTION_WIFI_SETTINGS))
                "qm_bluetooth" -> startOutside(Intent(android.provider.Settings.ACTION_BLUETOOTH_SETTINGS))
                "qm_help" -> runApp {
                    appHost.help(getString(R.string.native_ui_qm_party_audio), getString(R.string.native_ui_qm_party_audio_help))
                }
                // Power Off: leave the native library.
                "qm_power_off" -> requestExit()
            }
        }
    }

    // ---- Theme BGM (HomeProperty m_bgmFilePath), looping while the shell is shown.
    private var music: android.media.MediaPlayer? = null
    @Volatile private var musicSource: File? = null

    private fun prepareMusic(bgm: File?) {
        val playable = bgm?.let { source ->
            if (source.extension.equals("at9", true)) {
                val decoded = File(source.parentFile, source.nameWithoutExtension + ".decoded.wav")
                if (decoded.isFile || nativeDecodeAt9(source.path, decoded.path)) decoded else null
            } else source
        }
        mainHandler.post {
            if (playable?.path == musicSource?.path && music != null) return@post
            stopMusic()
            musicSource = playable
            playable ?: return@post
            music = runCatching {
                android.media.MediaPlayer().apply {
                    setAudioAttributes(android.media.AudioAttributes.Builder()
                        .setUsage(android.media.AudioAttributes.USAGE_GAME)
                        .setContentType(android.media.AudioAttributes.CONTENT_TYPE_MUSIC).build())
                    setDataSource(playable.path)
                    isLooping = true
                    // Decoding/opening a long track must not block the main thread.
                    setOnPreparedListener { player ->
                        player.setVolume(musicVolume, musicVolume)
                        if (music === player && resumed) player.start()
                    }
                    setOnErrorListener { player, _, _ -> if (music === player) stopMusic(); true }
                    prepareAsync()
                }
            }.onFailure { Log.w(TAG, "Cannot play theme music", it) }.getOrNull()
        }
    }

    private fun stopMusic() {
        val _ = music?.runCatching { stop(); release() }
        music = null
        musicSource = null
    }

    private var picking = false

    /** On a TV: everything has to work with a remote alone, without touches and without a gamepad's buttons. */
    protected open val remoteOnly: Boolean get() = false

    /** Who shows a link where there may be no browser, as on a TV; null: the device's own app. */
    protected open fun linkIntent(url: String): android.content.Intent? = null

    /** Who answers a request for a document; the host has a browser of its own for TVs without a system picker. */
    protected open fun documentIntent(intent: android.content.Intent): android.content.Intent = intent

    private fun pick(request: Int, mime: String) { mainHandler.post {
        // One system picker at a time: a double tap must not stack two of them.
        if (closed.get() || isFinishing || picking) return@post
        picking = true
        runCatching {
            startActivityForResult(documentIntent(android.content.Intent(android.content.Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(android.content.Intent.CATEGORY_OPENABLE)
                type = mime
            }), request)
        }.onFailure { picking = false; Log.w(TAG, "No document picker", it) }
    } }

    private var documentPicked: ((android.net.Uri?) -> Unit)? = null

    /**
     * Opens the system document picker (SAF) for a shell application; [onPicked] gets the
     * chosen document, or null when the picker was dismissed. Main thread.
     */
    protected fun pickDocument(mimeTypes: Array<String>, onPicked: (android.net.Uri?) -> Unit) = pick(onPicked) {
        android.content.Intent(android.content.Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(android.content.Intent.CATEGORY_OPENABLE)
            type = "*/*"
            putExtra(android.content.Intent.EXTRA_MIME_TYPES, mimeTypes)
        }
    }

    /** The same for a folder with everything in it. */
    protected fun pickFolder(onPicked: (android.net.Uri?) -> Unit) =
        pick(onPicked) { android.content.Intent(android.content.Intent.ACTION_OPEN_DOCUMENT_TREE) }

    private fun pick(onPicked: (android.net.Uri?) -> Unit, request: () -> android.content.Intent) { mainHandler.post {
        if (closed.get() || isFinishing || picking) return@post
        picking = true
        documentPicked = onPicked
        runCatching {
            startActivityForResult(documentIntent(request()), REQUEST_DOCUMENT)
        }.onFailure {
            picking = false
            documentPicked = null
            Log.w(TAG, "No document picker", it)
            onPicked(null)
        }
    } }

    /** Reloads the Home bubbles (a title was installed while the shell runs). Any thread. */
    protected fun refreshHomeCatalog() = runApp {
        val loader = if (::images.isInitialized) images else return@runApp
        val root = resourceRoot ?: return@runApp
        val resources = resourceRoot ?: return@runApp
        loader.loadHomeImages(catalogSources(resources)) { publishHomeCatalog(it, loader) }
    }

    /**
     * Home bubbles: the installed titles, then a bubble for every title still being downloaded or
     * installed (the firmware's download icon bb2891ac until its own icon0 is installed; native
     * draws the progress bar over it), then the system applications. Worker thread.
     */
    private fun catalogSources(resources: File): List<BundledImages.HomeCatalogSource> {
        val installed = loadCatalog()
        val ids = installed.mapTo(HashSet()) { it.id }
        val download = File(resources, "images/indicator_plugin/bb2891ac.png")
        val pending = transfers
            .filter { it.active && it.titleId.isNotBlank() && it.titleId !in ids }
            .distinctBy { it.titleId }
            .mapNotNull { transfer ->
                // The title's own icon0 once the host has it, the firmware download icon until then.
                val icon = File(transfer.iconPath).takeIf { transfer.iconPath.isNotBlank() && it.isFile }
                    ?: download.takeIf(File::isFile) ?: return@mapNotNull null
                BundledImages.HomeCatalogSource(transfer.titleId, transfer.title.ifBlank { transfer.titleId },
                    transfer.contentId, icon, null)
            }
        return installed + pending + systemCatalog(resources)
    }

    // Guest transfers (notification list + Home bubbles in progress).
    @Volatile private var transfers: List<ShellTransfer> = emptyList()
    // Worker-thread state of the published transfers.
    private var transferText: ShellTransferText? = null
    private val transferTextSignatures = HashMap<Int, String>()
    private val transferIconPaths = HashMap<Int, String>()
    private var transferPromptsUploaded = false
    private var publishedTransferBubbles: Map<String, String> = emptyMap()
    private var publishedTransferPhases: Map<String, ShellTransfer.Phase> = emptyMap()

    /**
     * Guest downloads and installs to show, newest first. Any thread; cheap to call on every poll
     * (an unchanged list is ignored). A title that becomes installed while the shell is shown gets
     * its Home bubble right away.
     */
    fun setTransfers(list: List<ShellTransfer>) {
        val next = list.take(MAX_TRANSFERS)
        if (next == transfers) return
        transfers = next
        runApp { publishTransfers() }
    }

    /** The user confirmed "Do you want to cancel this download?". Main thread. */
    protected open fun onTransferCancel(key: String) = Unit

    /** A finished or failed entry was selected (an installed title also opens its LiveArea). Main thread. */
    protected open fun onTransferDismiss(key: String) = Unit

    /** A failed install with its package kept was selected: install it again. Main thread. */
    protected open fun onTransferRetry(key: String) = Unit

    /**
     * A Home option or dialog button (shell.cpp home_action_callback): "delete", "information",
     * "update_history" open their dialog, "delete_confirm" deletes the title, "deleted" (its
     * bubble has left) reloads the catalog. Render thread: the work goes to a worker.
     */
    @Suppress("unused")
    fun onNativeHomeAction(action: String, titleId: String) {
        if (closed.get()) return
        if (action == "${EXIT_ACTION}_confirm") {
            mainHandler.post { if (!closed.get() && !isFinishing) onExitRequested() }
            return
        }
        if (action == "volume") { titleId.toIntOrNull()?.let(::stepVolume); return }
        if (action.startsWith("manual_")) { manualAction(action, titleId); return }
        if (action.startsWith("passcode_")) { passcodeAction(action, titleId); return }
        if (action == "app_left") { if (activeApp == titleId) activeApp = null; return }
        if (action == "app_resumed") {
            activeApp = titleId
            apps[titleId]?.let { app -> runApp { app.onReturn(appHost) } }
            return
        }
        if (action.startsWith("qm_")) { quickMenuAction(action, titleId); return }
        if (action.startsWith("text_entry_")) {
            mainHandler.post { if (!closed.get() && !isFinishing) textEntryAction(action.substringAfterLast('_')) }
            return
        }
        if (action.startsWith("folder_label:")) {
            // "folder_label:<slot>:<title>": the title images of one folder (shell.cpp folder_label_images).
            val slot = action.substringAfter(':').substringBefore(':').toIntOrNull() ?: return
            val title = action.substringAfter(':').substringAfter(':')
            runApp { if (::images.isInitialized) images.uploadFolderTitle(slot, title) }
            return
        }
        if (action.startsWith("folder_edit_begin:")) {
            // The folder name text box of the open folder (template eed0f97e, db885465): the text is
            // drawn by the shell, the system keyboard feeds a hidden EditText (51 characters at most).
            val current = action.substringAfter(':')
            mainHandler.post { if (!closed.get() && !isFinishing) beginFolderEdit(titleId, current) }
            return
        }
        if (action == "folder_edit_end") {
            mainHandler.post { endFolderEdit() }
            return
        }
        if (action.startsWith(PAGE_BACKGROUND_ACTION)) {
            val page = titleId.toIntOrNull() ?: return
            when (val choice = action.substringAfter(':', "")) {
                PHOTO_BACKGROUND -> {
                    backgroundPage = page
                    pick(REQUEST_HOME_PHOTO, "image/*")
                }
                else -> runApp { setPageWave(page, choice); applyTheme() }
            }
            return
        }
        if (action == "delete_confirm") {
            // Deleting a large title takes a while: not on the worker LiveAreas are decoded on. As
            // the firmware (FUN_810d58b4), a "Please wait..." dialog (paf common 632b6733) with
            // the busy indicator stays up meanwhile.
            Thread({
                val _ = runCatching {
                    showHomeDialog("delete_wait", titleId, { it.message(getString(R.string.native_ui_please_wait)) },
                        emptyList())
                }
                val deleted = runCatching { deleteTitle(titleId) }
                    .onFailure { Log.w(TAG, "Cannot delete $titleId", it) }.getOrDefault(false)
                runCatching {
                    if (deleted) synchronized(nativeBridgeLock) { if (!closed.get()) nativeHomeTitleDeleted(titleId) }
                    else showHomeDialog("delete_failed", titleId, { it.message(getString(R.string.native_ui_delete_failed)) },
                        listOf(getString(R.string.native_ui_ok)))
                }.onFailure { Log.w(TAG, "Cannot report the deletion of $titleId", it) }
            }, "native-shell-delete").apply { isDaemon = true }.start()
            return
        }
        runApp {
            runCatching { homeAction(action, titleId) }.onFailure {
                Log.w(TAG, "Home action $action failed", it)
                synchronized(nativeBridgeLock) { if (!closed.get()) nativeHomeDialogClose() }
            }
        }
    }

    private var folderEditor: android.widget.EditText? = null
    private var folderEditId = ""
    private var folderEditOriginal = ""

    private fun beginFolderEdit(folderId: String, current: String) {
        endFolderEdit()
        folderEditor = hiddenInput(current, FOLDER_NAME_MAX_LENGTH, 476f) { endFolderEdit() }
        folderEditId = folderId
        folderEditOriginal = current
    }

    /** The system keyboard feeds this field, the shell draws its text ([maxWidth] of it) itself. */
    private fun hiddenInput(current: String, maxLength: Int, maxWidth: Float, onDone: () -> Unit): android.widget.EditText {
        val input = android.widget.EditText(this).apply {
            alpha = 0f
            isSingleLine = true
            inputType = android.text.InputType.TYPE_CLASS_TEXT
            imeOptions = android.view.inputmethod.EditorInfo.IME_ACTION_DONE or
                android.view.inputmethod.EditorInfo.IME_FLAG_NO_EXTRACT_UI
            filters = arrayOf(android.text.InputFilter.LengthFilter(maxLength))
            setText(current)
            setSelection(text.length)
            addTextChangedListener(object : android.text.TextWatcher {
                override fun beforeTextChanged(s: CharSequence?, st: Int, c: Int, a: Int) = Unit
                override fun onTextChanged(s: CharSequence?, st: Int, b: Int, c: Int) = Unit
                override fun afterTextChanged(s: android.text.Editable?) {
                    val text = s?.toString().orEmpty()
                    runApp { if (::images.isInitialized) images.uploadFolderEditText(text, maxWidth) }
                }
            })
            setOnEditorActionListener { _, _, _ -> onDone(); true }
        }
        window.setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING)
        addContentView(input, android.view.ViewGroup.LayoutParams(1, 1))
        runApp { if (::images.isInitialized) images.uploadFolderEditText(current, maxWidth) }
        showKeyboard(input)
        return input
    }

    private fun showKeyboard(input: android.widget.EditText) {
        input.requestFocus()
        (getSystemService(INPUT_METHOD_SERVICE) as android.view.inputmethod.InputMethodManager)
            .showSoftInput(input, android.view.inputmethod.InputMethodManager.SHOW_IMPLICIT)
    }

    private fun removeInput(input: android.widget.EditText) {
        (getSystemService(INPUT_METHOD_SERVICE) as android.view.inputmethod.InputMethodManager)
            .hideSoftInputFromWindow(input.windowToken, 0)
        (input.parent as? android.view.ViewGroup)?.removeView(input)
    }

    private var textEntry: android.widget.EditText? = null
    private var textEntryResult: ((String?) -> Unit)? = null

    /** Asks for one line of text in the shell's own dialog (Cancel, Paste, OK); null when cancelled. Main thread. */
    protected fun askText(prompt: String, current: String, onResult: (String?) -> Unit) {
        endFolderEdit()
        endTextEntry(null)
        textEntryResult = onResult
        textEntry = hiddenInput(current, TEXT_ENTRY_MAX_LENGTH, 616f) {
            endTextEntry(textEntry?.text?.toString())
            synchronized(nativeBridgeLock) { if (!closed.get()) nativeHomeDialogClose() }
        }
        runApp {
            showHomeDialog(TEXT_ENTRY_ACTION, "", { it.textEntry(prompt) },
                listOf(getString(R.string.native_ui_cancel), getString(android.R.string.paste), getString(R.string.native_ui_ok)))
        }
    }

    private fun textEntryAction(action: String) {
        val input = textEntry ?: return
        when (action) {
            "confirm" -> endTextEntry(input.text.toString())
            "cancel" -> endTextEntry(null)
            "focus" -> showKeyboard(input)
            "paste" -> {
                val clip = (getSystemService(CLIPBOARD_SERVICE) as android.content.ClipboardManager).primaryClip
                val text = clip?.takeIf { it.itemCount > 0 }?.getItemAt(0)?.coerceToText(this)?.toString()?.trim().orEmpty()
                if (text.isNotEmpty()) {
                    input.setText(text)
                    input.setSelection(input.text.length)
                }
            }
        }
    }

    private fun endTextEntry(result: String?) {
        val input = textEntry ?: return
        textEntry = null
        removeInput(input)
        textEntryResult.also { textEntryResult = null }?.invoke(result)
    }

    /** End of editing (Enter / Done, a tap outside the field): kept only when the text changed (FUN_810c5eaa). */
    private fun endFolderEdit() {
        val input = folderEditor ?: return
        folderEditor = null
        val name = input.text.toString().trim()
        removeInput(input)
        if (name != folderEditOriginal) synchronized(nativeBridgeLock) {
            if (!closed.get()) nativeFolderRenamed(folderEditId, name)
        }
        synchronized(nativeBridgeLock) { if (!closed.get()) nativeFolderEditEnded() }
    }

    private fun homeAction(action: String, titleId: String) {
        val name = catalogEntries.firstOrNull { it.id == titleId }?.title ?: titleId
        when (action) {
            "delete" -> {
                val info = titleInformation(titleId)
                val icon = info?.icon?.takeIf(File::isFile)?.let { BitmapFactory.decodeFile(it.path) }
                try {
                    showHomeDialog(action, titleId,
                        { it.confirmation(icon, info?.title ?: name, getString(R.string.native_ui_delete_app_confirm)) },
                        listOf(getString(R.string.native_ui_cancel), getString(R.string.native_ui_ok)))
                } finally { icon?.recycle() }
            }
            "information" -> {
                // The Information page (applauncher template 6677a4d5): the title icon, the rows and a
                // back button, no dialog buttons. Other than the user's games (their row kinds 0..5,
                // shell.elf FUN_810e005c table 815443f0) the firmware lists Name, Parental Controls,
                // Updated, Size and Version (table 81544434, kinds 0, 2..5); a built-in application
                // has its name only.
                val info = titleInformation(titleId)
                val rows = info?.rows ?: systemApplicationRows(name)
                val iconFile = info?.icon ?: File(resourceRoot ?: return, "system-apps/$titleId/icon0.png")
                val icon = iconFile.takeIf(File::isFile)?.let { BitmapFactory.decodeFile(it.path) }
                try {
                    showHomeDialog(action, titleId, { it.information(rows) }, emptyList(), icon)
                } finally { icon?.recycle() }
            }
            "update_history" -> {
                val entries = titleUpdateHistory(titleId)
                showHomeDialog(action, titleId, { text ->
                    text.history(entries, { getString(R.string.native_ui_version_n, it) },
                        getString(R.string.native_ui_no_history))
                }, listOf(getString(R.string.native_ui_ok)))
            }
            "deleted" -> refreshHomeCatalog()
        }
    }

    /** Information rows of a built-in application: the real Vita shows its name only. */
    private fun systemApplicationRows(name: String): List<Pair<String, String>> =
        listOf(getString(R.string.native_ui_info_name) to name)

    /** Quick menu labels (shell.cpp qm_image_*): impose_plugin strings in its text styles. */
    private fun uploadQuickMenuLabels(loader: BundledImages, resources: File) {
        val text = ShellDialogText(resources)
        val rows = listOf(
            46000 to R.string.native_ui_qm_power, 46003 to R.string.native_ui_qm_brightness,
            46004 to R.string.native_ui_qm_network, 46009 to R.string.native_ui_qm_music,
            46011 to R.string.native_ui_qm_disable_mic, 46012 to R.string.native_ui_qm_party_audio,
        )
        val buttons = listOf(46001 to R.string.native_ui_qm_standby, 46002 to R.string.native_ui_qm_power_off)
        // Mobile Network (46007) is removed on systems without a mobile modem, as here.
        val switches = listOf(46005 to R.string.native_ui_qm_flight_mode, 46006 to R.string.native_ui_qm_wifi,
            46008 to R.string.native_ui_qm_bluetooth)
        fun upload(id: Int, bitmap: Bitmap) = try { loader.uploadBitmap(id, bitmap) } finally { bitmap.recycle() }
        rows.forEach { (id, res) -> upload(id, text.quickMenuLabel(getString(res), 24f, 560)) }
        buttons.forEach { (id, res) -> upload(id, text.quickMenuLabel(getString(res), 23f, 260)) }
        switches.forEach { (id, res) -> upload(id, text.quickMenuLabel(getString(res), 16f, 190)) }
        // The gate of a running application (shell.cpp gate_continue_label_id).
        upload(46013, loader.rasterGateStartLabel(getString(R.string.native_ui_continue)))
    }

    /** Uploads the dialog content and button labels, then shows the dialog. Any worker thread. */
    private fun showHomeDialog(action: String, titleId: String, content: (ShellDialogText) -> Bitmap, buttons: List<String>,
        icon: Bitmap? = null, heading: ((ShellDialogText) -> Bitmap)? = null) {
        val resources = resourceRoot ?: return
        val loader = if (::images.isInitialized) images else return
        // Another dialog takes the place of the one that asks for a text.
        if (action != TEXT_ENTRY_ACTION) mainHandler.post { endTextEntry(null) }
        val text = ShellDialogText(resources)
        val body = content(text)
        try {
            loader.uploadBitmap(HOME_DIALOG_CONTENT_IMAGE, body)
            if (action == "information") {
                val raster = text.informationIcon(icon)
                try { loader.uploadBitmap(HOME_DIALOG_ICON_IMAGE, raster) } finally { raster.recycle() }
            }
            heading?.invoke(text)?.let { raster ->
                try { loader.uploadBitmap(HOME_DIALOG_ICON_IMAGE, raster) } finally { raster.recycle() }
            }
            buttons.forEachIndexed { index, label ->
                val bitmap = if (buttons.size > 2) text.buttonLabel(label, 200) else text.buttonLabel(label)
                try { loader.uploadBitmap(if (index < 2) HOME_DIALOG_BUTTON_IMAGE + index else HOME_DIALOG_THIRD_BUTTON_IMAGE, bitmap) } finally { bitmap.recycle() }
            }
            synchronized(nativeBridgeLock) {
                if (!closed.get()) nativeHomeDialog(action, titleId, body.width, body.height, buttons.size)
            }
        } finally { body.recycle() }
    }

    @Suppress("unused")
    fun onNativeTransferAction(key: String, action: String) {
        mainHandler.post {
            if (closed.get() || isFinishing) return@post
            when (action) {
                "cancel" -> onTransferCancel(key)
                "dismiss" -> onTransferDismiss(key)
                "retry" -> onTransferRetry(key)
            }
        }
    }

    private fun transferStatus(phase: ShellTransfer.Phase): Int = when (phase) {
        ShellTransfer.Phase.QUEUED -> R.string.native_ui_notif_waiting_download
        ShellTransfer.Phase.DOWNLOADING -> R.string.native_ui_notif_downloading
        ShellTransfer.Phase.PAUSED -> R.string.native_ui_notif_paused
        ShellTransfer.Phase.DOWNLOAD_FAILED -> R.string.native_ui_notif_download_failed
        ShellTransfer.Phase.DOWNLOADED -> R.string.native_ui_notif_waiting_install
        ShellTransfer.Phase.INSTALLING -> R.string.native_ui_notif_installing
        ShellTransfer.Phase.INSTALLED -> R.string.native_ui_notif_installed
        ShellTransfer.Phase.INSTALL_FAILED -> R.string.native_ui_notif_install_failed
    }

    /** The words of [ShellTransferText.agoText], or the date and time in the chosen format. */
    private fun transferTime(timeMs: Long): String {
        val text = ShellTransferText.agoText(System.currentTimeMillis(), timeMs) { getString(it) } ?: return ""
        return text.ifEmpty {
            java.text.SimpleDateFormat(
                when (systemSettings.dateFormat) { 1 -> "dd/MM/yyyy"; 2 -> "MM/dd/yyyy"; else -> "yyyy/MM/dd" } +
                    if (systemSettings.timeFormat == 0) " h:mm a" else " HH:mm", java.util.Locale.ROOT).format(java.util.Date(timeMs))
        }
    }

    /** Rasters the entry texts, hands the list to native and keeps Home in step. Worker thread. */
    private fun publishTransfers() {
        if (!ready || !::images.isInitialized) return
        val loader = images
        val resources = resourceRoot ?: return
        val list = transfers
        val text = transferText ?: ShellTransferText(resources).also { transferText = it }
        if (!transferPromptsUploaded) {
            listOf(
                TRANSFER_QUESTION_IMAGE to text.question(getString(R.string.native_ui_notif_cancel_download)),
                TRANSFER_YES_IMAGE to text.label(getString(R.string.native_ui_yes)),
                TRANSFER_NO_IMAGE to text.label(getString(R.string.native_ui_no)),
                TRANSFER_CLEAR_IMAGE to text.label(getString(R.string.native_ui_clear_all), ShellTransferText.CLEAR_BUTTON_WIDTH),
            ).forEach { (id, bitmap) -> try { loader.uploadBitmap(id, bitmap) } finally { bitmap.recycle() } }
            transferPromptsUploaded = true
        }
        val textIds = IntArray(list.size) { index ->
            val transfer = list[index]
            val title = transfer.title.ifBlank { transfer.titleId }.ifBlank { transfer.contentId }
            val status = getString(if (transfer.unsupported) R.string.native_ui_notif_unsupported else transferStatus(transfer.phase))
            // Downloads: "done / total" (PROVISIONAL, no firmware size format) and the firmware's
            // "%1 Minutes Left" / "%1 Seconds Left". No speed: the firmware shows none.
            val downloading = transfer.phase == ShellTransfer.Phase.DOWNLOADING ||
                transfer.phase == ShellTransfer.Phase.PAUSED
            val size = if (!downloading) "" else {
                val done = android.text.format.Formatter.formatShortFileSize(this, maxOf(transfer.bytesDone, 0L))
                if (transfer.bytesTotal > 0) getString(R.string.native_ui_notif_size_progress, done,
                    android.text.format.Formatter.formatShortFileSize(this, transfer.bytesTotal)) else done
            }
            val left = if (transfer.phase != ShellTransfer.Phase.DOWNLOADING) null
                else ShellTransferText.timeLeft(transfer.etaSeconds)
            val timeLeft = left?.let { (value, minutes) ->
                getString(if (minutes) R.string.native_ui_notif_minutes_left else R.string.native_ui_notif_seconds_left,
                    value.coerceAtMost(Int.MAX_VALUE.toLong()).toInt())
            } ?: if (transfer.active) "" else transferTime(transfer.timeMs)
            val signature = listOf(title, status, size, timeLeft).joinToString("\u0000")
            val id = TRANSFER_TEXT_IMAGE_BASE + index
            if (transferTextSignatures[index] != signature) {
                val bitmap = text.entry(title, status, size, timeLeft)
                try { loader.uploadBitmap(id, bitmap) } finally { bitmap.recycle() }
                transferTextSignatures[index] = signature
            }
            id
        }
        val iconIds = IntArray(list.size) { index ->
            val path = list[index].iconPath
            val id = TRANSFER_ICON_IMAGE_BASE + index
            if (path.isBlank()) {
                transferIconPaths.remove(index)
                return@IntArray 0
            }
            if (transferIconPaths[index] != path) {
                val bitmap = decodeFile(File(path)) ?: return@IntArray 0
                try { loader.uploadBitmap(id, bitmap) } finally { bitmap.recycle() }
                transferIconPaths[index] = path
            }
            id
        }
        synchronized(nativeBridgeLock) {
            if (closed.get()) return
            nativeTransfers(
                list.map { it.key }.toTypedArray(), list.map { it.titleId }.toTypedArray(),
                list.map { it.phase.ordinal }.toIntArray(), list.map { it.bytesDone }.toLongArray(),
                list.map { it.bytesTotal }.toLongArray(), list.map { it.installPercent }.toIntArray(), textIds,
                iconIds, list.map { it.retryable }.toBooleanArray(),
            )
        }
        // Bubbles of titles in progress come and go with the catalog; an install not seen finished
        // before (also one that completed while the shell was in the background) rescans it.
        val bubbles = list.filter { it.active && it.titleId.isNotBlank() }
            .distinctBy { it.titleId }.associate { it.titleId to it.iconPath }
        val installed = list.any { transfer ->
            transfer.phase == ShellTransfer.Phase.INSTALLED &&
                publishedTransferPhases[transfer.key] != ShellTransfer.Phase.INSTALLED
        }
        publishedTransferPhases = list.associate { it.key to it.phase }
        if (bubbles != publishedTransferBubbles || installed) {
            publishedTransferBubbles = bubbles
            refreshHomeCatalog()
        }
    }

    @Deprecated("NativeActivity has no activity result registry")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: android.content.Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == REQUEST_PASSCODE_RESET) {
            if (resultCode == RESULT_OK) { shellSettings.passcode.clear(); applyPasscodeLock() }
            return
        }
        picking = false
        if (requestCode == REQUEST_DOCUMENT) {
            val callback = documentPicked
            documentPicked = null
            callback?.invoke(data?.data?.takeIf { resultCode == RESULT_OK })
            return
        }
        val uri = data?.data ?: return
        if (resultCode != RESULT_OK) return
        runApp {
            when (requestCode) {
                REQUEST_THEME -> shellThemes.import(uri).also { shellThemes.activeTheme = it.id }
                REQUEST_HOME_PHOTO -> setPageBackground(backgroundPage, uri)
                REQUEST_START_PHOTO -> shellThemes.savePhoto(uri, shellThemes.startPhoto)
            }
            applyTheme()
            if (activeApp == SettingsApp.TITLE_ID) settingsApp.refresh()
        }
    }

    /** Version shown in Settings > System > System Information. */
    protected open val applicationVersion: String
        get() = runCatching { packageManager.getPackageInfo(packageName, 0).versionName }.getOrNull().orEmpty()

    protected val shellSettings by lazy { ShellSettings(this) }

    // ---- System settings shared with the games (language, date and time format).

    /** The stored system settings. The host keeps them with the emulator's; this default is the shell's own. */
    protected open fun loadSystemSettings(): ShellSystemSettings {
        val prefs = getSharedPreferences("native_shell_system", MODE_PRIVATE)
        val device = deviceSystemSettings()
        return ShellSystemSettings(prefs.getInt("language", device.language),
            prefs.getInt("date_format", device.dateFormat), prefs.getInt("time_format", device.timeFormat))
    }

    protected open fun saveSystemSettings(settings: ShellSystemSettings) {
        getSharedPreferences("native_shell_system", MODE_PRIVATE).edit().putInt("language", settings.language)
            .putInt("date_format", settings.dateFormat).putInt("time_format", settings.timeFormat).apply()
    }

    /** What the system settings start from: the Android language (English when the Vita lacks it) and formats. */
    protected fun deviceSystemSettings(): ShellSystemSettings {
        val order = DateFormat.getDateFormatOrder(this)
        return ShellSystemSettings(com.sbro.emucorev.nativeui.VitaLanguage.forLocale(java.util.Locale.getDefault()),
            when (order.firstOrNull()) { 'y' -> 0; 'd' -> 1; else -> 2 }, if (DateFormat.is24HourFormat(this)) 1 else 0)
    }

    @Volatile private var systemSettingsCache: ShellSystemSettings? = null
    private val systemSettings: ShellSystemSettings
        get() = systemSettingsCache ?: loadSystemSettings().also { systemSettingsCache = it }

    /** Version of the installed system software (Settings > System > System Information), null if unknown. */
    protected open val systemSoftwareVersion: String? get() = null

    /** Intellectual Property Notices: (title, text) of the notices this application carries. */
    protected open fun notices(): List<Pair<String, String>> = emptyList()

    /** True when [systemUpdate] can install a system software update file. */
    protected open val systemUpdateAvailable: Boolean get() = false

    /** Settings > System Update: install an update file (the host's firmware installer). */
    protected open fun systemUpdate(host: ShellAppHost) = Unit

    // ---- Error History: launch errors, newest first (console_info id_error_history keeps ten).
    private val errorPrefs by lazy { getSharedPreferences("native_shell_errors", MODE_PRIVATE) }

    /** What the device itself is connected with, for Settings > Network. */
    private fun deviceConnection(): ShellConnection {
        val manager = getSystemService(android.net.ConnectivityManager::class.java)
        val network = manager?.activeNetwork
        val abilities = network?.let(manager::getNetworkCapabilities)
        val link = network?.let(manager::getLinkProperties)
        if (abilities == null) return ShellConnection(ShellConnection.Kind.NONE, null, null, null, emptyList(), false)
        val kind = when {
            abilities.hasTransport(android.net.NetworkCapabilities.TRANSPORT_WIFI) -> ShellConnection.Kind.WIFI
            abilities.hasTransport(android.net.NetworkCapabilities.TRANSPORT_CELLULAR) -> ShellConnection.Kind.MOBILE
            else -> ShellConnection.Kind.LAN
        }
        // -100 dBm and less is nothing, -55 dBm and more is everything (the scale of Android's own Wi-Fi levels).
        val signal = abilities.signalStrength.takeIf { kind == ShellConnection.Kind.WIFI && it in -127..0 }
            ?.let { ((it + 100) * 100 / 45).coerceIn(0, 100) }
        val address = link?.linkAddresses?.map { it.address }?.let { all ->
            all.firstOrNull { it is java.net.Inet4Address } ?: all.firstOrNull { !it.isLinkLocalAddress }
        }?.hostAddress
        val gateway = link?.routes?.firstOrNull { it.isDefaultRoute && it.gateway is java.net.Inet4Address }?.gateway?.hostAddress
        return ShellConnection(kind, signal, address, gateway,
            link?.dnsServers.orEmpty().sortedBy { it !is java.net.Inet4Address }.mapNotNull { it.hostAddress },
            abilities.hasCapability(android.net.NetworkCapabilities.NET_CAPABILITY_VALIDATED))
    }

    private fun errorSeen(error: ShellError) = synchronized(errorPrefs) {
        val list = runCatching { org.json.JSONArray(errorPrefs.getString("errors", "[]")) }.getOrNull() ?: return@synchronized
        for (i in 0 until list.length()) list.optJSONObject(i)?.takeIf { it.optLong("time") == error.epochMillis }?.put("seen", true)
        errorPrefs.edit().putString("errors", list.toString()).apply()
    }

    /** Records a launch error for Settings > System > Error History. Any thread. */
    protected fun recordError(titleId: String, title: String, message: String) = synchronized(errorPrefs) {
        val list = runCatching { org.json.JSONArray(errorPrefs.getString("errors", "[]")) }.getOrDefault(org.json.JSONArray())
        val next = org.json.JSONArray().put(org.json.JSONObject().put("time", System.currentTimeMillis())
            .put("titleId", titleId).put("title", title).put("message", message))
        for (i in 0 until minOf(list.length(), MAX_ERRORS - 1)) next.put(list.get(i))
        errorPrefs.edit().putString("errors", next.toString()).apply()
    }

    private fun errorHistory(): List<ShellError> = synchronized(errorPrefs) {
        val list = runCatching { org.json.JSONArray(errorPrefs.getString("errors", "[]")) }.getOrNull()
            ?: return emptyList()
        (0 until list.length()).mapNotNull { i -> list.optJSONObject(i) }.map {
            ShellError(it.optLong("time"), it.optString("titleId"), it.optString("title"), it.optString("message"), it.optBoolean("seen"))
        }
    }

    // ---- Brightness / screensaver (Sound & Display).

    private fun applyWindowBrightness() {
        mainHandler.post {
            if (closed.get() || isFinishing) return@post
            val level = shellSettings.brightness
            window.attributes = window.attributes.apply {
                screenBrightness = when {
                    screensaverActive -> SCREENSAVER_BRIGHTNESS
                    level >= 0f -> level.coerceIn(0.01f, 1f)
                    else -> WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE
                }
            }
        }
    }

    private var screensaverActive = false
    private var resumedAt = 0L

    /**
     * Start Screensaver (dimming_interval): after that long without input the screen dims until the
     * next input. The dimmed level is PROVISIONAL (the firmware's dimming is not recovered).
     */
    private val screensaverTick = object : Runnable {
        override fun run() {
            if (!resumed || closed.get()) return
            val interval = shellSettings.screensaver * 1000L
            val last = synchronized(nativeBridgeLock) { if (closed.get()) 0L else nativeLastInputUptime() }
            val idle = android.os.SystemClock.uptimeMillis() - maxOf(last, resumedAt)
            val dim = interval > 0 && idle >= interval
            if (dim != screensaverActive) { screensaverActive = dim; applyWindowBrightness() }
            mainHandler.postDelayed(this, if (dim) SCREENSAVER_WAKE_POLL_MS else SCREENSAVER_POLL_MS)
        }
    }

    /** Show battery percentage: draws or removes the status bar level text (main thread). */
    private fun applyBatteryPercentText() {
        val show = shellSettings.showBatteryPercent
        synchronized(nativeBridgeLock) { if (!closed.get()) nativeSetBatteryPercent(show) }
        if (show) lastStatus?.let { images.updateBatteryPercent(it.batteryPercent) }
    }

    private fun applyNotificationAlerts() {
        synchronized(nativeBridgeLock) {
            if (!closed.get()) nativeSetNotificationAlerts(shellSettings.notificationAlerts && shellSettings.downloadShow)
        }
    }

    // ---- Home page backgrounds: "B <page> <file>" lines of the Home layout file (native ignores them).
    private val layoutFile get() = File(noBackupFilesDir, "home-layout.txt")
    private val layoutLock = Any()
    @Volatile private var pageBackgrounds: Map<Int, String> = emptyMap()
    @Volatile private var backgroundPage = 0

    private fun readPageBackgrounds(text: String): Map<Int, String> = text.lineSequence()
        .map { it.trim().split(' ') }
        .filter { it.size == 3 && it[0] == "B" }
        .mapNotNull { parts -> parts[1].toIntOrNull()?.takeIf { it in 0 until MAX_HOME_PAGES }?.let { it to parts[2] } }
        .filter { (_, name) -> name.isNotBlank() && '/' !in name && '\\' !in name }
        .toMap()

    /** Writes the layout (native "P" lines) with the page backgrounds. */
    private fun writeLayout(layout: String) {
        synchronized(layoutLock) {
            try {
                val body = layout.lineSequence().filter { it.isNotBlank() && !it.startsWith("B ") }.joinToString("\n")
                val backgrounds = pageBackgrounds.toSortedMap().entries.joinToString("") { (page, name) -> "\nB $page $name" }
                val tmp = File(noBackupFilesDir, "home-layout.txt.tmp")
                tmp.writeText(body + backgrounds + "\n")
                if (!tmp.renameTo(layoutFile)) { layoutFile.delete(); tmp.renameTo(layoutFile) }
            } catch (error: Exception) {
                Log.w(TAG, "Could not persist home layout", error)
            }
        }
    }

    private fun storedLayout(): String = runCatching { layoutFile.takeIf(File::isFile)?.readText() }.getOrNull().orEmpty()

    /** The former single Home photo becomes the background of every page, once. Worker thread. */
    private fun migrateHomePhoto() {
        val prefs = getSharedPreferences("native_shell_settings", MODE_PRIVATE)
        if (prefs.getBoolean("home_photo_migrated", false)) return
        if (shellThemes.homePhoto.isFile && pageBackgrounds.isEmpty()) {
            val layout = storedLayout()
            val pages = layout.lineSequence().map { it.trim().split(' ') }
                .filter { it.size > 2 && it[0] == "P" }.mapNotNull { it[1].toIntOrNull() }.maxOrNull() ?: 0
            pageBackgrounds = (0..pages.coerceIn(0, MAX_HOME_PAGES - 1)).associateWith { shellThemes.homePhoto.name }
            writeLayout(layout)
        }
        prefs.edit().putBoolean("home_photo_migrated", true).apply()
    }

    /** A picked image becomes the background of [page]. Worker thread. */
    private fun setPageBackground(page: Int, uri: android.net.Uri) {
        val name = "home-page-$page-${System.currentTimeMillis()}.img"
        shellThemes.savePhoto(uri, shellThemes.pageBackground(name))
        val previous = pageBackgrounds[page]
        pageBackgrounds = pageBackgrounds + (page to name)
        writeLayout(storedLayout())
        deleteUnusedBackground(previous)
    }

    /** A wave of the background list becomes the background of [page]; empty = the theme's own again. Worker thread. */
    private fun setPageWave(page: Int, effect: String) {
        val previous = pageBackgrounds[page]
        val next = if (effect.isEmpty()) null else WAVE_BACKGROUND + effect
        if (previous == next) return
        pageBackgrounds = if (next == null) pageBackgrounds - page else pageBackgrounds + (page to next)
        writeLayout(storedLayout())
        deleteUnusedBackground(previous)
    }

    /** A file no page uses any more goes (the migrated photo is shared by several pages). */
    private fun deleteUnusedBackground(name: String?) {
        if (name == null || name.startsWith(WAVE_BACKGROUND) || name in pageBackgrounds.values) return
        shellThemes.pageBackground(name).delete()
    }

    /** Larger Text / Bold Text for the text the shell draws; titles and labels are drawn again. */
    private fun applyTextOptions() {
        ShellTextOptions.larger = shellSettings.largerText
        ShellTextOptions.bold = shellSettings.boldText
        if (activeApp == SettingsApp.TITLE_ID) settingsApp.refresh()
    }

    /**
     * Applying a theme gives every page the theme's background again: shell.elf theme_apply
     * (FUN_810a8590) -> FUN_810af256 builds the per-page background list of the theme
     * (DAT_8154426c) -> FUN_810b1302 sets it on every page (FUN_810d274c). Worker thread.
     */
    private fun clearPageBackgrounds() {
        val names = pageBackgrounds.values.toSet()
        if (names.isEmpty()) return
        pageBackgrounds = emptyMap()
        writeLayout(storedLayout())
        names.forEach(::deleteUnusedBackground)
    }

    private val settingsActions = object : SettingsActions {
        override val settings get() = shellSettings
        override fun applyDisplayArea(mode: Int) = nativeSetDisplayArea(mode)
        override fun applyClock() { mainHandler.post { deviceStatus.stop(); startStatusIfResumed() } }
        override fun exitMode() { requestExit() }
        override val customThemes get() = shellThemes.installed()
        override val activeCustomTheme get() = shellThemes.activeTheme
        override fun selectWaveTheme(name: String) {
            shellSettings.waveTheme = name
            shellThemes.activeTheme = null
            clearPageBackgrounds()
            nativeSetWaveTheme(name)
            applyTheme()
        }
        override fun selectCustomTheme(id: String) {
            shellThemes.activeTheme = id
            clearPageBackgrounds()
            applyTheme()
        }
        override fun installTheme() = pick(REQUEST_THEME, "application/zip")
        override fun deleteTheme(id: String) { stopMusic(); shellThemes.delete(id); applyTheme() }
        override fun waveTile(name: String) = nativeWaveTile(name).takeIf { it >= 0 }
            ?.let { (it shr 32).toInt() or OPAQUE to (it.toInt() or OPAQUE) }
        override val defaultThemePicture get() =
            firmwareRoot()?.let { File(it, "vs0/data/internal/theme/theme_defaultImage.png") }
        override val startPhoto get() = shellThemes.startPhoto
        override val hasStartPhoto get() = shellThemes.startPhoto.isFile
        override fun pickStartPhoto() = pick(REQUEST_START_PHOTO, "image/*")
        override fun clearStartPhoto() { shellThemes.startPhoto.delete(); applyTheme() }
        override fun enterHomeEditMode() {
            activeApp = null
            synchronized(nativeBridgeLock) { if (!closed.get()) nativeEnterHomeEditMode() }
        }
        override fun applyMusic() = applyTheme()
        override var system: ShellSystemSettings
            get() = systemSettings
            set(value) { systemSettingsCache = value; saveSystemSettings(value) }
        override fun applyLanguage() = applySystemLanguage()
        override fun applyBrightness() {
            applyWindowBrightness()
            mainHandler.post { if (resumed) publishQuickMenuValues() }
        }
        override val deviceBrightness: Float get() = runCatching {
            android.provider.Settings.System.getInt(contentResolver, android.provider.Settings.System.SCREEN_BRIGHTNESS) / 255f
        }.getOrDefault(0.5f)
        override fun applyNotifications() = applyNotificationAlerts()
        // start() on a running source publishes its state again, with the new flight mode.
        override fun applyFlightMode() { mainHandler.post { startStatusIfResumed() } }
        override fun applyBatteryPercent() { mainHandler.post { applyBatteryPercentText() } }
        override fun applyText() = applyTextOptions()
        override val systemSoftwareVersion get() = this@NativeShellActivity.systemSoftwareVersion
        override val memoryCard: Pair<Long, Long>? get() = firmwareRoot()?.let { root ->
            runCatching { android.os.StatFs(root.path).let { it.availableBytes to it.totalBytes } }.getOrNull()
        }
        override val errorHistory get() = this@NativeShellActivity.errorHistory()
        override fun errorSeen(error: ShellError) = this@NativeShellActivity.errorSeen(error)
        override val connection get() = deviceConnection()
        override val notices get() = this@NativeShellActivity.notices()
        override val systemUpdateAvailable get() = this@NativeShellActivity.systemUpdateAvailable
        override fun systemUpdate() = this@NativeShellActivity.systemUpdate(appHost)
        override fun askPasscode(change: Boolean, done: () -> Unit) = startPasscode(when {
            change -> PasscodeFlow.Purpose.CHANGE
            shellSettings.passcode.isSet -> PasscodeFlow.Purpose.ENTER
            else -> PasscodeFlow.Purpose.SET
        }, done)
        override fun applyPasscode() = applyPasscodeLock()
        override fun restoreSettings() {
            shellSettings.restore()
            applyPasscodeLock()
            shellThemes.activeTheme = null
            shellThemes.startPhoto.delete()
            clearPageBackgrounds()
            val restored = deviceSystemSettings()
            val languageChanged = restored.language != systemSettings.language
            system = restored
            nativeSetDisplayArea(shellSettings.displayArea)
            nativeSetWaveTheme(shellSettings.waveTheme)
            applyTheme()
            applyBrightness()
            applyNotificationAlerts()
            applyTextOptions()
            applyClock()
            if (languageChanged) applySystemLanguage()
        }
    }

    /**
     * The system language changed: bubble titles (param.sfo TITLE_xx) and LiveArea items follow it
     * without a restart; open LiveAreas are decoded again. Worker thread.
     */
    private fun applySystemLanguage() {
        com.sbro.emucorev.nativeui.VitaLanguage.system = systemSettings.language
        val open = requestedLiveAreas.toList()
        requestedLiveAreas.clear()
        refreshHomeCatalog()
        runApp {
            val loader = if (::images.isInitialized) images else return@runApp
        val root = resourceRoot ?: return@runApp
            open.forEach { title -> if (deliverLiveArea(loader, title)) requestedLiveAreas.add(title) }
        }
    }

    private val apps by lazy { shellApps().associateBy { it.titleId } }
    @Volatile private var resourceRoot: File? = null
    private val textureCache = HashMap<Int, Bitmap>()
    private val uploadedAppTextures = HashSet<Int>()
    /** Image banks of the application's page stack, the page in front last: the page behind it stays visible. */
    private val pageBanks = ArrayList<Int>()
    /** Bank of the page that was left or replaced last: it may still be fading out. */
    private var retiredBank = -1
    /** Application currently shown full screen, if any. */
    @Volatile private var activeApp: String? = null

    private val appHost = object : ShellAppHost {
        override val resources: File get() = requireNotNull(resourceRoot) { "Shell resources are not ready" }
        override fun string(id: Int): String = getString(id)
        override fun formatSize(bytes: Long): String = android.text.format.Formatter.formatShortFileSize(this@NativeShellActivity, bytes)
        override fun playSound(id: Int) { soundBank?.play(id) }
        override fun texture(id: Int): Bitmap? = synchronized(textureCache) {
            textureCache[id] ?: appTexturePath(id)?.let { File(resources, it) }?.let(::decodeFile)
                ?.also { textureCache[id] = it }
        }
        override fun close() {
            activeApp = null
            synchronized(nativeBridgeLock) { if (!closed.get()) nativeAppClose() }
        }
        override fun show(page: ShellPage, transition: ShellTransition) {
            activeApp = page.app
            publishAppPage(page, transition)
        }
        override fun help(title: String, text: String) =
            showHomeDialog("help", "", { it.helpText(text) }, emptyList(), heading = { it.helpTitle(title) })
        override fun popup(labels: List<String>, row: Int, minWidth: Float, focus: Int) {
            val loader = if (::images.isInitialized) images else return
            val ids = labels.take(APP_POPUP_MAX).mapIndexed { index, label ->
                val bitmap = loader.rasterOptionLabel(label)
                try { loader.uploadBitmap(APP_POPUP_IMAGE_BASE + index, bitmap) } finally { bitmap.recycle() }
                APP_POPUP_IMAGE_BASE + index
            }
            synchronized(nativeBridgeLock) { if (!closed.get()) nativeAppPopup(ids.toIntArray(), row, minWidth, focus) }
        }
    }

    private fun appTexturePath(id: Int): String? =
        TrophyCollectionApp.TEXTURES[id] ?: SettingsApp.TEXTURES[id] ?: QuickSavesApp.TEXTURES[id]
            ?: apps.values.firstNotNullOfOrNull { it.textures[id] }

    /** Uploads a page's rasters into a rotating id bank and hands it to native. */
    private fun publishAppPage(page: ShellPage, transition: ShellTransition) {
        val loader = if (::images.isInitialized) images else return
        val base = APP_IMAGE_BASE + pageBank(transition) * APP_IMAGE_BANK
        val textures = listOf(page.background) + page.rows.flatMap { listOf(it.plate, it.glow) } +
            if (page.rows.any { it.help > 0f }) listOf(SettingsApp.HELP_GLOW) else emptyList()
        textures.forEach { id ->
            if (id != 0 && uploadedAppTextures.add(id)) appTexturePath(id)?.let { loader.loadTexture(id, it) }
        }
        val headerId = page.header?.let { loader.uploadBitmap(base, it); base } ?: 0
        val n = page.rows.size.coerceAtMost(APP_IMAGE_BANK - 1)
        val imageIds = IntArray(n)
        val geometry = FloatArray(n * ROW_GEOMETRY)
        page.rows.take(n).forEachIndexed { i, row ->
            row.bitmap?.let { loader.uploadBitmap(base + 1 + i, it); imageIds[i] = base + 1 + i }
            geometry[i * ROW_GEOMETRY] = row.x; geometry[i * ROW_GEOMETRY + 1] = row.width; geometry[i * ROW_GEOMETRY + 2] = row.height
            geometry[i * ROW_GEOMETRY + 3] = row.bitmap?.width?.toFloat() ?: 0f
            geometry[i * ROW_GEOMETRY + 4] = row.bitmap?.height?.toFloat() ?: 0f
            geometry[i * ROW_GEOMETRY + 5] = row.slider
            geometry[i * ROW_GEOMETRY + 6] = row.help
            geometry[i * ROW_GEOMETRY + 7] = if (row.sameLine) 1f else 0f
            row.focusRect?.copyInto(geometry, i * ROW_GEOMETRY + 8)
            geometry[i * ROW_GEOMETRY + 12] = if (row.checked) 1f else 0f
        }
        page.header?.recycle()
        page.rows.forEach { it.bitmap?.recycle() }
        synchronized(nativeBridgeLock) {
            if (closed.get()) return
            nativeAppPage(page.app, page.key, transition.code, page.background, headerId, page.headerRect,
                page.listRect, imageIds, IntArray(n) { page.rows[it].plate }, IntArray(n) { page.rows[it].glow },
                geometry, BooleanArray(n) { page.rows[it].selectable }, page.focus, page.options, page.cornerColor)
        }
    }

    /** A bank no visible page uses, recorded in [pageBanks] the way the native page stack takes the page. */
    private fun pageBank(transition: ShellTransition): Int {
        val bank = generateSequence(0) { it + 1 }.first { it !in pageBanks && it != retiredBank }
        when (transition) {
            ShellTransition.OPEN, ShellTransition.RESTORE -> { retiredBank = pageBanks.lastOrNull() ?: -1; pageBanks.clear() }
            ShellTransition.PUSH -> Unit
            ShellTransition.POP -> {
                if (pageBanks.size > 1) retiredBank = pageBanks.removeAt(pageBanks.lastIndex)
                pageBanks.removeLastOrNull()
            }
            else -> retiredBank = pageBanks.removeLastOrNull() ?: -1
        }
        pageBanks.add(bank)
        return bank
    }

    private fun runApp(block: () -> Unit) {
        // Native callbacks can still arrive while the Activity is being destroyed.
        if (closed.get()) return
        val _ = runCatching {
            startupExecutor.execute {
                runCatching(block).onFailure { Log.w(TAG, "Shell application failed", it) }
            }
        }
    }

    @Suppress("unused")
    fun onNativeAppRow(app: String, key: Int, row: Int) {
        val target = apps[app] ?: return
        runApp { target.onRow(appHost, key, row) }
    }

    @Suppress("unused")
    fun onNativeAppBack(app: String, key: Int) {
        val target = apps[app] ?: return
        runApp { target.onBack(appHost, key) }
    }

    /** Scene to settle on when the Activity starts without an explicit request. */
    protected open val defaultScene: Int get() = 2
    private var backCallback: OnBackInvokedCallback? = null

    private external fun nativeStatus(
        battery: Int, charging: Boolean, powerSource: Int,
        wifi: Int, connected: Boolean, rssi: Int, bluetooth: Int,
        minute: Long, zone: String, clock24: Boolean, muted: Boolean, flightMode: Boolean,
    )

    override fun onCreate(state: Bundle?) {
        val sceneArgument = intent.extras?.get("scene")
        val sceneExtra = sceneArgument as? String
        val sceneInt = sceneArgument as? Int ?: -1
        requestedScene = when {
            sceneExtra == "busy" || sceneInt == 1 -> 1
            sceneExtra == "shell" || sceneInt == 0 -> 0
            sceneExtra == "lock" || sceneInt == 2 -> 2
            sceneExtra == "home" || sceneInt == 3 -> 3
            sceneExtra == "wave" || sceneInt == 4 -> 4
            else -> defaultScene // Cold launch settles on the Lock scene with Home ready behind it.
        }
        val waveTheme = intent.getStringExtra("wave_theme") ?: "effects_default_0512_01"
        // The busy animation runs while the pack is prepared; its dot is generated
        // here (the firmware's own image is only available from the built pack).
        val startupRoot = File(noBackupFilesDir, "native-ui-startup").apply {
            check(isDirectory || mkdirs()) { "Cannot create startup resource directory" }
        }
        nativeSetWaveTheme(intent.getStringExtra("wave_theme") ?: shellSettings.waveTheme)
        nativeSetDisplayArea(shellSettings.displayArea)
        // One system language for titles, LiveAreas and the games: set before any title is loaded.
        com.sbro.emucorev.nativeui.VitaLanguage.system = systemSettings.language
        pageBackgrounds = readPageBackgrounds(storedLayout())
        nativeSetNotificationAlerts(shellSettings.notificationAlerts && shellSettings.downloadShow)
        nativeSetBatteryPercent(shellSettings.showBatteryPercent)
        nativeSetRemoteMode(remoteOnly)
        applyPasscodeLock()
        ShellTextOptions.larger = shellSettings.largerText
        ShellTextOptions.bold = shellSettings.boldText
        nativeSetDefaultFolderTitle(getString(R.string.native_ui_new_folder))
        nativeResourceRoot(startupRoot.absolutePath)
        nativePreviewScene(if (requestedScene == 4) 4 else 1)
        nativePreviewLoading(requestedScene != 1 && requestedScene != 4)
        if (sceneArgument == null) {
            // No explicit scene: a stored session means the shell is coming back (after a game, or after
            // its process was killed) and returns unlocked where the user was; otherwise the lock screen.
            sessionStore.load()?.let { stored ->
                restoredTitles = ShellSessionStore.openTitles(stored)
                restoredApp = ShellSessionStore.openApp(stored)
                nativeRestoreSession(stored)
            }
        }
        super.onCreate(state)
        window.attributes = window.attributes.apply {
            // Draw edge to edge; the native canvas keeps chrome inside the
            // reported cutout/rounded-corner safe area itself.
            layoutInDisplayCutoutMode = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
            else WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
            preferredRefreshRate = 60f
        }
        window.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_FULLSCREEN or
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE
        window.decorView.setOnApplyWindowInsetsListener { view, insets ->
            publishSafeArea(insets)
            view.onApplyWindowInsets(insets)
        }
        deviceStatus = DeviceStatusSource(this)
        startupImages = BundledImages(startupRoot, ::uploadImage)
        val busy = BundledImages.placeholderBusyDot()
        try { startupImages.loadBusyImage(busy) } finally { busy.recycle() }
        if (requestedScene == 1 || requestedScene == 4) {
            images = startupImages
            ready = true
        } else {
            startupTask = startupExecutor.submit { preparePreview() }
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            val callback = OnBackInvokedCallback {
                if (!closed.get() && ::images.isInitialized) nativeBackRequested()
            }
            backCallback = callback
            onBackInvokedDispatcher.registerOnBackInvokedCallback(
                OnBackInvokedDispatcher.PRIORITY_DEFAULT, callback,
            )
        }
    }

    private fun preparePreview() {
        var loader: BundledImages? = null
        var handedOff = false
        try {
            // Builds the pack from the installed firmware on first use (no-op when ready).
            val resources = FirmwarePack.prepare(this, checkNotNull(firmwareRoot()) { "Firmware location is unknown" })
            if (Thread.currentThread().isInterrupted || closed.get()) return
            synchronized(nativeBridgeLock) {
                if (closed.get()) return
                nativeResourceRoot(resources.absolutePath)
            }
            resourceRoot = resources
            val localLoader = BundledImages(resources, ::uploadImage)
            localLoader.liveAreaFallbackTexts = mapOf("User's Guide" to getString(R.string.native_ui_users_guide))
            localLoader.homeOptionLabels = mapOf(
                BundledImages.FOLDER_LABEL_IMAGE to getString(R.string.native_ui_new_folder),
                BundledImages.INDEX_HOME_TITLE_IMAGE to getString(R.string.native_ui_home_page),
                BundledImages.EDIT_CREATE_FOLDER_LABEL to getString(R.string.native_ui_create_folder),
                BundledImages.EDIT_DELETE_LABEL to getString(R.string.native_ui_set_delete),
                BundledImages.EDIT_UPDATE_HISTORY_LABEL to getString(R.string.native_ui_update_history),
                BundledImages.EDIT_INFORMATION_LABEL to getString(R.string.native_ui_information),
            )
            loader = localLoader
            uploadQuickMenuLabels(localLoader, resources)
            when (requestedScene) {
                2 -> localLoader.loadLockImages(catalogSources(resources)) {
                    publishHomeCatalog(it, localLoader)
                }
                3 -> {
                    localLoader.loadShellImages()
                    localLoader.loadHomeImages(catalogSources(resources)) {
                        publishHomeCatalog(it, localLoader)
                    }
                }
                else -> localLoader.loadShellImages()
            }
            val seedClock = DeviceStatusSource.Snapshot(
                batteryPercent = 100,
                charging = false,
                powerSource = 0,
                wifiEnabled = DeviceStatusSource.UNKNOWN,
                wifiConnected = false,
                wifiRssi = Int.MIN_VALUE,
                bluetoothEnabled = DeviceStatusSource.UNKNOWN,
                epochMinute = System.currentTimeMillis() / 60000L,
                timeZoneId = TimeZone.getDefault().id,
                use24HourClock = DateFormat.is24HourFormat(this),
            )
            localLoader.updateClock(seedClock)
            if (requestedScene == 2) {
                localLoader.updateLockClock(seedClock)
            }
            // LiveAreas the restored session had open are in place before the first frame (no blank sheet).
            for (title in restoredTitles) {
                if (deliverLiveArea(localLoader, title)) requestedLiveAreas.add(title)
            }
            restoredTitles = emptyList()
            val readySounds = NativeUiSoundBank(resources)
            if (Thread.currentThread().isInterrupted || closed.get()) {
                readySounds.release()
                return
            }
            val readyLoader = localLoader
            handedOff = true
            val posted = mainHandler.post {
                if (closed.get() || isFinishing || isDestroyed) {
                    readyLoader.release()
                    readySounds.release()
                    return@post
                }
                val published = synchronized(nativeBridgeLock) {
                    if (closed.get()) {
                        readyLoader.release()
                        readySounds.release()
                        false
                    } else {
                        images = readyLoader
                        soundBank?.release()
                        soundBank = readySounds
                        nativePreviewReady(requestedScene)
                        ready = true
                        true
                    }
                }
                if (!published) return@post
                startStatusIfResumed()
                runApp { applyTheme() }
                runApp { publishTransfers() }
                restoredApp?.let { (id, state) ->
                    restoredApp = null
                    apps[id]?.let { app -> runApp { app.restore(appHost, state) } }
                }
            }
            if (!posted) {
                readyLoader.release()
                readySounds.release()
            }
        } catch (_: CancellationException) {
            // Expected when the Activity is closed while decoding the pack.
        } catch (error: Exception) {
            Log.e(TAG, "Cannot prepare the native shell", error)
            mainHandler.post {
                if (!closed.get() && !isFinishing && !isDestroyed) {
                    synchronized(nativeBridgeLock) {
                        if (!closed.get()) {
                            nativePreviewLoading(false)
                            nativePreviewFailed()
                        }
                    }
                    onShellFailed(error)
                }
            }
        } finally {
            if (!handedOff) loader?.release()
        }
    }

    private fun uploadImage(id: Int, width: Int, height: Int, rgba: ByteArray) {
        synchronized(nativeBridgeLock) {
            if (closed.get()) throw CancellationException("Shell Activity was destroyed")
            nativeImage(id, width, height, rgba)
        }
    }

    private fun publishHomeCatalog(
        entries: List<BundledImages.HomeCatalogEntry>,
        loader: BundledImages,
    ) {
        val ids = entries.map { it.id }.toTypedArray()
        val titles = entries.map { it.title }.toTypedArray()
        val contentIds = entries.map { it.contentId }.toTypedArray()
        val iconIds = entries.map { it.iconImageId }.toIntArray()
        val labelIds = entries.map { it.labelImageId }.toIntArray()
        val flags = entries.map { titleMenuFlags(it.id) }.toIntArray()
        synchronized(nativeBridgeLock) {
            if (closed.get()) throw CancellationException("Preview Activity was destroyed")
            nativeHomeCatalog(ids, titles, contentIds, iconIds, labelIds, flags)
            val layout = storedLayout()
            if (layout.isNotEmpty()) nativeLoadHomeLayout(layout)
        }
        catalogEntries = entries
        loader.loadNotificationText(getString(R.string.native_ui_no_notifications))
    }

    /** Native asks for a LiveArea right before it opens; decode it off the render thread. */
    @Suppress("unused")
    fun onNativeRequestLiveArea(titleId: String) {
        if (!requestedLiveAreas.add(titleId)) return
        if (closed.get()) { requestedLiveAreas.remove(titleId); return }
        runCatching { startupExecutor.execute {
            // Not ready yet: forget the request so the next one is honoured instead of being swallowed.
            val loader = if (::images.isInitialized) images else null
            if (loader == null || !deliverLiveArea(loader, titleId)) requestedLiveAreas.remove(titleId)
        } }.onFailure { requestedLiveAreas.remove(titleId) }
    }

    /** Decodes a title's LiveArea and hands it to native. Worker thread; false when it could not be delivered. */
    private fun deliverLiveArea(loader: BundledImages, titleId: String): Boolean {
        val index = catalogEntries.indexOfFirst { it.id == titleId }
        if (index < 0) return false
        val entry = catalogEntries[index]
        val snapshot = runCatching { loader.loadHomeLiveArea(entry, index, getString(R.string.native_ui_start)) }
            .onFailure { Log.w(TAG, "Cannot load LiveArea for $titleId", it) }
            .getOrNull() ?: return false
        // The native side rejects malformed LiveAreas by throwing; on this worker that would kill the process.
        return runCatching {
            synchronized(nativeBridgeLock) {
                if (closed.get()) return false
                nativeHomeLiveArea(
                    snapshot.titleId,
                    snapshot.backgroundImageId,
                    snapshot.backgroundRect,
                    snapshot.gateImageId,
                    snapshot.gateRect,
                    snapshot.gateStartLabelImageId,
                    snapshot.gateControlImageId,
                    snapshot.frameImageIds,
                    snapshot.frameRects,
                    snapshot.textImageIds,
                    snapshot.textRects,
                    snapshot.textColors,
                    snapshot.targetIds,
                    snapshot.targetRects,
                )
            }
            true
        }.onFailure { Log.w(TAG, "Native rejected the LiveArea of $titleId", it) }.getOrDefault(false)
    }

    protected open fun onShellFailed(error: Throwable) {
        Toast.makeText(this, R.string.native_ui_shell_failed, Toast.LENGTH_LONG).show()
    }

    @Suppress("unused")
    fun onNativeLiveAreaTarget(titleId: String, target: String) {
        lastLiveAreaTarget = target
        val app = apps[titleId]
        if (app != null && target == titleId) {
            runApp { app.open(appHost) }
            return
        }
        when (target) {
            BundledImages.TARGET_MANUAL -> { runApp { openManual(titleId) }; return }
            BundledImages.TARGET_SEARCH -> { searchWeb(titleId); return }
            // Settings: the button and the "User's Guide" item of its LiveArea are the same thing.
            BundledImages.TARGET_HELP -> { openLink(USERS_GUIDE.format(guideLanguage())); return }
        }
        if (titleId == SettingsApp.TITLE_ID) { openLink(USERS_GUIDE.format(guideLanguage())); return }
        if (target.startsWith("https://", true) || target.startsWith("http://", true)) { openLink(target); return }
        mainHandler.post { if (!closed.get() && !isFinishing) onLiveAreaTarget(titleId, target) }
    }

    // The passcode dialog (startup executor only).
    private var passcodeFlow: PasscodeFlow? = null
    private val passcodeScreen = object : PasscodeFlow.Screen {
        override fun ask(text: Int) = show(PASSCODE_ASK, getString(text))
        override fun message(text: Int, vararg arguments: Any) = show(PASSCODE_MESSAGE, getString(text, *arguments))
        override fun finish(accepted: Boolean) {
            passcodeFlow = null
            passcodeResult(if (accepted) PASSCODE_ACCEPTED else PASSCODE_CANCELED)
        }
        override val ownerKnown get() = getSystemService(android.app.KeyguardManager::class.java)?.isDeviceSecure == true
        override fun cleared() = applyPasscodeLock()
        // The console asks for the account's password; here the phone's own lock proves the owner.
        @Suppress("DEPRECATION")
        override fun offerReset() {
            val keyguard = getSystemService(android.app.KeyguardManager::class.java)
            val intent = keyguard?.createConfirmDeviceCredentialIntent(getString(R.string.native_ui_set_screen_lock), null) ?: return
            mainHandler.post {
                if (!closed.get() && !isFinishing) runCatching { startActivityForResult(intent, REQUEST_PASSCODE_RESET) }
            }
        }
        private fun show(kind: Int, text: String) {
            val loader = if (::images.isInitialized) images else return
            val draw = ShellDialogText(requireNotNull(resourceRoot))
            val body = draw.passcodeText(text)
            try {
                loader.uploadBitmap(PASSCODE_TEXT_IMAGE, body)
                if (kind == PASSCODE_MESSAGE) {
                    val label = draw.buttonLabel(getString(R.string.native_ui_ok))
                    try { loader.uploadBitmap(PASSCODE_TEXT_IMAGE + 1, label) } finally { label.recycle() }
                }
                synchronized(nativeBridgeLock) { if (!closed.get()) nativePasscode(kind, body.width, body.height) }
            } finally { body.recycle() }
        }
    }

    private fun passcodeResult(kind: Int) = synchronized(nativeBridgeLock) { if (!closed.get()) nativePasscode(kind, 0, 0) }

    private fun startPasscode(purpose: PasscodeFlow.Purpose, done: () -> Unit) = runApp {
        val flow = PasscodeFlow(purpose, shellSettings.passcode, passcodeScreen, done)
        passcodeFlow = flow
        // The lock screen must never stay closed because the dialog could not be drawn.
        runCatching { flow.start() }.onFailure {
            Log.w(TAG, "Cannot show the passcode dialog", it)
            passcodeFlow = null
            passcodeResult(if (purpose == PasscodeFlow.Purpose.UNLOCK) PASSCODE_ACCEPTED else PASSCODE_CANCELED)
        }
    }

    private fun applyPasscodeLock() = synchronized(nativeBridgeLock) {
        if (!closed.get()) nativePasscodeLock(shellSettings.requirePasscode && shellSettings.passcode.isSet)
    }

    /** The dialog (passcode_pad.h) has four digits, was answered, or the lock screen wants the passcode. */
    private fun passcodeAction(action: String, argument: String) {
        if (action == "passcode_unlock") return startPasscode(PasscodeFlow.Purpose.UNLOCK) {}
        runApp {
            val flow = passcodeFlow
            when {
                flow == null -> passcodeResult(PASSCODE_CANCELED)
                action == "passcode_digits" -> flow.digits(argument)
                action == "passcode_ok" -> flow.confirmed()
                action == "passcode_cancel" -> flow.canceled()
            }
        }
    }

    // The manual that is open (startup executor only).
    private var manualPages: List<File> = emptyList()

    private fun openManual(titleId: String) {
        manualPages = GameManual.pages(catalogEntries.firstOrNull { it.id == titleId }?.liveAreaRoot)
        synchronized(nativeBridgeLock) { if (!closed.get()) nativeManual(manualPages.size) }
    }

    /** The viewer (manual_viewer.h) asks for a page, for "page / count", or was closed. */
    private fun manualAction(action: String, argument: String) = runApp {
        val index = argument.toIntOrNull() ?: 0
        val loader = if (::images.isInitialized) images else return@runApp
        val root = resourceRoot ?: return@runApp
        when (action) {
            "manual_page" -> {
                val bitmap = manualPages.getOrNull(index)?.let(GameManual::decode) ?: return@runApp
                try {
                    loader.uploadBitmap(MANUAL_PAGE_IMAGE + index % MANUAL_SLOTS, bitmap)
                    synchronized(nativeBridgeLock) {
                        if (!closed.get()) nativeManualPage(index, bitmap.width, bitmap.height)
                    }
                } finally { bitmap.recycle() }
            }
            "manual_label" -> {
                val label = "${index + 1} / ${manualPages.size}"
                val widths = listOf(24f, 28f).mapIndexed { i, size ->
                    val paint = android.text.TextPaint(android.graphics.Paint.ANTI_ALIAS_FLAG).apply {
                        color = android.graphics.Color.WHITE
                        pafBold(root, size)
                    }
                    val width = kotlin.math.ceil(paint.measureText(label)).toInt() + 2
                    val bitmap = Bitmap.createBitmap(width, 40, Bitmap.Config.ARGB_8888)
                    try {
                        Canvas(bitmap).drawText(label, 1f, 20f - (paint.ascent() + paint.descent()) * .5f, paint)
                        loader.uploadBitmap(MANUAL_LABEL_IMAGE + i, bitmap)
                    } finally { bitmap.recycle() }
                    width
                }
                synchronized(nativeBridgeLock) { if (!closed.get()) nativeManualLabel(widths[0], widths[1]) }
            }
            "manual_closed" -> manualPages = emptyList()
        }
    }

    /** Looks the title up with the phone's own search. */
    private fun searchWeb(titleId: String) {
        val name = catalogEntries.firstOrNull { it.id == titleId }?.title?.takeIf(String::isNotBlank) ?: titleId
        val query = "$name PS Vita"
        val page = "https://www.google.com/search?q=" + Uri.encode(query)
        val shown = linkIntent(page)
        if (shown != null) startOutside(shown)
        else startOutside(Intent(Intent.ACTION_WEB_SEARCH).putExtra(SearchManager.QUERY, query), Intent(Intent.ACTION_VIEW, Uri.parse(page)))
    }

    protected fun openLink(url: String) =
        startOutside(linkIntent(url) ?: Intent(Intent.ACTION_VIEW, Uri.parse(url)).addCategory(Intent.CATEGORY_BROWSABLE))

    private fun startOutside(vararg intents: Intent) = mainHandler.post {
        if (closed.get() || isFinishing) return@post
        val opened = intents.any { runCatching { startActivity(it) }.isSuccess }
        // A TV often has one settings app without the pages of a phone.
        if (!opened && remoteOnly) runCatching { startActivity(Intent(android.provider.Settings.ACTION_SETTINGS)) }
    }

    private fun guideLanguage(): String = Locale.getDefault().language.takeIf { it in GUIDE_LANGUAGES } ?: "en"

    @Suppress("unused")
    fun onNativeUiSound(soundId: Int) {
        if (shellSettings.systemSounds) soundBank?.play(soundId)
    }

    @Suppress("unused")
    fun onNativeSaveHomeLayout(layout: String): Unit = writeLayout(layout)

    private fun publishSafeArea(insets: WindowInsets) {
        val area = FloatArray(8)
        insets.displayCutout?.let {
            area[0] = it.safeInsetLeft.toFloat(); area[1] = it.safeInsetTop.toFloat()
            area[2] = it.safeInsetRight.toFloat(); area[3] = it.safeInsetBottom.toFloat()
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            val corners = intArrayOf(
                RoundedCorner.POSITION_TOP_LEFT, RoundedCorner.POSITION_TOP_RIGHT,
                RoundedCorner.POSITION_BOTTOM_RIGHT, RoundedCorner.POSITION_BOTTOM_LEFT,
            )
            corners.forEachIndexed { index, position ->
                area[4 + index] = insets.getRoundedCorner(position)?.radius?.toFloat() ?: 0f
            }
        }
        nativeSafeArea(area)
    }

    @SuppressLint("GestureBackNavigation")
    // NativeActivity needs this exact override to intercept Back before it finishes; no drop-in replacement.
    @Suppress("OVERRIDE_DEPRECATION")
    override fun onBackPressed() {
        // NativeActivity otherwise finishes the Activity after the native input
        // callback returns, even when it handled Back to close LiveArea.
        if (!closed.get() && ::images.isInitialized) nativeBackRequested()
        else super.onBackPressed()
    }

    override fun onResume() {
        super.onResume()
        resumed = true
        val _ = music?.runCatching { start() }
        soundBank?.onResume()
        startStatusIfResumed()
        publishQuickMenuValues()
        resumedAt = android.os.SystemClock.uptimeMillis()
        screensaverActive = false
        applyWindowBrightness()
        mainHandler.removeCallbacks(screensaverTick)
        mainHandler.postDelayed(screensaverTick, SCREENSAVER_POLL_MS)
        // Back from the game (or the launch never left the shell): no launch transition remains.
        showLaunchTransition(false)
        if (returnToApp && ready) {
            returnToApp = false
            activeApp?.let(apps::get)?.let { app -> runApp { app.onReturn(appHost) } }
        }
    }

    private fun startStatusIfResumed() {
        if (!resumed || !ready || (requestedScene != 0 && requestedScene != 2 && requestedScene != 3)) return
        deviceStatus.start { raw ->
            // Date & Time > Time Format (shared with the games).
            val status = raw.copy(use24HourClock = systemSettings.timeFormat == 1)
            images.lockDateFormat = systemSettings.dateFormat
            // "%1 Minutes Ago" of the notifications.
            if (transfers.isNotEmpty() && status.epochMinute != lastStatus?.epochMinute) runApp { publishTransfers() }
            lastStatus = status
            images.updateClock(status)
            if (shellSettings.showBatteryPercent) images.updateBatteryPercent(status.batteryPercent)
            if (requestedScene == 2) {
                images.updateLockClock(status)
            }
            nativeStatus(status.batteryPercent, status.charging, status.powerSource,
                status.wifiEnabled, status.wifiConnected, status.wifiRssi, status.bluetoothEnabled,
                status.epochMinute, status.timeZoneId, status.use24HourClock, status.muted, shellSettings.flightMode)
        }
    }

    override fun onPause() {
        val _ = music?.runCatching { if (isPlaying) pause() }
        resumed = false
        mainHandler.removeCallbacks(screensaverTick)
        soundBank?.onPause()
        deviceStatus.stop()
        persistSession()
        super.onPause()
    }

    override fun onStop() {
        // The phone went to sleep over the shell: with a passcode the lock screen waits when it wakes up. Without one it
        // stays where it was, the phone has a lock of its own.
        if (getSystemService(android.os.PowerManager::class.java)?.isInteractive == false
            && shellSettings.requirePasscode && shellSettings.passcode.isSet)
            synchronized(nativeBridgeLock) { if (!closed.get()) nativeRelock() }
        // The surface goes away after this; the native window publishes its final state first.
        persistSession()
        returnToApp = activeApp != null
        super.onStop()
    }

    override fun onDestroy() {
        if (isFinishing) {
            // The user left on purpose (or the task was removed): the next entry starts locked again.
            val _ = runCatching { sessionStore.clear() }
            val _ = runCatching { nativeResetSession() }
        }
        synchronized(nativeBridgeLock) { closed.set(true) }
        startupTask?.cancel(true)
        startupExecutor.shutdownNow()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            backCallback?.let(onBackInvokedDispatcher::unregisterOnBackInvokedCallback)
            backCallback = null
        }
        soundBank?.release()
        soundBank = null
        stopMusic()
        if (::images.isInitialized) images.release()
        synchronized(textureCache) { textureCache.values.forEach(Bitmap::recycle); textureCache.clear() }
        if (::startupImages.isInitialized && (!::images.isInitialized || images !== startupImages)) {
            startupImages.release()
        }
        synchronized(nativeBridgeLock) { nativeReleaseHomeCallback() }
        super.onDestroy()
    }

    companion object {
        private const val TAG = "NativeShell"
        @JvmStatic private external fun nativeDecodeAt9(input: String, output: String): Boolean
        /** One bank per page of an application's stack (see pageBank); nothing else lies above. */
        private const val APP_IMAGE_BASE = 200000
        private const val THEME_IMAGE_BASE = 70000
        private const val REQUEST_THEME = 7101
        private const val REQUEST_HOME_PHOTO = 7102
        private const val REQUEST_PASSCODE_RESET = 7110
        /** passcode_pad.h kTextImage (the button label follows it); PasscodeEvent::Kind. */
        private const val PASSCODE_TEXT_IMAGE = 46040
        private const val PASSCODE_ASK = 0
        private const val PASSCODE_MESSAGE = 1
        private const val PASSCODE_ACCEPTED = 2
        private const val PASSCODE_CANCELED = 3
        /** The page background list of the edit-mode wallpaper tool (shell.cpp: reports "<action>:<choice>"). */
        private const val PAGE_BACKGROUND_ACTION = "page_background"
        /** shell.cpp kPagePhoto; a page background that is a wave is stored as WAVE_BACKGROUND + its effect. */
        private const val PHOTO_BACKGROUND = "photo"
        private const val WAVE_BACKGROUND = "wave:"
        private const val FOLDER_NAME_MAX_LENGTH = 51  // applauncher eed0f97e text_box db885465 max_length
        /** Leave-the-shell confirmation (shell.cpp: two buttons, OK reports "<action>_confirm"). */
        private const val EXIT_ACTION = "exit_library"
        /** home_edit.h kHomeMaxPages. */
        private const val MAX_HOME_PAGES = 10
        private const val MAX_ERRORS = 10
        private const val SCREENSAVER_POLL_MS = 5000L
        private const val SCREENSAVER_WAKE_POLL_MS = 250L
        /** PROVISIONAL dimmed level of the screensaver. */
        private const val SCREENSAVER_BRIGHTNESS = 0.05f
        private const val REQUEST_START_PHOTO = 7103
        private const val REQUEST_DOCUMENT = 7104
        private const val APP_IMAGE_BANK = 3000
        /** Popup list item labels of an application (shell.cpp app popup). */
        private const val APP_POPUP_IMAGE_BASE = 47000
        /** Floats of a page row (shell.cpp nativeAppPage). */
        private const val ROW_GEOMETRY = 13
        private const val OPAQUE = 0xff000000.toInt()
        private const val APP_POPUP_MAX = 64
        /** [titleMenuFlags] bits (shell.cpp catalog_flag_deletable / catalog_flag_update_history). */
        const val TITLE_DELETABLE = 1
        const val TITLE_UPDATE_HISTORY = 2
        // Home dialog rasters (shell.cpp home_dialog_content_id / home_dialog_button_ids).
        private const val HOME_DIALOG_CONTENT_IMAGE = 45030
        private const val HOME_DIALOG_BUTTON_IMAGE = 45031
        private const val HOME_DIALOG_ICON_IMAGE = 45033
        private const val HOME_DIALOG_THIRD_BUTTON_IMAGE = 45034
        private const val TEXT_ENTRY_ACTION = "text_entry"
        private const val TEXT_ENTRY_MAX_LENGTH = 4096
        /** manual_viewer.h kPageImage, kSlots, kLabelImage. */
        private const val MANUAL_PAGE_IMAGE = 46020
        private const val MANUAL_SLOTS = 6
        private const val MANUAL_LABEL_IMAGE = 46030
        /** Sony's guide to the system and the languages it exists in. */
        private const val USERS_GUIDE = "https://manuals.playstation.net/document/%s/psvita/index.html"
        private val GUIDE_LANGUAGES = setOf("en", "fr", "es", "de", "it", "nl", "pt", "ru", "fi", "no", "pl", "tr", "cs")
        // Transfer rasters (shell.cpp transfer_confirm_text_id / transfer_yes_text_id / transfer_no_text_id).
        private const val TRANSFER_QUESTION_IMAGE = 45020
        private const val TRANSFER_YES_IMAGE = 45021
        private const val TRANSFER_NO_IMAGE = 45022
        private const val TRANSFER_CLEAR_IMAGE = 45023
        private const val TRANSFER_TEXT_IMAGE_BASE = 45100
        private const val TRANSFER_ICON_IMAGE_BASE = 45200
        /** shell_transfers::kMaxEntries. */
        private const val MAX_TRANSFERS = 64
        const val TROPHIES_TITLE_ID = "NPXS10008"
        const val SETTINGS_TITLE_ID = "NPXS10015"
        private val SYSTEM_APPS = listOf(
            TROPHIES_TITLE_ID to R.string.native_ui_trophies,
            SETTINGS_TITLE_ID to R.string.native_ui_settings,
            QuickSavesApp.TITLE_ID to R.string.native_ui_saves,
            INSTALLER_TITLE_ID to R.string.native_ui_installer,
            TRANSLATIONS_TITLE_ID to R.string.native_ui_translations,
        )
        /** Package Installer (EmuCoreV addition, supplied by the application host). */
        const val INSTALLER_TITLE_ID = "ECVS00002"
        /** Translations of games (EmuCoreV addition, supplied by the application host). */
        const val TRANSLATIONS_TITLE_ID = "ECVS00003"
        init { System.loadLibrary("emucorev_shell") }
    }
}
