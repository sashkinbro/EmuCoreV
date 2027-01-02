// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import com.sbro.emucorev.BuildConfig
import com.sbro.emucorev.data.PerformanceStatsPreferences
import java.io.File

// Defaults follow stock ECV unless EmuCoreV needs a mobile-safe runtime
// override in its own layer. The vanilla core stays untouched.
data class VitaCoreConfig(
    val validationLayer: Boolean = false,
    val logActiveShaders: Boolean = false,
    val logCompatWarn: Boolean = false,
    val pstvMode: Boolean = false,
    val customDriverName: String = "",
    val resolutionMultiplier: Float = 1.0f,
    val msaaSamples: Int = MSAA_OFF,
    // The accurate GPU paths (shader interlock, sync objects signalled from GPU completion, exact surface copies); off = faster.
    val highAccuracy: Boolean = true,
    val memoryMapping: String = GpuMemoryMapping.DEFAULT,
    val screenFilter: String = LiveGraphicsSettings.DEFAULT_SCREEN_FILTER,
    val frameGeneration: String = LiveGraphicsSettings.FRAME_GENERATION_OFF,
    val anisotropicFiltering: Int = 1,
    val asyncPipelineCompilation: Boolean = false,
    val showCompileShaders: Boolean = true,
    val importTextures: Boolean = false,
    val exportTextures: Boolean = false,
    val exportAsPng: Boolean = true,
    val enableGamepadOverlay: Boolean = true,
    val overlayShowTouchSwitch: Boolean = false,
    val overlayScale: Float = 0.9f,
    val overlayOpacity: Int = 100,
    val disableMotion: Boolean = false,
    val touchHaptics: Boolean = false,
    val touchHapticsPreset: Int = TOUCH_HAPTICS_PRESET_BALANCED,
    val touchHapticsStrength: Int = 60,
    val gyroMode: Int = GYRO_MODE_OFF,
    val gyroSensitivity: Int = 100,
    val gyroSmoothing: Int = 45,
    val gyroInvertX: Boolean = false,
    val gyroInvertY: Boolean = false,
    val analogMultiplier: Float = 1.0f,
    val gamepadDeadzone: Float = 0.15f,
    val gamepadTriggerThreshold: Float = 0.12f,
    val gamepadButtonProfile: String = GAMEPAD_PROFILE_STANDARD,
    val gamepadBindings: GamepadBindings = emptyMap(),
    val gamepadVibration: Boolean = true,
    val gamepadVibrationStrength: Int = 100,
    val deviceVibrationFallback: Boolean = true,
    val gamepadSwapSticks: Boolean = false,
    val gamepadInvertLeftX: Boolean = false,
    val gamepadInvertLeftY: Boolean = false,
    val gamepadInvertRightX: Boolean = false,
    val gamepadInvertRightY: Boolean = false,
    // Gamepad stick tuning (EmuCoreX): negative dead zone, anti-dead zone and response curve, per stick.
    val gamepadLeftStickNegativeDeadzone: Int = 0,
    val gamepadRightStickNegativeDeadzone: Int = 0,
    val gamepadLeftStickAntiDeadzone: Int = 0,
    val gamepadRightStickAntiDeadzone: Int = 0,
    val gamepadLeftStickCurve: Int = 100,
    val gamepadRightStickCurve: Int = 100,
    val aspectRatio: String = AspectRatio.AUTO.key,
    val frameLimit: Int = FrameLimit.AUTO,
    val vSync: Boolean = true,
    val audioVolume: Int = 100,
    // Microphone (sceAudioIn). Default on; the per-game profile overrides these like any other setting.
    val micEnabled: Boolean = true,
    val micGainPercent: Int = MIC_GAIN_DEFAULT,
    // Input device key ("<AudioDeviceInfo type>:<product name>"); blank = system default.
    val micInputDevice: String = "",
    val ngsEnable: Boolean = true,
    val sysButton: Int = 1,
    val sysLang: Int = 1,
    val archiveLog: Boolean = false,
    // spdlog level; the same build-dependent default as the core's CONFIG_DEFAULT_LOG_LEVEL (config.h)
    val logLevel: Int = if (BuildConfig.DEBUG) 3 else 6,
    val fileLoadingDelay: Int = 0,
    val shaderCache: Boolean = true,
    val psnSignedIn: Boolean = false,
    val httpEnable: Boolean = true,
    val enableCheats: Boolean = true,
    // Camera — type 2 uses the real camera; opaque white is the upstream fallback.
    val frontCameraType: Int = 2,
    val frontCameraId: String = "",
    val frontCameraImage: String = "",
    val frontCameraColor: Long = 0xFFFFFFFFL,
    val backCameraType: Int = 2,
    val backCameraId: String = "",
    val backCameraImage: String = "",
    val backCameraColor: Long = 0xFFFFFFFFL,
    // Misc upstream-aligned settings.
    val screenshotFormat: Int = SCREENSHOT_FORMAT_JPEG,
) {
    companion object {
        const val MSAA_OFF = 1
        val MSAA_SAMPLE_OPTIONS = listOf(MSAA_OFF, 2, 4)

        const val CAMERA_SOURCE_SOLID: Int = 0
        const val CAMERA_SOURCE_IMAGE: Int = 1
        const val CAMERA_SOURCE_REAL: Int = 2

        const val SCREENSHOT_FORMAT_NONE: Int = 0
        const val SCREENSHOT_FORMAT_JPEG: Int = 1
        const val SCREENSHOT_FORMAT_PNG: Int = 2

        const val GAMEPAD_PROFILE_STANDARD: String = "standard"
        const val GAMEPAD_PROFILE_SWAP_CROSS_CIRCLE: String = "swap-cross-circle"
        const val GAMEPAD_PROFILE_NINTENDO_FACE: String = "nintendo-face"

        const val TOUCH_HAPTICS_PRESET_SOFT: Int = 0
        const val TOUCH_HAPTICS_PRESET_BALANCED: Int = 1
        const val TOUCH_HAPTICS_PRESET_CRISP: Int = 2
        const val TOUCH_HAPTICS_PRESET_STRONG: Int = 3

        const val GYRO_MODE_OFF: Int = 0
        const val GYRO_MODE_AIM: Int = 1
        const val GYRO_MODE_STEERING: Int = 2
    }
}

