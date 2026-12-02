package com.sbro.emucorev.core.vita

import android.annotation.SuppressLint
import android.app.Activity
import android.content.Context
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.Message
import android.os.SystemClock
import android.text.InputType
import android.util.DisplayMetrics
import android.util.Log
import android.view.InputDevice
import android.view.KeyEvent
import android.view.View
import android.view.ViewGroup
import android.view.Window
import android.view.WindowManager
import android.view.inputmethod.InputConnection
import android.view.inputmethod.InputMethodManager
import android.widget.RelativeLayout
import com.sbro.emucorev.core.NativeLib

/**
 * The activity that hosts a core session: the game surface, the thread that runs the session, the soft keyboard editor
 * and the coordinated shutdown. Subclasses add the product behaviour.
 */
@Suppress("DEPRECATION", "OVERRIDE_DEPRECATION") // legacy immersive mode via systemUiVisibility (minSdk 29), behaviour kept
open class HostActivity : Activity(), View.OnSystemUiVisibilityChangeListener {
    companion object {
        private const val TAG = "HostActivity"

        /** How often the shutdown asks the core again while the session thread is still running. */
        private const val QUIT_RETRY_MS = 250L

        const val COMMAND_CHANGE_TITLE = 1
        const val COMMAND_CHANGE_WINDOW_STYLE = 2
        const val COMMAND_TEXTEDIT_HIDE = 3
        const val COMMAND_SET_KEEP_SCREEN_ON = 5
        const val COMMAND_USER = 0x8000

        @JvmField
        var mIsResumedCalled = false

        @JvmField
        var mHasFocus = false

        @JvmField
        val mHasMultiWindow = Build.VERSION.SDK_INT >= Build.VERSION_CODES.N

        @JvmField
        var mNextNativeState = NativeState.INIT

        @JvmField
        var mCurrentNativeState = NativeState.INIT

        @JvmField
        var mSingleton: HostActivity? = null

        @JvmField
        var mSurface: EmuSurface? = null

        @JvmField
        var mTextEdit: HostTextEdit? = null

        @JvmField
        var mScreenKeyboardShown = false

        @JvmField
        var mLayout: ViewGroup? = null

        /** The thread running the session. */
        @JvmField
        var mMainThread: Thread? = null

        @JvmField
        var mMainFinished = false

        @JvmField
        var mActivityCreated = false

        @JvmField
        var mHasNativeShutdown = false

        @Volatile
        private var nativeShutdownInFlight = false

        @JvmField
        var mDispatchingKeyEvent = false

        @JvmField
        var mFullscreenModeActive = false

        @JvmStatic
        fun initialize() {
            mSingleton = null
            mSurface = null
            mTextEdit = null
            mLayout = null
            mMainThread = null
            mMainFinished = false
            mIsResumedCalled = false
            mHasFocus = true
            mHasNativeShutdown = false
            mNextNativeState = NativeState.INIT
            mCurrentNativeState = NativeState.INIT
        }

        @JvmStatic
        fun getContext(): Context = requireNotNull(mSingleton) { "No session activity." }

        /** Starts the session thread once the surface, the focus and the resumed state are all there. */
        @JvmStatic
        fun handleNativeState() {
            if (mHasNativeShutdown) {
                return
            }
            if (mNextNativeState == mCurrentNativeState) {
                return
            }

            if (mNextNativeState == NativeState.INIT) {
                mCurrentNativeState = mNextNativeState
                return
            }

            if (mNextNativeState == NativeState.PAUSED) {
                // The device stops playing while the app is in the background.
                if (mMainThread != null) {
                    HostBridge.setBackground(true)
                }
                mCurrentNativeState = mNextNativeState
                return
            }

            if (mNextNativeState == NativeState.RESUMED &&
                mSurface?.mIsSurfaceReady == true &&
                (mHasFocus || mHasMultiWindow) &&
                mIsResumedCalled
            ) {
                if (mMainThread == null) {
                    mMainThread = Thread(HostMain(), "SessionThread")
                    mMainThread?.start()
                } else {
                    HostBridge.setBackground(false)
                }
                mSurface?.handleResume()
                mCurrentNativeState = mNextNativeState
            }
        }

        @JvmStatic
        fun dispatchingKeyEvent(): Boolean = mDispatchingKeyEvent

        @JvmStatic
        fun sendMessage(command: Int, param: Int): Boolean = mSingleton?.sendCommand(command, param) == true

        /** Fullscreen (immersive) or windowed style of the activity. */
        @JvmStatic
        fun setWindowStyle(fullscreen: Boolean) {
            mSingleton?.sendCommand(COMMAND_CHANGE_WINDOW_STYLE, if (fullscreen) 1 else 0)
        }

        @JvmStatic
        fun getContentView(): View = requireNotNull(mLayout)

        @JvmStatic
        fun showTextInput(inputType: Int, x: Int, y: Int, w: Int, h: Int): Boolean {
            val singleton = mSingleton ?: return false
            return singleton.commandHandler.post(ShowTextInputTask(inputType, x, y, w, h))
        }

        /** Hides the editor and the keyboard (the keyboard lost the focus). */
        @JvmStatic
        fun hideTextInput() {
            mSingleton?.sendCommand(COMMAND_TEXTEDIT_HIDE, null)
        }

        @JvmStatic
        fun isTextInputEvent(event: KeyEvent): Boolean {
            if (event.isCtrlPressed) {
                return false
            }
            return event.isPrintingKey || event.keyCode == KeyEvent.KEYCODE_SPACE
        }

        /** A key of a gamepad goes to the pad, any other key to the guest's text field. */
        @JvmStatic
        fun handleKeyEvent(keyCode: Int, event: KeyEvent, ic: InputConnection?): Boolean {
            val deviceId = event.deviceId
            if (HostGamepads.isGamepadSource(deviceId)) {
                when (event.action) {
                    KeyEvent.ACTION_DOWN -> if (HostGamepads.onKey(deviceId, keyCode, true)) return true
                    KeyEvent.ACTION_UP -> if (HostGamepads.onKey(deviceId, keyCode, false)) return true
                }
            }

            var source = event.source
            if (source == InputDevice.SOURCE_UNKNOWN) {
                InputDevice.getDevice(deviceId)?.let { source = it.sources }
            }
            if ((source and InputDevice.SOURCE_MOUSE) == InputDevice.SOURCE_MOUSE) {
                if (keyCode == KeyEvent.KEYCODE_BACK || keyCode == KeyEvent.KEYCODE_FORWARD) {
                    if (event.action == KeyEvent.ACTION_DOWN || event.action == KeyEvent.ACTION_UP) {
                        return true
                    }
                }
            }

            return when (event.action) {
                KeyEvent.ACTION_DOWN -> {
                    HostBridge.imeKey(keyCode)
                    if (isTextInputEvent(event)) {
                        val text = event.unicodeChar.toChar().toString()
                        if (ic != null) {
                            ic.commitText(text, 1)
                        } else {
                            HostBridge.imeText(text)
                        }
                    }
                    true
                }
                KeyEvent.ACTION_UP -> true
                else -> false
            }
        }
    }

