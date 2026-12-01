package com.sbro.emucorev.nativeui.shell

import android.annotation.SuppressLint
import android.app.NativeActivity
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
import com.sbro.emucorev.nativeui.NativeUiSoundBank
import com.sbro.emucorev.nativeui.ShellSessionStore
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.text.format.DateFormat
import android.util.Log
import android.widget.Toast
import java.io.File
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
    private external fun nativeQuickMenuValues(brightness: Float, music: Float, micDisabled: Boolean)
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
        rowGeometry: FloatArray, rowSelectable: BooleanArray, focus: Int,
    )
    private external fun nativeAppClose()
    private external fun nativeWaveThemes(): Array<String>
    private external fun nativeSetDisplayArea(mode: Int)
    private external fun nativeSetHomeTheme(wallpapers: IntArray, barColor: Int)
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
        runCatching {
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

    @Suppress("unused")
    fun onNativeExitRequested(reason: String) {
        if (reason == "wallpaper") { settingsActions.pickHomePhoto(); return }
        mainHandler.post { if (!closed.get() && !isFinishing) onExitRequested() }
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
        val home = if (shellThemes.homePhoto.isFile) listOf(shellThemes.homePhoto)
            else theme?.homeBackgrounds.orEmpty()
        val ids = home.mapIndexedNotNull { i, file ->
            ShellThemes.decode(file)?.let { bitmap ->
                try { loader.uploadBitmap(THEME_IMAGE_BASE + i, bitmap) } finally { bitmap.recycle() }
                THEME_IMAGE_BASE + i
            }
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
            if (!closed.get()) nativeSetHomeTheme(ids.toIntArray(), theme?.barColor ?: 0)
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
                    music?.runCatching { setVolume(musicVolume, musicVolume) }
                    quickMenuPrefs.edit().putFloat("music_volume", musicVolume).apply()
                }
                "qm_mic" -> setQuickMenuMicDisabled(value == "1")
                // Power Off: leave the native library.
                "qm_power_off" -> onExitRequested()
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
        music?.runCatching { stop(); release() }
        music = null
        musicSource = null
    }

    private var picking = false

    private fun pick(request: Int, mime: String) { mainHandler.post {
        // One system picker at a time: a double tap must not stack two of them.
        if (closed.get() || isFinishing || picking) return@post
        picking = true
        runCatching {
            startActivityForResult(android.content.Intent(android.content.Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(android.content.Intent.CATEGORY_OPENABLE)
                type = mime
            }, request)
        }.onFailure { picking = false; Log.w(TAG, "No document picker", it) }
    } }

    private var documentPicked: ((android.net.Uri?) -> Unit)? = null

    /**
     * Opens the system document picker (SAF) for a shell application; [onPicked] gets the
     * chosen document, or null when the picker was dismissed. Main thread.
     */
    protected fun pickDocument(mimeTypes: Array<String>, onPicked: (android.net.Uri?) -> Unit) { mainHandler.post {
        if (closed.get() || isFinishing || picking) return@post
        picking = true
        documentPicked = onPicked
        runCatching {
            startActivityForResult(android.content.Intent(android.content.Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(android.content.Intent.CATEGORY_OPENABLE)
                type = "*/*"
                putExtra(android.content.Intent.EXTRA_MIME_TYPES, mimeTypes)
            }, REQUEST_DOCUMENT)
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
        if (action.startsWith("qm_")) { quickMenuAction(action, titleId); return }
        if (action == "delete_confirm") {
            // Deleting a large title takes a while: not on the worker LiveAreas are decoded on. As
            // the firmware (FUN_810d58b4), a "Please wait..." dialog (paf common 632b6733) with
            // the busy indicator stays up meanwhile.
            Thread({
                runCatching {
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
                val rows = titleInformation(titleId)?.rows
                    ?: listOf(getString(R.string.native_ui_info_name) to name)
                showHomeDialog(action, titleId, { it.information(rows) }, listOf(getString(R.string.native_ui_ok)))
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
        upload(46010, text.quickMenuLabel(getString(R.string.native_ui_qm_no_songs), 24f, 290, alpha = 0.85f))
        buttons.forEach { (id, res) -> upload(id, text.quickMenuLabel(getString(res), 23f, 260)) }
        switches.forEach { (id, res) -> upload(id, text.quickMenuLabel(getString(res), 16f, 160)) }
    }

    /** Uploads the dialog content and button labels, then shows the dialog. Any worker thread. */
    private fun showHomeDialog(action: String, titleId: String, content: (ShellDialogText) -> Bitmap, buttons: List<String>) {
        val resources = resourceRoot ?: return
        val loader = if (::images.isInitialized) images else return
        val text = ShellDialogText(resources)
        val body = content(text)
        try {
            loader.uploadBitmap(HOME_DIALOG_CONTENT_IMAGE, body)
            buttons.forEachIndexed { index, label ->
                val bitmap = text.buttonLabel(label)
                try { loader.uploadBitmap(HOME_DIALOG_BUTTON_IMAGE + index, bitmap) } finally { bitmap.recycle() }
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
            }.orEmpty()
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
                REQUEST_HOME_PHOTO -> shellThemes.savePhoto(uri, shellThemes.homePhoto)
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

    private val settingsActions = object : SettingsActions {
        override val settings get() = shellSettings
        override val waveThemes: List<String> get() = nativeWaveThemes().toList()
        override val applicationVersion get() = this@NativeShellActivity.applicationVersion
        override fun applyWaveTheme(name: String) = nativeSetWaveTheme(name)
        override fun applyDisplayArea(mode: Int) = nativeSetDisplayArea(mode)
        override fun applyClock() { mainHandler.post { deviceStatus.stop(); startStatusIfResumed() } }
        override fun exitMode() { mainHandler.post { if (!closed.get() && !isFinishing) onExitRequested() } }
        override val customThemes get() = shellThemes.installed().map { it.id to it.title }
        override val activeCustomTheme get() = shellThemes.activeTheme
        override fun selectWaveTheme(name: String) {
            shellSettings.waveTheme = name
            shellThemes.activeTheme = null
            nativeSetWaveTheme(name)
            applyTheme()
        }
        override fun selectCustomTheme(id: String) {
            shellThemes.activeTheme = id
            applyTheme()
        }
        override fun installTheme() = pick(REQUEST_THEME, "application/zip")
        override val hasHomePhoto get() = shellThemes.homePhoto.isFile
        override val hasStartPhoto get() = shellThemes.startPhoto.isFile
        override fun pickHomePhoto() = pick(REQUEST_HOME_PHOTO, "image/*")
        override fun pickStartPhoto() = pick(REQUEST_START_PHOTO, "image/*")
        override fun clearHomePhoto() { shellThemes.homePhoto.delete(); applyTheme() }
        override fun deleteTheme(id: String) { stopMusic(); shellThemes.delete(id); applyTheme() }
        override fun applyMusic() = applyTheme()
        override fun themeProvider(id: String?) = shellThemes.installed().firstOrNull { it.id == id }?.provider
        override fun clearStartPhoto() { shellThemes.startPhoto.delete(); applyTheme() }
    }

    private val apps by lazy { shellApps().associateBy { it.titleId } }
    @Volatile private var resourceRoot: File? = null
    private val textureCache = HashMap<Int, Bitmap>()
    private val uploadedAppTextures = HashSet<Int>()
    private var pageSerial = 0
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
    }

    private fun appTexturePath(id: Int): String? =
        TrophyCollectionApp.TEXTURES[id] ?: SettingsApp.TEXTURES[id] ?: QuickSavesApp.TEXTURES[id]
            ?: apps.values.firstNotNullOfOrNull { it.textures[id] }

    /** Uploads a page's rasters into a rotating id bank and hands it to native. */
    private fun publishAppPage(page: ShellPage, transition: ShellTransition) {
        val loader = if (::images.isInitialized) images else return
        // Three banks: the outgoing page keeps its images during the slide.
        val base = APP_IMAGE_BASE + (pageSerial++ % 3) * APP_IMAGE_BANK
        val textures = listOf(page.background) + page.rows.flatMap { listOf(it.plate, it.glow) }
        textures.forEach { id ->
            if (id != 0 && uploadedAppTextures.add(id)) appTexturePath(id)?.let { loader.loadTexture(id, it) }
        }
        val headerId = page.header?.let { loader.uploadBitmap(base, it); base } ?: 0
        val n = page.rows.size.coerceAtMost(APP_IMAGE_BANK - 1)
        val imageIds = IntArray(n)
        val geometry = FloatArray(n * 5)
        page.rows.take(n).forEachIndexed { i, row ->
            row.bitmap?.let { loader.uploadBitmap(base + 1 + i, it); imageIds[i] = base + 1 + i }
            geometry[i * 5] = row.x; geometry[i * 5 + 1] = row.width; geometry[i * 5 + 2] = row.height
            geometry[i * 5 + 3] = row.bitmap?.width?.toFloat() ?: 0f
            geometry[i * 5 + 4] = row.bitmap?.height?.toFloat() ?: 0f
        }
        page.header?.recycle()
        page.rows.forEach { it.bitmap?.recycle() }
        synchronized(nativeBridgeLock) {
            if (closed.get()) return
            nativeAppPage(page.app, page.key, transition.code, page.background, headerId, page.headerRect,
                page.listRect, imageIds, IntArray(n) { page.rows[it].plate }, IntArray(n) { page.rows[it].glow },
                geometry, BooleanArray(n) { page.rows[it].selectable }, page.focus)
        }
    }

    private fun runApp(block: () -> Unit) {
        // Native callbacks can still arrive while the Activity is being destroyed.
        if (closed.get()) return
        runCatching {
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
        minute: Long, zone: String, clock24: Boolean,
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
            val layoutFile = File(noBackupFilesDir, "home-layout.txt")
            if (layoutFile.isFile) {
                nativeLoadHomeLayout(layoutFile.readText())
            }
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
        mainHandler.post { if (!closed.get() && !isFinishing) onLiveAreaTarget(titleId, target) }
    }

    @Suppress("unused")
    fun onNativeUiSound(soundId: Int) {
        if (shellSettings.systemSounds) soundBank?.play(soundId)
    }

    @Suppress("unused")
    fun onNativeSaveHomeLayout(layout: String) {
        try {
            val dest = File(noBackupFilesDir, "home-layout.txt")
            val tmp = File(noBackupFilesDir, "home-layout.txt.tmp")
            tmp.writeText(layout)
            tmp.renameTo(dest)
        } catch (error: Exception) {
            Log.w(TAG, "Could not persist home layout", error)
        }
    }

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
    override fun onBackPressed() {
        // NativeActivity otherwise finishes the Activity after the native input
        // callback returns, even when it handled Back to close LiveArea.
        if (!closed.get() && ::images.isInitialized) nativeBackRequested()
        else super.onBackPressed()
    }

    override fun onResume() {
        super.onResume()
        resumed = true
        music?.runCatching { start() }
        soundBank?.onResume()
        startStatusIfResumed()
        publishQuickMenuValues()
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
            val status = when (shellSettings.clock) {
                1 -> raw.copy(use24HourClock = false)
                2 -> raw.copy(use24HourClock = true)
                else -> raw
            }
            lastStatus = status
            images.updateClock(status)
            if (requestedScene == 2) {
                images.updateLockClock(status)
            }
            nativeStatus(status.batteryPercent, status.charging, status.powerSource,
                status.wifiEnabled, status.wifiConnected, status.wifiRssi, status.bluetoothEnabled,
                status.epochMinute, status.timeZoneId, status.use24HourClock)
        }
    }

    override fun onPause() {
        music?.runCatching { if (isPlaying) pause() }
        resumed = false
        soundBank?.onPause()
        deviceStatus.stop()
        persistSession()
        super.onPause()
    }

    override fun onStop() {
        // The surface goes away after this; the native window publishes its final state first.
        persistSession()
        returnToApp = activeApp != null
        super.onStop()
    }

    override fun onDestroy() {
        if (isFinishing) {
            // The user left on purpose (or the task was removed): the next entry starts locked again.
            runCatching { sessionStore.clear() }
            runCatching { nativeResetSession() }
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
        private const val APP_IMAGE_BASE = 60000
        private const val THEME_IMAGE_BASE = 70000
        private const val REQUEST_THEME = 7101
        private const val REQUEST_HOME_PHOTO = 7102
        private const val REQUEST_START_PHOTO = 7103
        private const val REQUEST_DOCUMENT = 7104
        private const val APP_IMAGE_BANK = 3000
        /** [titleMenuFlags] bits (shell.cpp catalog_flag_deletable / catalog_flag_update_history). */
        const val TITLE_DELETABLE = 1
        const val TITLE_UPDATE_HISTORY = 2
        // Home dialog rasters (shell.cpp home_dialog_content_id / home_dialog_button_ids).
        private const val HOME_DIALOG_CONTENT_IMAGE = 45030
        private const val HOME_DIALOG_BUTTON_IMAGE = 45031
        // Transfer rasters (shell.cpp transfer_confirm_text_id / transfer_yes_text_id / transfer_no_text_id).
        private const val TRANSFER_QUESTION_IMAGE = 45020
        private const val TRANSFER_YES_IMAGE = 45021
        private const val TRANSFER_NO_IMAGE = 45022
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
        )
        /** Package Installer (EmuCoreV addition, supplied by the application host). */
        const val INSTALLER_TITLE_ID = "ECVS00002"
        init { System.loadLibrary("emucorev_shell") }
    }
}