class VitaCoreConfigRepository(private val context: Context) {

    // Mirror of the EmuCoreV-only keys (touch, gyro, gamepad, overlay, microphone, ...), which the native core drops
    // whenever it rewrites config.yml. Core keys live in config.yml alone: removing the file really returns them to
    // the defaults of the running build, nothing re-injects an old value.
    private val prefs = context.getSharedPreferences(PREFERENCES_NAME, Context.MODE_PRIVATE)

    private val configFile: File
        get() {
            val base = EmulatorStorage.runtimeRoot(context)
            return File(base, "config.yml")
        }

    fun load(): VitaCoreConfig = synchronized(CONFIG_IO_LOCK) {
        val fileValues = readKeyValues()
        PerformanceStatsPreferences(context).use { it.migrateLegacyCore(fileValues) }
        normalizeForBuild(decode(currentUserValues(fileValues)))
    }

    fun ensureDefaultsPersisted(): VitaCoreConfig = synchronized(CONFIG_IO_LOCK) {
        migrateLegacyConfigIfNeeded()
        val fileValues = readKeyValues()
        // The native core drops the schema marker with every other EmuCoreV-only key: the mirror keeps it durable.
        val storedSchemaVersion = maxOf(
            fileValues[SCHEMA_VERSION_KEY]?.toIntOrNull() ?: 0,
            prefs.getString(SCHEMA_VERSION_KEY, null)?.toIntOrNull() ?: 0
        )
        val hasStoredState = configFile.exists() || prefs.all.isNotEmpty()
        val userValues = if (hasStoredState && storedSchemaVersion < CONFIG_SCHEMA_VERSION) {
            // One-time migration: older builds wrote every key (and mirrored all of them), so a stale copy of an
            // old default looks like a choice. Keep what differs from today's default, reset the renderer,
            // accuracy and debug keys, drop keys that no longer exist.
            val legacy = legacyValues(fileValues)
            PerformanceStatsPreferences(context).use { it.migrateLegacyCore(legacy) }
            sanitize(legacy) - SCHEMA_RESET_KEYS - CHANGED_DEFAULT_KEYS
        } else {
            currentUserValues(fileValues)
        }
        val config = normalizeForBuild(decode(userValues))
        val wanted = storedValuesFor(config, passthroughOf(userValues))
        if (!configFile.exists() || fileValues != wanted || mirrorDiffers(wanted)) {
            write(wanted)
        }
        if (adoptDeviceSystemSettings()) decode(currentUserValues(readKeyValues())).let(::normalizeForBuild) else config
    }

    /**
     * The firmware system settings games read (SceSystemParam language, date format, time format), kept in
     * config.yml (sys-lang, sys-date-format, sys-time-format): one value shared by the app, the native shell's
     * Settings (Language, Date & Time) and the core.
     */
    data class SystemSettings(val language: Int, val dateFormat: Int, val timeFormat: Int)

    fun systemSettings(): SystemSettings = synchronized(CONFIG_IO_LOCK) {
        adoptDeviceSystemSettings()
        systemSettingsOf(readKeyValues())
    }

    fun saveSystemSettings(settings: SystemSettings) = synchronized(CONFIG_IO_LOCK) {
        val fileValues = readKeyValues()
        val userValues = currentUserValues(fileValues)
        val config = normalizeForBuild(decode(userValues)).copy(sysLang = settings.language)
        // The formats are core keys the app has no field for: they travel with the passthrough values.
        val passthrough = passthroughOf(userValues).toMutableMap()
        mapOf(DATE_FORMAT_KEY to settings.dateFormat, TIME_FORMAT_KEY to settings.timeFormat).forEach { (key, value) ->
            if (value.toString() == NativeCoreConfigDefaults.defaults[key]) passthrough.remove(key)
            else passthrough[key] = value.toString()
        }
        write(storedValuesFor(config, passthrough))
    }

    private fun systemSettingsOf(values: Map<String, String>): SystemSettings {
        fun value(key: String) = values[key]?.toIntOrNull() ?: NativeCoreConfigDefaults.defaults.getValue(key).toInt()
        return SystemSettings(value("sys-lang"), value(DATE_FORMAT_KEY), value(TIME_FORMAT_KEY))
    }

    /**
     * Once per installation the language, date and time format start from the Android settings, as the
     * Vita asks for them at its first start (an Android language the Vita lacks gives English); a value
     * already stored stays. True when it changed config.yml.
     */
    private fun adoptDeviceSystemSettings(): Boolean {
        // Its own preferences file: the config mirror is rewritten with every save.
        val marker = context.getSharedPreferences(DEVICE_SYSTEM_SETTINGS_PREFERENCES, Context.MODE_PRIVATE)
        if (marker.getBoolean(DEVICE_SYSTEM_SETTINGS_KEY, false)) return false
        val fileValues = readKeyValues()
        val stored = systemSettingsOf(fileValues)
        val order = android.text.format.DateFormat.getDateFormatOrder(context)
        val device = SystemSettings(
            language = com.sbro.emucorev.nativeui.VitaLanguage.forLocale(java.util.Locale.getDefault()),
            // SceSystemParamDateFormat: 0 YYYY/MM/DD, 1 DD/MM/YYYY, 2 MM/DD/YYYY.
            dateFormat = when (order.firstOrNull()) { 'y' -> 0; 'd' -> 1; else -> 2 },
            timeFormat = if (android.text.format.DateFormat.is24HourFormat(context)) 1 else 0,
        )
        val adopted = SystemSettings(
            if ("sys-lang" in fileValues) stored.language else device.language,
            if (DATE_FORMAT_KEY in fileValues) stored.dateFormat else device.dateFormat,
            if (TIME_FORMAT_KEY in fileValues) stored.timeFormat else device.timeFormat,
        )
        val changed = adopted != stored
        if (changed) saveSystemSettings(adopted)
        marker.edit().putBoolean(DEVICE_SYSTEM_SETTINGS_KEY, true).apply()
        return changed
    }