    enum class NativeState {
        INIT,
        RESUMED,
        PAUSED,
    }

    /** Runs the session on the calling thread. */
    protected open fun main() {
        val arguments = checkNotNull(mSingleton).getArguments()
        Log.v(TAG, "Running the session with ${arguments.joinToString(" ")}")
        HostBridge.runMain(arguments)
        Log.v(TAG, "Session finished")
    }

    protected open fun getArguments(): Array<String> = emptyArray()

    /** The native core must be loaded before the first session starts. */
    protected open fun loadLibraries() {
        com.sbro.emucorev.core.NativeLibraryLoader.loadCoreLibrary(this)
    }

    protected open fun createSurface(context: Context): EmuSurface = EmuSurface(context)

    override fun onCreate(savedInstanceState: Bundle?) {
        Log.v(TAG, "onCreate() on ${Build.MANUFACTURER} ${Build.MODEL}")
        super.onCreate(savedInstanceState)

        if (nativeShutdownInFlight) {
            Log.w(TAG, "Ignoring activity creation while the previous session shuts down")
            finish()
            return
        }

        // A new game activity starts after a fully joined and cleaned-up session. One session per process is the rule
        // otherwise: a second activity in the same process ends it.
        val restartingSession = mSingleton?.canReuseNativeSession() == true
        if (!restartingSession && (mMainFinished || mActivityCreated)) {
            Log.v(TAG, "activity finished")
            System.exit(0)
            return
        }

        mActivityCreated = true

        try {
            Thread.currentThread().name = "HostActivity"
        } catch (e: Exception) {
            Log.v(TAG, "modify thread properties failed $e")
        }

        try {
            loadLibraries()
        } catch (e: UnsatisfiedLinkError) {
            Log.e(TAG, "The native core did not load", e)
            finish()
            return
        }

        val runCount = HostBridge.sessionRunCount()
        if (runCount != 0 && !restartingSession) {
            Log.v(TAG, "activity finished // run_count: $runCount")
            System.exit(0)
            return
        }

        initialize()

        mSingleton = this
        HostGamepads.initialize(this)
        NativeLib.setContext(this)

        mSurface = createSurface(this)
        mLayout = RelativeLayout(this).apply {
            addView(mSurface)
        }

        setContentView(mLayout)
        setWindowStyle(false)
        window.decorView.setOnSystemUiVisibilityChangeListener(this)
    }

