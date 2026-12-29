// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev

import com.sbro.emucorev.core.AppMotion
import android.content.Context
import com.sbro.emucorev.core.InterfaceScale
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import android.annotation.SuppressLint
import android.content.res.Configuration
import android.graphics.drawable.ColorDrawable
import android.os.Bundle
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.fillMaxSize
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.core.splashscreen.SplashScreen.Companion.installSplashScreen
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import com.sbro.emucorev.core.KeyboardMouseManager
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.core.TvUiPolicy
import com.sbro.emucorev.tv.TvSupport
import com.sbro.emucorev.ui.common.ShoulderButtons
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.CustomizationPreferences
import com.sbro.emucorev.core.review.AndroidInAppReviewAttemptStore
import com.sbro.emucorev.core.review.GooglePlayInAppReviewClient
import com.sbro.emucorev.core.review.InAppReviewCoordinator
import com.sbro.emucorev.core.review.PlayTimeReviewProgressSource
import com.sbro.emucorev.navigation.AppNavigation
import com.sbro.emucorev.ui.common.ImmersiveMode
import com.sbro.emucorev.ui.theme.EmuCoreVTheme
import com.sbro.emucorev.ui.theme.ThemeMode
import com.sbro.emucorev.ui.theme.isDark
import com.sbro.emucorev.ui.theme.rememberAppliedThemePackage
import com.sbro.emucorev.ui.theme.rememberInstalledThemePackage
import com.sbro.emucorev.data.theme.ThemePackageRepository
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlin.time.Duration.Companion.milliseconds

open class MainActivity : ComponentActivity() {
    /** Whether a TV launcher opened the app; see [TvActivity]. */
    protected open val launchedFromTv: Boolean = false
    /** The window as Android describes it, without [InterfaceScale]. */
    private var windowConfiguration = Configuration()
    private lateinit var customizationPreferences: CustomizationPreferences
    private lateinit var inAppReviewCoordinator: InAppReviewCoordinator
    private var reviewPromptJob: Job? = null

    override fun attachBaseContext(newBase: Context) {
        windowConfiguration = Configuration(newBase.resources.configuration)
        super.attachBaseContext(InterfaceScale.wrap(newBase))
    }

    @SuppressLint("UseKtx")
    override fun onCreate(savedInstanceState: Bundle?) {
        val preferences = AppPreferences(this)
        customizationPreferences = CustomizationPreferences(this)
        preferences.applyAppLanguage()
        installSplashScreen()
        super.onCreate(savedInstanceState)
        handleNativeLibraryExit(intent)
        KeyboardMouseManager.ensureInitialized(this)
        inAppReviewCoordinator = InAppReviewCoordinator(
            progressSource = PlayTimeReviewProgressSource(applicationContext),
            store = AndroidInAppReviewAttemptStore(applicationContext),
            client = GooglePlayInAppReviewClient(this)
        )
        enterImmersiveMode()
        lifecycleScope.launch {
            customizationPreferences.settings.map { it.interfaceScalePercent }.distinctUntilChanged().collect { percent ->
                InterfaceScale.apply(this@MainActivity, windowConfiguration, percent / 100f)
            }
        }
        AppMotion.applyToDialogs(this)
        lifecycleScope.launch {
            customizationPreferences.animationSpeeds.collect { speeds ->
                AppMotion.apply(speeds)
                AppMotion.applyToDialogs(this@MainActivity)
            }
        }
        window.setBackgroundDrawable(ColorDrawable(resolveWindowBackground(preferences.themeMode)))
        lifecycleScope.launch {
            com.sbro.emucorev.core.AgeSignalsController.publishStored(preferences)
            // Once per process, after the first frames, only while resumed (Play may show a consent prompt).
            repeatOnLifecycle(Lifecycle.State.RESUMED) {
                delay(1500.milliseconds)
                com.sbro.emucorev.core.AgeSignalsController.run(
                    this@MainActivity, preferences, BuildConfig.DEBUG
                )
            }
        }

        setContent {
            val customization by customizationPreferences.settings.collectAsState()
            val themeMode by preferences.themeModeFlow.collectAsState(initial = preferences.themeMode)
            val savedThemePackage = rememberAppliedThemePackage(preferences)
            // A Store "Try on" shows an installed package for a moment without saving it.
            val tryOnPackageId by com.sbro.emucorev.ui.store.ThemeTryOn.packageId.collectAsState()
            val tryOnPackage = rememberInstalledThemePackage(tryOnPackageId)
            val themePackage = tryOnPackage ?: savedThemePackage
            val effectiveThemeMode = if (tryOnPackage != null) ThemeMode.PACKAGE else themeMode
            val tvInterfaceMode by preferences.tvInterfaceModeFlow.collectAsState(initial = preferences.tvInterfaceMode)
            val tvUiEnvironment = remember(tvInterfaceMode) {
                TvUiPolicy.resolve(applicationContext, tvInterfaceMode, launchedFromTv)
            }
            CompositionLocalProvider(LocalTvUiEnvironment provides tvUiEnvironment) {
            EmuCoreVTheme(
                themeMode = effectiveThemeMode,
                customization = customization,
                themePackage = themePackage
            ) {
                Surface(
                    modifier = Modifier.fillMaxSize(),
                    // Text drawn straight on a screen background reads on the background colors.
                    color = androidx.compose.material3.MaterialTheme.colorScheme.background,
                    contentColor = androidx.compose.material3.MaterialTheme.colorScheme.onBackground
                ) {
                    // System back takes the same path (and pop animation) as the in-app back buttons.
                    com.sbro.emucorev.navigation.UniformInAppBack(this@MainActivity) {
                        TvSupport { AppNavigation() }
                    }
                }
            }
            }
        }
        window.decorView.post(::enterImmersiveMode)
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        windowConfiguration = Configuration(newConfig)
        InterfaceScale.apply(this, windowConfiguration, InterfaceScale.current)
    }