    fun save(inputConfig: VitaCoreConfig) = synchronized(CONFIG_IO_LOCK) {
        val config = normalizeForBuild(inputConfig)
        write(storedValuesFor(config, passthroughOf(sanitize(readKeyValues()))))
    }

    fun resetToDefaults(): VitaCoreConfig {
        val config = normalizeForBuild(defaultConfig())
        save(config)
        return config
    }

    /** A restored backup goes through the same path as every load: only choices are kept, older schemas are reset. */
    fun saveRestored(restored: VitaCoreConfig, schemaVersion: Int): VitaCoreConfig = synchronized(CONFIG_IO_LOCK) {
        val config = if (schemaVersion < CONFIG_SCHEMA_VERSION) resetKeys(restored, SCHEMA_RESET_KEYS + CHANGED_DEFAULT_KEYS) else restored
        save(config)
        load()
    }

    /**
     * A new core binary was installed: its generated state is cleared by [clearGeneratedState] (config.yml among it)
     * and only the user's choices come back, without the renderer, accuracy and debug keys whose meaning a new core
     * may have changed.
     */
    fun resetAfterCoreUpdate(clearGeneratedState: () -> Unit): VitaCoreConfig = synchronized(CONFIG_IO_LOCK) {
        ensureDefaultsPersisted() // an older schema is migrated first
        val kept = currentUserValues(readKeyValues()) - CORE_UPDATE_RESET_KEYS
        clearGeneratedState()
        val config = normalizeForBuild(decode(kept))
        write(storedValuesFor(config, passthroughOf(kept)))
        config
    }

    /** Values a stored file and mirror stand for: known keys only, a copy of a core default is not a choice. */
    private fun currentUserValues(fileValues: Map<String, String>): Map<String, String> {
        val values = mutableMapOf<String, String>()
        prefs.all.forEach { (key, value) -> if (value is String && key in APP_ONLY_KEYS) values[key] = value }
        values.putAll(fileValues)
        return sanitize(values)
    }

    /** Before schema 9 the mirror held every key; it is only read here, by the one-time migration. */
    private fun legacyValues(fileValues: Map<String, String>): MutableMap<String, String> {
        val values = mutableMapOf<String, String>()
        prefs.all.forEach { (key, value) -> if (value is String) values[key] = value }
        values.putAll(fileValues)
        return values
    }

    private fun sanitize(values: Map<String, String>): Map<String, String> = withAspectRatio(values).filter { (key, value) ->
        when {
            key in RETIRED_KEYS -> false
            key in managedKeys -> true
            key in NativeCoreConfigDefaults.sequenceKeys -> value.isNotEmpty() && value != "[]"
            key in NativeCoreConfigDefaults.forBuild -> !NativeCoreConfigDefaults.sameValue(value, NativeCoreConfigDefaults.forBuild.getValue(key))
            else -> false
        }
    }

    private fun withAspectRatio(values: Map<String, String>): Map<String, String> =
        if (values[STRETCH_KEY].toBooleanLikeOrNull() != true || "aspect-ratio" in values) values
        else values + ("aspect-ratio" to AspectRatio.STRETCH.key)

    private fun passthroughOf(values: Map<String, String>): Map<String, String> = values.filterKeys { it !in managedKeys }

    private fun storedValuesFor(config: VitaCoreConfig, passthrough: Map<String, String>): Map<String, String> {
        val values = passthrough.toMutableMap()
        values.putAll(userSetValues(config))
        values[SCHEMA_VERSION_KEY] = CONFIG_SCHEMA_VERSION.toString()
        return values
    }

    /** Keys whose value differs from the default: a key the user never changed follows the default of every build. */
    private fun userSetValues(config: VitaCoreConfig): Map<String, String> {
        val defaults = encodedDefaults()
        return encode(config).filter { (key, value) -> value != defaults[key] }
    }

    private fun mirrorDiffers(values: Map<String, String>): Boolean {
        val expected = values.filterKeys { it in APP_ONLY_KEYS || it == SCHEMA_VERSION_KEY }
        val mirrored = prefs.all
        return mirrored.size != expected.size || expected.any { (key, value) -> mirrored[key] != value }
    }

    private fun write(values: Map<String, String>) {
        val content = buildString {
            appendLine("# EmuCoreV overrides for the ECV core: only values that differ from the defaults")
            values.toSortedMap().forEach { (key, value) ->
                appendLine("$key: ${formatYamlScalar(value)}")
            }
        }
        AtomicTextFile.write(configFile, content)
        prefs.edit().apply {
            clear()
            values.forEach { (key, value) -> if (key in APP_ONLY_KEYS || key == SCHEMA_VERSION_KEY) putString(key, value) }
        }.apply()
    }

    private fun resetKeys(config: VitaCoreConfig, keys: Set<String>): VitaCoreConfig {
        val defaults = encodedDefaults()
        val values = encode(config).toMutableMap()
        keys.forEach { key -> defaults[key]?.let { values[key] = it } }
        return normalizeForBuild(decode(values))
    }

    private fun encodedDefaults(): Map<String, String> = encode(normalizeForBuild(defaultConfig()))