    protected fun pauseNativeThread() {
        mNextNativeState = NativeState.PAUSED
        mIsResumedCalled = false
        handleNativeState()
    }

    /**
     * Frontends that exclusively render games may keep the immersive style even when
     * the native core requests a temporary windowed style.
     */
    open fun shouldForceFullscreen(): Boolean = false

    protected fun resumeNativeThread() {
        mNextNativeState = NativeState.RESUMED
        mIsResumedCalled = true
        handleNativeState()
    }

    override fun onPause() {
        Log.v(TAG, "onPause()")
        super.onPause()
        if (!mHasMultiWindow) {
            pauseNativeThread()
        }
    }

    override fun onResume() {
        Log.v(TAG, "onResume()")
        super.onResume()
        if (!mHasMultiWindow) {
            resumeNativeThread()
        }
    }

    override fun onStop() {
        Log.v(TAG, "onStop()")
        super.onStop()
        if (mHasMultiWindow) {
            pauseNativeThread()
        }
    }

    override fun onStart() {
        Log.v(TAG, "onStart()")
        super.onStart()
        if (mHasMultiWindow) {
            resumeNativeThread()
        }
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        Log.v(TAG, "onWindowFocusChanged(): $hasFocus")
        if (mHasNativeShutdown) {
            return
        }
        mHasFocus = hasFocus
        if (hasFocus) {
            mNextNativeState = NativeState.RESUMED
            handleNativeState()
        } else if (!mHasMultiWindow) {
            mNextNativeState = NativeState.PAUSED
            handleNativeState()
        }
    }

    override fun onDestroy() {
        Log.v(TAG, "onDestroy()")
        performNativeShutdown()
        super.onDestroy()
    }

    private var nativeShutdownStarted = false
    private var nativeShutdownCompleted = false
    private var nativeShutdownSucceeded = false
    private val nativeShutdownCallbacks = mutableListOf<() -> Unit>()
    private val shutdownHandler = Handler(Looper.getMainLooper())

    protected open fun sendQuitForShutdown() {
        HostBridge.requestQuit()
    }

    /** Called when the session thread has ended, before a new session may start in this process. */
    protected open fun quitAfterShutdown() {
    }

    protected open fun nativeShutdownTimeoutMs(): Long = 10_000L

    protected fun canReuseNativeSession(): Boolean =
        nativeShutdownCompleted && nativeShutdownSucceeded && !nativeShutdownInFlight

    protected fun performNativeShutdown(onComplete: (() -> Unit)? = null) {
        if (Looper.myLooper() != Looper.getMainLooper()) {
            shutdownHandler.post { performNativeShutdown(onComplete) }
            return
        }
        if (mSingleton != null && mSingleton !== this) {
            onComplete?.invoke()
            return
        }
        if (nativeShutdownCompleted) {
            onComplete?.invoke()
            return
        }
        onComplete?.let(nativeShutdownCallbacks::add)
        if (nativeShutdownStarted) return
        nativeShutdownStarted = true
        nativeShutdownInFlight = true
        mHasNativeShutdown = true

        val mainThread = mMainThread
        val timeoutMs = nativeShutdownTimeoutMs()
        Thread({
            var shutdownSucceeded = false
            try {
                if (mainThread != null) {
                    // The core accepts a quit only while its run is alive: ask again until the thread ends, which
                    // also covers a quit that arrives just before the run starts.
                    val deadline = SystemClock.elapsedRealtime() + timeoutMs
                    while (mainThread.isAlive) {
                        val left = deadline - SystemClock.elapsedRealtime()
                        if (left <= 0) break
                        sendQuitForShutdown()
                        mainThread.join(minOf(left, QUIT_RETRY_MS))
                    }
                }
                if (mainThread?.isAlive == true) {
                    Log.w(TAG, "The session thread did not stop in time; skipping quitAfterShutdown() to avoid destroying native state while game threads are still running")
                } else {
                    quitAfterShutdown()
                    shutdownSucceeded = true
                }
            } catch (e: InterruptedException) {
                Thread.currentThread().interrupt()
                Log.w(TAG, "Interrupted while stopping the session thread", e)
            } finally {
                shutdownHandler.post {
                    if (mMainThread === mainThread && mainThread?.isAlive != true) mMainThread = null
                    nativeShutdownInFlight = mainThread?.isAlive == true
                    nativeShutdownCompleted = true
                    nativeShutdownSucceeded = shutdownSucceeded
                    val callbacks = nativeShutdownCallbacks.toList()
                    nativeShutdownCallbacks.clear()
                    callbacks.forEach { it() }
                }
            }
        }, "SessionShutdown").start()
    }