    override fun onDestroy() {
        if (::customizationPreferences.isInitialized) {
            customizationPreferences.close()
        }
        super.onDestroy()
    }

    override fun onNewIntent(intent: android.content.Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        handleNativeLibraryExit(intent)
    }

    private fun handleNativeLibraryExit(intent: android.content.Intent?) {
        if (intent?.getBooleanExtra(com.sbro.emucorev.core.vita.NativeLibraryMode.EXIT_NATIVE_LIBRARY, false) == true) {
            com.sbro.emucorev.core.vita.NativeLibraryMode.setSelected(this, false)
            intent.removeExtra(com.sbro.emucorev.core.vita.NativeLibraryMode.EXIT_NATIVE_LIBRARY)
            // The native shell runs in its own process: titles it installed or deleted are
            // unknown to this process's library until it reloads.
            com.sbro.emucorev.core.InstallStateBus.notifyCompleted()
        }
    }

    override fun onResume() {
        super.onResume()
        if (com.sbro.emucorev.core.vita.NativeLibraryMode.available(this) &&
            getSharedPreferences("emucorev_library_ui", MODE_PRIVATE).getBoolean("shelf_mode", false)) {
            startActivity(com.sbro.emucorev.core.vita.NativeLibraryMode.intent(this))
            return
        }
        enterImmersiveMode()
        reviewPromptJob?.cancel()
        reviewPromptJob = lifecycleScope.launch {
            delay(REVIEW_PROMPT_DELAY_MS.milliseconds)
            if (lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)) {
                inAppReviewCoordinator.attempt()
            }
        }
    }

    override fun onPause() {
        KeyboardMouseManager.cancelBindingCapture()
        reviewPromptJob?.cancel()
        reviewPromptJob = null
        super.onPause()
    }

    @SuppressLint("RestrictedApi")
    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        return KeyboardMouseManager.handleKeyBindingCapture(event) ||
            ShoulderButtons.handle(event) ||
            super.dispatchKeyEvent(event)
    }

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
        return KeyboardMouseManager.handleMouseBindingCapture(event) || super.dispatchGenericMotionEvent(event)
    }

    override fun dispatchTouchEvent(event: MotionEvent): Boolean {
        return KeyboardMouseManager.handleMouseBindingCapture(event) || super.dispatchTouchEvent(event)
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            enterImmersiveMode()
        }
    }

    private fun enterImmersiveMode() {
        ImmersiveMode.apply(window)
    }

    private fun resolveWindowBackground(themeMode: ThemeMode): Int {
        val nightModeMask = resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK
        val systemDark = nightModeMask == Configuration.UI_MODE_NIGHT_YES
        val appliedPackage = if (themeMode == ThemeMode.PACKAGE) {
            val repository = ThemePackageRepository.getInstance(applicationContext)
            repository.find(AppPreferences(this).themePackageId)
        } else {
            null
        }
        val darkTheme = themeMode.isDark(systemDark, appliedPackage)
        return if (darkTheme) 0xFF000000.toInt() else 0xFFF4F7FB.toInt()
    }

    private companion object {
        const val REVIEW_PROMPT_DELAY_MS = 750L
    }
}