    private fun decode(values: Map<String, String>): VitaCoreConfig {
        val defaults = defaultConfig()
        return VitaCoreConfig(
            validationLayer = values["validation-layer"]?.toBooleanStrictOrNull() ?: defaults.validationLayer,
            logActiveShaders = values["log-active-shaders"]?.toBooleanStrictOrNull() ?: defaults.logActiveShaders,
            logCompatWarn = values["log-compat-warn"]?.toBooleanStrictOrNull() ?: defaults.logCompatWarn,
            pstvMode = values["pstv-mode"]?.toBooleanStrictOrNull() ?: defaults.pstvMode,
            customDriverName = values["custom-driver-name"].sanitizeNullableString() ?: defaults.customDriverName,
            resolutionMultiplier = values["resolution-multiplier"]?.toFloatOrNull() ?: defaults.resolutionMultiplier,
            msaaSamples = values["msaa-samples"]?.toIntOrNull() ?: defaults.msaaSamples,
            highAccuracy = values["high-accuracy"]?.toBooleanStrictOrNull() ?: defaults.highAccuracy,
            memoryMapping = GpuMemoryMapping.normalize(values["memory-mapping"] ?: defaults.memoryMapping),
            screenFilter = values["screen-filter"] ?: defaults.screenFilter,
            frameGeneration = values["frame-generation"] ?: defaults.frameGeneration,
            anisotropicFiltering = values["anisotropic-filtering"]?.toIntOrNull() ?: defaults.anisotropicFiltering,
            asyncPipelineCompilation = values["async-pipeline-compilation"]?.toBooleanStrictOrNull() ?: defaults.asyncPipelineCompilation,
            showCompileShaders = values["show-compile-shaders"]?.toBooleanStrictOrNull() ?: defaults.showCompileShaders,
            importTextures = values["import-textures"]?.toBooleanStrictOrNull() ?: defaults.importTextures,
            exportTextures = values["export-textures"]?.toBooleanStrictOrNull() ?: defaults.exportTextures,
            exportAsPng = values["export-as-png"]?.toBooleanStrictOrNull() ?: defaults.exportAsPng,
            enableGamepadOverlay = values["enable-gamepad-overlay"]?.toBooleanStrictOrNull() ?: defaults.enableGamepadOverlay,
            overlayShowTouchSwitch = values["overlay-show-touch-switch"]?.toBooleanStrictOrNull() ?: defaults.overlayShowTouchSwitch,
            overlayScale = values["overlay-scale"]?.toFloatOrNull() ?: defaults.overlayScale,
            overlayOpacity = values["overlay-opacity"]?.toIntOrNull() ?: defaults.overlayOpacity,
            disableMotion = values["disable-motion"]?.toBooleanStrictOrNull() ?: defaults.disableMotion,
            touchHaptics = values["touch-haptics"]?.toBooleanStrictOrNull() ?: defaults.touchHaptics,
            touchHapticsPreset = values["touch-haptics-preset"]?.toIntOrNull() ?: defaults.touchHapticsPreset,
            touchHapticsStrength = values["touch-haptics-strength"]?.toIntOrNull() ?: defaults.touchHapticsStrength,
            gyroMode = values["gyro-mode"]?.toIntOrNull() ?: defaults.gyroMode,
            gyroSensitivity = values["gyro-sensitivity"]?.toIntOrNull() ?: defaults.gyroSensitivity,
            gyroSmoothing = values["gyro-smoothing"]?.toIntOrNull() ?: defaults.gyroSmoothing,
            gyroInvertX = values["gyro-invert-x"]?.toBooleanStrictOrNull() ?: defaults.gyroInvertX,
            gyroInvertY = values["gyro-invert-y"]?.toBooleanStrictOrNull() ?: defaults.gyroInvertY,
            analogMultiplier = values["controller-analog-multiplier"]?.toFloatOrNull() ?: defaults.analogMultiplier,
            gamepadDeadzone = values["gamepad-deadzone"]?.toFloatOrNull() ?: defaults.gamepadDeadzone,
            gamepadTriggerThreshold = values["gamepad-trigger-threshold"]?.toFloatOrNull() ?: defaults.gamepadTriggerThreshold,
            gamepadButtonProfile = normalizeGamepadProfile(values["gamepad-button-profile"] ?: defaults.gamepadButtonProfile),
            gamepadBindings = GamepadBindingRules.decode(values["gamepad-bindings"]),
            gamepadVibration = values["gamepad-vibration"]?.toBooleanStrictOrNull() ?: defaults.gamepadVibration,
            gamepadVibrationStrength = values["gamepad-vibration-strength"]?.toIntOrNull() ?: defaults.gamepadVibrationStrength,
            deviceVibrationFallback = values["device-vibration-fallback"]?.toBooleanStrictOrNull() ?: defaults.deviceVibrationFallback,
            gamepadSwapSticks = values["gamepad-swap-sticks"]?.toBooleanStrictOrNull() ?: defaults.gamepadSwapSticks,
            gamepadInvertLeftX = values["gamepad-invert-left-x"]?.toBooleanStrictOrNull() ?: defaults.gamepadInvertLeftX,
            gamepadInvertLeftY = values["gamepad-invert-left-y"]?.toBooleanStrictOrNull() ?: defaults.gamepadInvertLeftY,
            gamepadInvertRightX = values["gamepad-invert-right-x"]?.toBooleanStrictOrNull() ?: defaults.gamepadInvertRightX,
            gamepadInvertRightY = values["gamepad-invert-right-y"]?.toBooleanStrictOrNull() ?: defaults.gamepadInvertRightY,
            gamepadLeftStickNegativeDeadzone = (values["gamepad-left-stick-negative-deadzone"]?.toIntOrNull() ?: defaults.gamepadLeftStickNegativeDeadzone).coerceIn(0, 30),
            gamepadRightStickNegativeDeadzone = (values["gamepad-right-stick-negative-deadzone"]?.toIntOrNull() ?: defaults.gamepadRightStickNegativeDeadzone).coerceIn(0, 30),
            gamepadLeftStickAntiDeadzone = (values["gamepad-left-stick-anti-deadzone"]?.toIntOrNull() ?: defaults.gamepadLeftStickAntiDeadzone).coerceIn(0, 50),
            gamepadRightStickAntiDeadzone = (values["gamepad-right-stick-anti-deadzone"]?.toIntOrNull() ?: defaults.gamepadRightStickAntiDeadzone).coerceIn(0, 50),
            gamepadLeftStickCurve = (values["gamepad-left-stick-curve"]?.toIntOrNull() ?: defaults.gamepadLeftStickCurve).coerceIn(50, 200),
            gamepadRightStickCurve = (values["gamepad-right-stick-curve"]?.toIntOrNull() ?: defaults.gamepadRightStickCurve).coerceIn(50, 200),
            aspectRatio = values["aspect-ratio"] ?: defaults.aspectRatio,
            frameLimit = FrameLimit.normalize(values["frame-limit"]?.toIntOrNull() ?: defaults.frameLimit),
            vSync = values["v-sync"]?.toBooleanStrictOrNull() ?: defaults.vSync,
            audioVolume = values["audio-volume"]?.toIntOrNull() ?: defaults.audioVolume,
            micEnabled = values["mic-enabled"]?.toBooleanStrictOrNull() ?: defaults.micEnabled,
            micGainPercent = values["mic-gain"]?.toIntOrNull() ?: defaults.micGainPercent,
            micInputDevice = values["mic-input-device"].sanitizeNullableString().orEmpty(),
            ngsEnable = values["ngs-enable"]?.toBooleanStrictOrNull() ?: defaults.ngsEnable,
            sysButton = values["sys-button"]?.toIntOrNull() ?: defaults.sysButton,
            sysLang = values["sys-lang"]?.toIntOrNull() ?: defaults.sysLang,
            archiveLog = values["archive-log"]?.toBooleanStrictOrNull() ?: defaults.archiveLog,
            logLevel = normalizeLogLevel(values["log-level"]?.toIntOrNull() ?: defaults.logLevel),
            fileLoadingDelay = values["file-loading-delay"]?.toIntOrNull() ?: defaults.fileLoadingDelay,
            shaderCache = values["shader-cache"]?.toBooleanStrictOrNull() ?: defaults.shaderCache,
            psnSignedIn = values["psn-signed-in"].toBooleanLikeOrNull() ?: defaults.psnSignedIn,
            httpEnable = values["http-enable"]?.toBooleanStrictOrNull() ?: defaults.httpEnable,
            enableCheats = values["enable-cheats"]?.toBooleanStrictOrNull() ?: defaults.enableCheats,
            frontCameraType = values["front-camera-type"]?.toIntOrNull() ?: defaults.frontCameraType,
            frontCameraId = values["front-camera-id"].sanitizeNullableString().orEmpty(),
            frontCameraImage = values["front-camera-image"].sanitizeNullableString().orEmpty(),
            frontCameraColor = values["front-camera-color"]?.toLongOrNull() ?: defaults.frontCameraColor,
            backCameraType = values["back-camera-type"]?.toIntOrNull() ?: defaults.backCameraType,
            backCameraId = values["back-camera-id"].sanitizeNullableString().orEmpty(),
            backCameraImage = values["back-camera-image"].sanitizeNullableString().orEmpty(),
            backCameraColor = values["back-camera-color"]?.toLongOrNull() ?: defaults.backCameraColor,
            screenshotFormat = values["screenshot-format"]?.toIntOrNull() ?: defaults.screenshotFormat,
        )
    }