    @Deprecated("Deprecated in Java")
    @SuppressLint("GestureBackNavigation")
    override fun onBackPressed() {
        if (!isFinishing) {
            @Suppress("DEPRECATION")
            super.onBackPressed()
        }
    }

    fun pressBackButton() {
        runOnUiThread {
            if (!isFinishing) {
                superOnBackPressed()
            }
        }
    }

    open fun superOnBackPressed() {
        @Suppress("DEPRECATION")
        super.onBackPressed()
    }

    /**
     * Gives a subclass first chance to translate keyboard loss into its own
     * native IME protocol. Returning true means the request was fully handled.
     */
    open fun onScreenKeyboardFocusLost(): Boolean = false

    /** Lets the emulator deliver Enter to the Vita service before hiding the IME. */
    open fun onScreenKeyboardSubmit(): Boolean = false
    open fun onScreenKeyboardReturn(): Boolean = onScreenKeyboardSubmit()

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        val keyCode = event.keyCode
        if (keyCode == KeyEvent.KEYCODE_VOLUME_DOWN ||
            keyCode == KeyEvent.KEYCODE_VOLUME_UP ||
            keyCode == KeyEvent.KEYCODE_CAMERA ||
            keyCode == KeyEvent.KEYCODE_ZOOM_IN ||
            keyCode == KeyEvent.KEYCODE_ZOOM_OUT
        ) {
            return false
        }
        mDispatchingKeyEvent = true
        val result = super.dispatchKeyEvent(event)
        mDispatchingKeyEvent = false
        return result
    }

    protected open fun onUnhandledMessage(command: Int, param: Any?): Boolean = false

    @Suppress("PLATFORM_CLASS_MAPPED_TO_KOTLIN") // wait/notify need java.lang.Object
    protected open fun sendCommand(command: Int, data: Any?): Boolean {
        val msg = commandHandler.obtainMessage().apply {
            arg1 = command
            obj = data
        }
        val result = commandHandler.sendMessage(msg)

        // Lifecycle/fullscreen requests also arrive on this Handler's UI thread.
        // Waiting there blocks both the queued command and surfaceChanged(), so
        // every request pays the full 500 ms timeout before the first frame.
        // Keep the bounded resize wait for native callers only; UI commands
        // remain queued in their original order and return to the Looper.
        if (command == COMMAND_CHANGE_WINDOW_STYLE && Looper.myLooper() != commandHandler.looper) {
            var shouldWait = false

            if (data is Int) {
                @Suppress("DEPRECATION")
                val display = (getSystemService(Context.WINDOW_SERVICE) as WindowManager).defaultDisplay
                val realMetrics = DisplayMetrics()
                @Suppress("DEPRECATION")
                display.getRealMetrics(realMetrics)

                val surface = mSurface
                val fullscreenLayout = surface != null &&
                    realMetrics.widthPixels == surface.width &&
                    realMetrics.heightPixels == surface.height

                shouldWait = if (data == 1) {
                    !fullscreenLayout
                } else {
                    fullscreenLayout
                }
            }

            val context = getContext()
            if (shouldWait) {
                synchronized(context) {
                    try {
                        (context as java.lang.Object).wait(500)
                    } catch (ie: InterruptedException) {
                        ie.printStackTrace()
                    }
                }
            }
        }

        return result
    }

    var commandHandler: Handler = HostCommandHandler()

    private val rehideSystemUi = Runnable {
        val flags = View.SYSTEM_UI_FLAG_FULLSCREEN or
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
            View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or
            View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION or
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE or
            View.INVISIBLE
        @Suppress("DEPRECATION")
        window.decorView.systemUiVisibility = flags
    }

    @Suppress("DEPRECATION")
    override fun onSystemUiVisibilityChange(visibility: Int) {
        if (mFullscreenModeActive &&
            ((visibility and View.SYSTEM_UI_FLAG_FULLSCREEN) == 0 ||
                (visibility and View.SYSTEM_UI_FLAG_HIDE_NAVIGATION) == 0)
        ) {
            val handler = window.decorView.handler
            if (handler != null) {
                handler.removeCallbacks(rehideSystemUi)
                handler.postDelayed(rehideSystemUi, 2000)
            }
        }
    }

    class HostCommandHandler : Handler(Looper.getMainLooper()) {
        @Suppress("DEPRECATION")
        override fun handleMessage(msg: Message) {
            val context = mSingleton
            if (context == null) {
                Log.e(TAG, "error handling message, no session activity")
                return
            }

            when (msg.arg1) {
                COMMAND_CHANGE_TITLE -> context.title = msg.obj as String
                COMMAND_CHANGE_WINDOW_STYLE -> {
                    val window: Window? = context.window
                    if (window != null) {
                        if (msg.obj is Int && msg.obj as Int != 0) {
                            val flags = View.SYSTEM_UI_FLAG_FULLSCREEN or
                                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or
                                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
                                View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or
                                View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION or
                                View.SYSTEM_UI_FLAG_LAYOUT_STABLE or
                                View.INVISIBLE
                            window.decorView.systemUiVisibility = flags
                            window.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN)
                            window.clearFlags(WindowManager.LayoutParams.FLAG_FORCE_NOT_FULLSCREEN)
                            mFullscreenModeActive = true
                        } else {
                            val flags = View.SYSTEM_UI_FLAG_LAYOUT_STABLE or View.SYSTEM_UI_FLAG_VISIBLE
                            window.decorView.systemUiVisibility = flags
                            window.addFlags(WindowManager.LayoutParams.FLAG_FORCE_NOT_FULLSCREEN)
                            window.clearFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN)
                            mFullscreenModeActive = false
                        }
                        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                            val attributes = window.attributes
                            attributes.layoutInDisplayCutoutMode =
                                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                            window.attributes = attributes
                        }
                    }
                }
                COMMAND_TEXTEDIT_HIDE -> {
                    mTextEdit?.let { textEdit ->
                        textEdit.layoutParams = RelativeLayout.LayoutParams(0, 0)
                        val imm = context.getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
                        imm?.hideSoftInputFromWindow(textEdit.windowToken, 0)
                        mScreenKeyboardShown = false
                        mSurface?.requestFocus()
                    }
                }
                COMMAND_SET_KEEP_SCREEN_ON -> {
                    val window: Window? = context.window
                    if (window != null) {
                        if (msg.obj is Int && msg.obj as Int != 0) {
                            window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                        } else {
                            window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                        }
                    }
                }
                else -> {
                    if (!context.onUnhandledMessage(msg.arg1, msg.obj)) {
                        Log.e(TAG, "error handling message, command is ${msg.arg1}")
                    }
                }
            }
        }
    }

    class ShowTextInputTask(
        var inputType: Int,
        var x: Int,
        var y: Int,
        w: Int,
        h: Int,
    ) : Runnable {
        companion object {
            private const val HEIGHT_PADDING = 15
        }

        var w: Int = if (w <= 0) 1 else w
        var h: Int = if (h + HEIGHT_PADDING <= 0) 1 - HEIGHT_PADDING else h

        override fun run() {
            val context = mSingleton ?: return
            val params = RelativeLayout.LayoutParams(w, h + HEIGHT_PADDING).apply {
                leftMargin = x
                topMargin = y
            }

            val textEdit = if (mTextEdit == null) {
                HostTextEdit(context).also {
                    mTextEdit = it
                    mLayout?.addView(it, params)
                }
            } else {
                mTextEdit!!.apply {
                    layoutParams = params
                }
            }

            textEdit.setInputType(inputType)
            textEdit.visibility = View.VISIBLE
            textEdit.requestFocus()

            val imm = context.getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
            imm?.showSoftInput(textEdit, 0)
            mScreenKeyboardShown = true
        }
    }

    /** The session thread. */
    class HostMain : Runnable {
        override fun run() {
            try {
                android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_DISPLAY)
            } catch (e: Exception) {
                Log.v(TAG, "modify thread properties failed $e")
            }

            mSingleton?.main()

            val singleton = mSingleton
            if (singleton != null && !singleton.isFinishing) {
                mMainFinished = true
                // Coordinated exit owns navigation until the shutdown and its
                // callbacks complete. Finishing here can resume the library
                // while nativeShutdownInFlight still rejects a new session.
                if (!nativeShutdownInFlight) {
                    mMainThread = null
                    singleton.finish()
                }
            }
        }
    }
}