    private fun encode(config: VitaCoreConfig): Map<String, String> {
        val values = linkedMapOf<String, String>()
        values["validation-layer"] = config.validationLayer.toString()
        values["log-active-shaders"] = config.logActiveShaders.toString()
        values["log-compat-warn"] = config.logCompatWarn.toString()
        values["pstv-mode"] = config.pstvMode.toString()
        values["custom-driver-name"] = config.customDriverName.sanitizeNullableString().orEmpty()
        values["resolution-multiplier"] = formatFloat(config.resolutionMultiplier)
        values["msaa-samples"] = config.msaaSamples.toString()
        values["high-accuracy"] = config.highAccuracy.toString()
        values["memory-mapping"] = GpuMemoryMapping.normalize(config.memoryMapping)
        values["screen-filter"] = config.screenFilter
        values["frame-generation"] = config.frameGeneration
        values["anisotropic-filtering"] = config.anisotropicFiltering.toString()
        values["async-pipeline-compilation"] = config.asyncPipelineCompilation.toString()
        values["show-compile-shaders"] = config.showCompileShaders.toString()
        values["import-textures"] = config.importTextures.toString()
        values["export-textures"] = config.exportTextures.toString()
        values["export-as-png"] = config.exportAsPng.toString()
        values["enable-gamepad-overlay"] = config.enableGamepadOverlay.toString()
        values["overlay-show-touch-switch"] = config.overlayShowTouchSwitch.toString()
        values["overlay-scale"] = formatFloat(config.overlayScale)
        values["overlay-opacity"] = config.overlayOpacity.toString()
        values["disable-motion"] = config.disableMotion.toString()
        values["touch-haptics"] = config.touchHaptics.toString()
        values["touch-haptics-preset"] = config.touchHapticsPreset.toString()
        values["touch-haptics-strength"] = config.touchHapticsStrength.toString()
        values["gyro-mode"] = config.gyroMode.toString()
        values["gyro-sensitivity"] = config.gyroSensitivity.toString()
        values["gyro-smoothing"] = config.gyroSmoothing.toString()
        values["gyro-invert-x"] = config.gyroInvertX.toString()
        values["gyro-invert-y"] = config.gyroInvertY.toString()
        values["controller-analog-multiplier"] = formatFloat(config.analogMultiplier)
        values["gamepad-deadzone"] = formatFloat(config.gamepadDeadzone)
        values["gamepad-trigger-threshold"] = formatFloat(config.gamepadTriggerThreshold)
        values["gamepad-button-profile"] = normalizeGamepadProfile(config.gamepadButtonProfile)
        values["gamepad-bindings"] = GamepadBindingRules.encode(config.gamepadBindings)
        values["gamepad-vibration"] = config.gamepadVibration.toString()
        values["gamepad-vibration-strength"] = config.gamepadVibrationStrength.toString()
        values["device-vibration-fallback"] = config.deviceVibrationFallback.toString()
        values["gamepad-swap-sticks"] = config.gamepadSwapSticks.toString()
        values["gamepad-invert-left-x"] = config.gamepadInvertLeftX.toString()
        values["gamepad-invert-left-y"] = config.gamepadInvertLeftY.toString()
        values["gamepad-invert-right-x"] = config.gamepadInvertRightX.toString()
        values["gamepad-invert-right-y"] = config.gamepadInvertRightY.toString()
        values["gamepad-left-stick-negative-deadzone"] = config.gamepadLeftStickNegativeDeadzone.toString()
        values["gamepad-right-stick-negative-deadzone"] = config.gamepadRightStickNegativeDeadzone.toString()
        values["gamepad-left-stick-anti-deadzone"] = config.gamepadLeftStickAntiDeadzone.toString()
        values["gamepad-right-stick-anti-deadzone"] = config.gamepadRightStickAntiDeadzone.toString()
        values["gamepad-left-stick-curve"] = config.gamepadLeftStickCurve.toString()
        values["gamepad-right-stick-curve"] = config.gamepadRightStickCurve.toString()
        values["aspect-ratio"] = config.aspectRatio
        values["frame-limit"] = FrameLimit.normalize(config.frameLimit).toString()
        values["v-sync"] = config.vSync.toString()
        values["audio-volume"] = config.audioVolume.toString()
        values["mic-enabled"] = config.micEnabled.toString()
        values["mic-gain"] = config.micGainPercent.toString()
        values["mic-input-device"] = config.micInputDevice
        values["ngs-enable"] = config.ngsEnable.toString()
        values["sys-button"] = config.sysButton.toString()
        values["sys-lang"] = config.sysLang.toString()
        values["archive-log"] = config.archiveLog.toString()
        values["log-level"] = normalizeLogLevel(config.logLevel).toString()
        values["file-loading-delay"] = config.fileLoadingDelay.toString()
        values["shader-cache"] = config.shaderCache.toString()
        values["psn-signed-in"] = if (config.psnSignedIn) "1" else "0"
        values["http-enable"] = config.httpEnable.toString()
        values["enable-cheats"] = config.enableCheats.toString()
        values["front-camera-type"] = config.frontCameraType.toString()
        values["front-camera-id"] = config.frontCameraId
        values["front-camera-image"] = config.frontCameraImage
        values["front-camera-color"] = config.frontCameraColor.toString()
        values["back-camera-type"] = config.backCameraType.toString()
        values["back-camera-id"] = config.backCameraId
        values["back-camera-image"] = config.backCameraImage
        values["back-camera-color"] = config.backCameraColor.toString()
        values["screenshot-format"] = config.screenshotFormat.toString()
        return values
    }

    private fun readKeyValues(): Map<String, String> = synchronized(CONFIG_IO_LOCK) {
        if (!configFile.exists()) return emptyMap()
        // A restore or another process may replace/remove the file after the existence check.
        val lines = try {
            configFile.readLines()
        } catch (_: java.io.FileNotFoundException) {
            return emptyMap()
        }
        lines
            .map(String::trim)
            .filter { it.isNotEmpty() && !it.startsWith("#") && !it.startsWith("-") && ":" in it }
            .associate { line ->
                val index = line.indexOf(':')
                val key = line.substring(0, index).trim()
                key to parseYamlScalar(line.substring(index + 1).trim())
            }
            .filterValues(String::isNotEmpty)
    }

    private fun String?.sanitizeNullableString(): String? {
        val normalized = this?.trim()?.takeIf(String::isNotBlank)
        return normalized?.takeUnless { it.equals("null", ignoreCase = true) }
    }

    private fun String?.toBooleanLikeOrNull(): Boolean? {
        return when (this?.trim()?.lowercase()) {
            "true", "1" -> true
            "false", "0" -> false
            else -> null
        }
    }

    private fun formatFloat(value: Float): String {
        val normalized = if (value % 1f == 0f) value.toInt().toString() else value.toString()
        return normalized
    }

    /** The other way round of [formatYamlScalar]; the core writes names in either kind of quotes. */
    private fun parseYamlScalar(text: String): String = when {
        text.length >= 2 && text.startsWith('"') && text.endsWith('"') ->
            Regex("""\\(.)""").replace(text.substring(1, text.length - 1)) { it.groupValues[1] }
        text.length >= 2 && text.startsWith('\'') && text.endsWith('\'') -> text.substring(1, text.length - 1).replace("''", "'")
        else -> text
    }

    private fun formatYamlScalar(value: String): String {
        val needsQuotes = value.isEmpty() ||
            value != value.trim() ||
            value.any { it in ":#\"\\" } ||
            value.first() in "'`!&*%@|>?{}-," && value.toDoubleOrNull() == null ||
            value.equals("null", ignoreCase = true)
        if (!needsQuotes) return value

        val escaped = value
            .replace("\\", "\\\\")
            .replace("\"", "\\\"")
        return "\"$escaped\""
    }

    private fun normalizeLogLevel(level: Int): Int {
        return level.coerceIn(0, 6)
    }

    private fun normalizeForBuild(config: VitaCoreConfig): VitaCoreConfig {
        val diagnosticsEnabled = config.logActiveShaders ||
            config.logCompatWarn ||
            config.archiveLog
        val normalizedLogLevel = when {
            !BuildConfig.DEBUG -> RELEASE_LOG_LEVEL
            diagnosticsEnabled -> normalizeLogLevel(config.logLevel).coerceAtMost(DIAGNOSTIC_LOG_LEVEL)
            // Debug builds always log at least warnings (unimplemented calls, GPU errors).
            else -> normalizeLogLevel(config.logLevel).coerceAtMost(DEFAULT_DEBUG_LOG_LEVEL)
        }
        return config.copy(
            validationLayer = BuildConfig.DEBUG && config.validationLayer,
            logActiveShaders = BuildConfig.DEBUG && config.logActiveShaders,
            logCompatWarn = BuildConfig.DEBUG && config.logCompatWarn,
            archiveLog = BuildConfig.DEBUG && config.archiveLog,
            gamepadDeadzone = config.gamepadDeadzone.coerceIn(0f, 0.45f),
            gamepadTriggerThreshold = config.gamepadTriggerThreshold.coerceIn(0f, 0.9f),
            gamepadButtonProfile = normalizeGamepadProfile(config.gamepadButtonProfile),
            gamepadVibrationStrength = config.gamepadVibrationStrength.coerceIn(0, 100),
            touchHapticsPreset = config.touchHapticsPreset.coerceIn(
                VitaCoreConfig.TOUCH_HAPTICS_PRESET_SOFT,
                VitaCoreConfig.TOUCH_HAPTICS_PRESET_STRONG
            ),
            touchHapticsStrength = config.touchHapticsStrength.coerceIn(10, 100),
            gyroMode = config.gyroMode.coerceIn(
                VitaCoreConfig.GYRO_MODE_OFF,
                VitaCoreConfig.GYRO_MODE_STEERING
            ),
            gyroSensitivity = config.gyroSensitivity.coerceIn(25, 300),
            gyroSmoothing = config.gyroSmoothing.coerceIn(0, 90),
            frameLimit = FrameLimit.normalize(config.frameLimit),
            logLevel = normalizedLogLevel
        ).clampedToUiRanges()
    }

    private fun normalizeGamepadProfile(profile: String): String {
        return when (profile) {
            VitaCoreConfig.GAMEPAD_PROFILE_SWAP_CROSS_CIRCLE,
            VitaCoreConfig.GAMEPAD_PROFILE_NINTENDO_FACE -> profile
            else -> VitaCoreConfig.GAMEPAD_PROFILE_STANDARD
        }
    }

    private fun migrateLegacyConfigIfNeeded() {
        val legacy = File(EmulatorStorage.vitaRoot(context), "config.yml")
        val target = configFile
        if (legacy.exists() && !target.exists()) {
            val _ = runCatching {
                target.parentFile?.mkdirs()
                legacy.copyTo(target, overwrite = false)
                legacy.delete()
            }
        }
    }

    private fun defaultConfig(): VitaCoreConfig = VitaCoreConfig()

    private val managedKeys: Set<String> get() = MANAGED_KEYS

    companion object {
        private const val PREFERENCES_NAME = "emucorev_ui_config"
        private val CONFIG_IO_LOCK = Any()
        // 0 = TRACE. EmuCoreV keeps debug gameplay at warnings so logcat/file flushing does not make debug builds
        // untestable; the Settings diagnostics toggles opt into DEBUG when needed.
        private const val DIAGNOSTIC_LOG_LEVEL = 1
        private const val DEFAULT_DEBUG_LOG_LEVEL = 3
        private const val RELEASE_LOG_LEVEL = 6

        /**
         * Version of the stored config and of the "core" part of a settings backup. Bump it when stored values must be
         * re-examined; the one-time migration in ensureDefaultsPersisted (and a restore of an older backup) then
         * resets [SCHEMA_RESET_KEYS].
         */
        const val CONFIG_SCHEMA_VERSION = 9
        /** The switch before the picture had a choice of proportions; a stretched one stays stretched. */
        private const val STRETCH_KEY = "stretch_the_display_area"
        private const val SCHEMA_VERSION_KEY = "config-schema-version"
        private const val DATE_FORMAT_KEY = "sys-date-format"
        private const val TIME_FORMAT_KEY = "sys-time-format"
        /** Set once the system settings were taken from the Android settings. */
        private const val DEVICE_SYSTEM_SETTINGS_PREFERENCES = "emucorev_system_settings"
        private const val DEVICE_SYSTEM_SETTINGS_KEY = "from-device"

        /** Every key the app reads and writes (VitaCoreConfig fields), core and EmuCoreV-only alike. */
        internal val MANAGED_KEYS: Set<String> = linkedSetOf(
            "validation-layer", "log-active-shaders", "log-compat-warn", "pstv-mode",
            "custom-driver-name", "resolution-multiplier", "msaa-samples", "high-accuracy", "memory-mapping",
            "screen-filter", "frame-generation", "anisotropic-filtering", "async-pipeline-compilation",
            "show-compile-shaders", "import-textures", "export-textures", "export-as-png",
            "enable-gamepad-overlay", "overlay-show-touch-switch", "overlay-scale",
            "overlay-opacity", "disable-motion", "touch-haptics", "touch-haptics-preset", "touch-haptics-strength",
            "gyro-mode", "gyro-sensitivity", "gyro-smoothing", "gyro-invert-x", "gyro-invert-y",
            "controller-analog-multiplier", "gamepad-deadzone", "gamepad-trigger-threshold", "gamepad-button-profile",
            "gamepad-bindings",
            "gamepad-vibration", "gamepad-vibration-strength", "device-vibration-fallback", "gamepad-swap-sticks",
            "gamepad-invert-left-x", "gamepad-invert-left-y", "gamepad-invert-right-x", "gamepad-invert-right-y",
            "gamepad-left-stick-negative-deadzone", "gamepad-right-stick-negative-deadzone", "gamepad-left-stick-anti-deadzone", "gamepad-right-stick-anti-deadzone", "gamepad-left-stick-curve", "gamepad-right-stick-curve",
            "aspect-ratio", "frame-limit", "v-sync", "audio-volume",
            "mic-enabled", "mic-gain", "mic-input-device", "ngs-enable",
            "sys-button", "sys-lang", "archive-log", "log-level",
            "file-loading-delay", "shader-cache", "psn-signed-in", "http-enable", "enable-cheats",
            "front-camera-type", "front-camera-id", "front-camera-image",
            "front-camera-color", "back-camera-type", "back-camera-id", "back-camera-image", "back-camera-color",
            "screenshot-format"
        )

        /**
         * Keys of options that were removed from the app and the core, dropped from a stored config.yml on load and never
         * written back: show-shader-cache-warn, show-welcome, warn-missing-firmware and boot-apps-full-screen belonged to
         * the desktop GUI, cpu-pool-size and log-uniforms had no reader, fullscreen_hd_res_pixel_perfect needed a
         * fullscreen renderer state the Android core never sets, the http-timeout/read-end attempts and sleeps tuned the
         * polling HTTP client that the host HTTP client (SceHttp) replaced, backend-renderer, use-angle and texture-cache
         * belonged to the removed OpenGL renderer (Vulkan is the only renderer, an old OpenGL choice is dropped), audio-backend
         * chose between SDL and Cubeb (guest audio is AAudio only now), modules-mode had no editable lle-modules list behind it
         * (the automatic list is the only meaningful mode, a manual one disabled the libc/libSceFt2 LLE modules), and
         * show-info-bar, show-touchpad-cursor and color-surface-debug have no reader in the core or the app, and
         * discord-rich-presence drove a desktop Discord SDK block the Android core never compiled (the app has its own
         * Discord integration with separate settings). show-live-area-screen and the check for updates had no row and no
         * reader. [STRETCH_KEY] became the key aspect-ratio.
         */
        internal val RETIRED_KEYS: Set<String> = linkedSetOf(
            "show-shader-cache-warn", "show-welcome", "warn-missing-firmware", "boot-apps-full-screen", "cpu-pool-size",
            "fullscreen_hd_res_pixel_perfect", "log-uniforms", "http-timeout-attempts", "http-timeout-sleep-ms",
            "http-read-end-attempts", "http-read-end-sleep-ms", "backend-renderer", "use-angle", "texture-cache",
            "audio-backend", "modules-mode", "show-info-bar", "show-touchpad-cursor", "color-surface-debug",
            "discord-rich-presence", "show-live-area-screen", "check-for-updates", "check-for-updates-mode", STRETCH_KEY
        )

        /** Managed keys the native core does not know: the only keys mirrored in SharedPreferences. */
        internal val APP_ONLY_KEYS: Set<String> = MANAGED_KEYS - NativeCoreConfigDefaults.defaults.keys

        /**
         * The renderer, accuracy and debug keys (config.yml key to VitaCoreConfig field). Reset once by the schema 9
         * migration, by restoring a backup of an older schema and by a core update; display, input and audio
         * preferences are never reset.
         */
        private val RESET_KEY_FIELDS: Map<String, String> = linkedMapOf(
            // renderer
            "async-pipeline-compilation" to "asyncPipelineCompilation", "shader-cache" to "shaderCache",
            // accuracy
            "file-loading-delay" to "fileLoadingDelay",
            "ngs-enable" to "ngsEnable",
            // debug
            "validation-layer" to "validationLayer", "log-active-shaders" to "logActiveShaders",
            "log-compat-warn" to "logCompatWarn", "archive-log" to "archiveLog",
            "log-level" to "logLevel", "show-compile-shaders" to "showCompileShaders", "import-textures" to "importTextures",
            "export-textures" to "exportTextures", "export-as-png" to "exportAsPng",
            "psn-signed-in" to "psnSignedIn"
        )

        internal val SCHEMA_RESET_KEYS: Set<String> = RESET_KEY_FIELDS.keys

        /** Written by the versions that stored every key, with a default that is another one now: nobody chose that value. */
        private val CHANGED_DEFAULT_KEYS = setOf("touch-haptics")

        /** [SCHEMA_RESET_KEYS] as VitaCoreConfig field names (per-game profiles store field names as overrides). */
        internal val SCHEMA_RESET_FIELDS: Set<String> = RESET_KEY_FIELDS.values.toSet()

        /** Reset when a new core binary is installed: their meaning belongs to the core that was replaced. */
        internal val CORE_UPDATE_RESET_KEYS: Set<String> = SCHEMA_RESET_KEYS
    }
}

// Ranges mirror the settings sliders (SettingsTabContent). Values outside them can arrive from a
// hand-edited config.yml or a restored backup and must never reach the core unclamped.
internal const val AUDIO_VOLUME_MIN = 0
internal const val AUDIO_VOLUME_MAX = 100
internal const val MIC_GAIN_MIN = 0
internal const val MIC_GAIN_MAX = 300
internal const val MIC_GAIN_DEFAULT = 100
internal const val OVERLAY_SCALE_MIN = 0.5f
internal const val OVERLAY_SCALE_MAX = 2f
internal const val OVERLAY_OPACITY_MIN = 10
internal const val OVERLAY_OPACITY_MAX = 100
internal const val RESOLUTION_MULTIPLIER_MIN = 0.5f
internal const val RESOLUTION_MULTIPLIER_MAX = 8f

private fun Float.clampedOr(min: Float, max: Float, fallback: Float): Float =
    if (isNaN()) fallback else coerceIn(min, max)

internal fun VitaCoreConfig.clampedToUiRanges(): VitaCoreConfig = copy(
    msaaSamples = msaaSamples.takeIf { it in VitaCoreConfig.MSAA_SAMPLE_OPTIONS } ?: VitaCoreConfig.MSAA_OFF,
    audioVolume = audioVolume.coerceIn(AUDIO_VOLUME_MIN, AUDIO_VOLUME_MAX),
    micGainPercent = micGainPercent.coerceIn(MIC_GAIN_MIN, MIC_GAIN_MAX),
    overlayScale = overlayScale.clampedOr(OVERLAY_SCALE_MIN, OVERLAY_SCALE_MAX, 0.9f),
    overlayOpacity = overlayOpacity.coerceIn(OVERLAY_OPACITY_MIN, OVERLAY_OPACITY_MAX),
    screenFilter = LiveGraphicsSettings.normalizeScreenFilter(screenFilter),
    frameGeneration = LiveGraphicsSettings.normalizeFrameGeneration(frameGeneration),
    aspectRatio = AspectRatio.of(aspectRatio).key,
    anisotropicFiltering = anisotropicFiltering.takeIf { it in LiveGraphicsSettings.anisotropicChoices } ?: 1,
    resolutionMultiplier = resolutionMultiplier.clampedOr(RESOLUTION_MULTIPLIER_MIN, RESOLUTION_MULTIPLIER_MAX, 1f)
)
