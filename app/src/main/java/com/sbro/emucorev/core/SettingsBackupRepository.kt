// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import com.sbro.emucorev.data.HomeSwipes
import android.content.Context
import android.net.Uri
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.ControlPreferences
import com.sbro.emucorev.data.InputRemapRepository
import com.sbro.emucorev.data.CoverArtRepository
import com.sbro.emucorev.data.AppFont
import com.sbro.emucorev.data.sanitizeDrawerItemOrder
import com.sbro.emucorev.data.sanitizeHiddenDrawerItems
import com.sbro.emucorev.data.CustomizationPreferences
import com.sbro.emucorev.data.KeyboardMouseSettingsCodec
import com.sbro.emucorev.data.StatsMode
import com.sbro.emucorev.data.legacyStatsMode
import com.sbro.emucorev.data.legacyStatsPosition
import com.sbro.emucorev.data.PerformanceStatsPreferences
import com.sbro.emucorev.data.TrophySoundRepository
import org.json.JSONObject
import java.io.File

class SettingsBackupRepository(
    private val context: Context,
    private val preferences: AppPreferences,
    private val coreConfigRepository: VitaCoreConfigRepository,
    private val customizationPreferences: CustomizationPreferences,
    private val trophySoundRepository: TrophySoundRepository = TrophySoundRepository(context)
) {
    fun exportJson(): JSONObject {
        val config = coreConfigRepository.ensureDefaultsPersisted()
        return JSONObject()
            .put("format", BACKUP_FORMAT_VERSION)
            .put(CONFIG_SCHEMA_FIELD, VitaCoreConfigRepository.CONFIG_SCHEMA_VERSION)
            .put(
                "app",
                JSONObject()
                    .putNullable("packagesFolderUri", preferences.packagesFolderUri)
                    .putNullable("vitaStorageRootPath", preferences.vitaStorageRootPath)
                    .put("onboardingCompleted", preferences.onboardingCompleted)
                    .put("themeMode", preferences.themeMode.name)
                    .put("tvInterfaceMode", preferences.tvInterfaceMode.name)
                    .put("appLanguage", preferences.appLanguage.name)
                    .putNullable("skippedUpdateTag", preferences.skippedUpdateTag)
                    .put("showEmulationQuickBar", preferences.showEmulationQuickBar)
                    .put("confirmSaveStateActions", preferences.confirmSaveStateActions)
                    .put("liveThemeBackgrounds", preferences.liveThemeBackgrounds)
                    .put("settingsLook", preferences.settingsLook)
                    .put("homeSwipes", preferences.homeSwipes.on)
                    .put("homeSwipeLeft", preferences.homeSwipes.left?.name ?: HomeSwipes.NOTHING)
                    .put("homeSwipeRight", preferences.homeSwipes.right?.name ?: HomeSwipes.NOTHING)
            )
            .put("core", config.toUserSetJson())
            .put("keyboardMouse", KeyboardMouseSettingsCodec.encode(preferences.keyboardMouseSettings))
            .put("rearTouch", com.sbro.emucorev.core.input.RearTouchProfileRepository(context).exportAll())
            // EmuCoreX's control extras ride as JSON strings: cloud profiles keep them inside portableSettings,
            // whose Firestore map must not grow new nested shapes the rules do not know.
            .put(CONTROLS_JSON_FIELD, ControlPreferences(context).exportJson().toString())
            .put(INPUT_REMAP_JSON_FIELD, InputRemapRepository(context).exportJson().toString())
            .put(COMPANION_JSON_FIELD, preferences.exportCompanionJson())
            .put(TOUCH_LAYOUTS_JSON_FIELD, com.sbro.emucorev.ui.emulation.TouchControlLayoutRepository(context) { null }.exportJson().toString())
            .put(SHADERS_JSON_FIELD, com.sbro.emucorev.data.RetroArchShaderSelectionRepository(context).exportJson().toString())
            .put(STATE_AUTOMATION_JSON_FIELD, com.sbro.emucorev.data.SaveStateAutomationPreferences.exportJson(context).toString())
            .put(
                "customization",
                JSONObject()
                    .put("coverSizePercent", customizationPreferences.current.coverSizePercent)
                    .put("coverArtStyle", CoverArtRepository.get(context).style.value.name)
                    .put(
                        "appFont",
                        customizationPreferences.current.appFont
                            .takeUnless { it == AppFont.CUSTOM }
                            ?.name ?: AppFont.SYSTEM.name
                    )
                    .put("textSizePercent", customizationPreferences.current.textSizePercent)
                    .put("interfaceScalePercent", customizationPreferences.current.interfaceScalePercent)
                    .put("animationSpeeds", customizationPreferences.animationSpeeds.value.encode())
                    .put("touchControlVisualStyle", customizationPreferences.current.touchControlVisualStyle.name)
                    .put("touchControlPressEffect", customizationPreferences.current.touchControlPressEffect.name)
                    .put("gameMenuLayoutStyle", customizationPreferences.current.gameMenuLayoutStyle.name)
                    .put("drawerVisualStyle", customizationPreferences.current.drawerVisualStyle.name)
                    .put("hiddenDrawerItems", customizationPreferences.current.hiddenDrawerItems.joinToString(",") { it.name })
                    .put("drawerItemOrder", customizationPreferences.current.drawerItemOrder.joinToString(",") { it.name })
                    .putNullable("customFontPath", customizationPreferences.current.customFontPath)
                    .putNullable("backgroundPath", customizationPreferences.current.backgroundPath)
                    .putNullable("backgroundMimeType", customizationPreferences.current.backgroundMimeType)
            )
            .put(
                "performanceStats",
                PerformanceStatsPreferences(context).use { stats ->
                    stats.settings.value.let { settings ->
                        JSONObject()
                            .put("mode", settings.mode.name)
                            .put("position", settings.position.name)
                            .put("scalePercent", settings.scalePercent)
                            .put("rememberedMode", settings.rememberedMode.name)
                            .put("metricMask", settings.metricMask)
                    }
                }
            )
            .put(
                "trophySound",
                trophySoundRepository.current().let { sound ->
                    JSONObject()
                        .put("mode", sound.mode.name)
                        .putNullable("uri", sound.customUri?.toString())
                        .putNullable("name", sound.customName)
                }
            )
    }

    fun exportTo(uri: Uri) {
        // Drive copies carry these files themselves, so only a settings file has them inside.
        val games = JSONObject(VitaGameSettingsRepository(context).exportAll() as Map<*, *>)
        val root = exportJson().put(GAMES_FIELD, games)
        context.contentResolver.openOutputStream(uri)?.use { output ->
            output.write(root.toString(2).toByteArray(Charsets.UTF_8))
        } ?: error("Could not open backup destination")
    }

    fun restoreJson(
        root: JSONObject,
        applyApp: Boolean = true,
        applyCore: Boolean = true,
        applyCustomization: Boolean = true
    ): VitaCoreConfig {
        if (applyApp) root.optJSONObject("app")?.let { app ->
            preferences.themeMode = app.optEnum("themeMode", preferences.themeMode)
            preferences.tvInterfaceMode = app.optEnum("tvInterfaceMode", preferences.tvInterfaceMode)
            preferences.appLanguage = app.optEnum("appLanguage", preferences.appLanguage)
            preferences.applyAppLanguage()
            (app.opt("showEmulationQuickBar") as? Boolean)?.let { preferences.showEmulationQuickBar = it }
            (app.opt("confirmSaveStateActions") as? Boolean)?.let { preferences.confirmSaveStateActions = it }
            (app.opt("liveThemeBackgrounds") as? Boolean)?.let { preferences.liveThemeBackgrounds = it }
            (app.opt("settingsLook") as? Number)?.let { preferences.settingsLook = it.toInt() }
            val swipes = preferences.homeSwipes
            preferences.homeSwipes = HomeSwipes(
                on = app.opt("homeSwipes") as? Boolean ?: swipes.on,
                left = HomeSwipes.target(app.opt("homeSwipeLeft") as? String, swipes.left),
                right = HomeSwipes.target(app.opt("homeSwipeRight") as? String, swipes.right)
            )
        }
        if (applyApp) root.optJsonString(CONTROLS_JSON_FIELD)?.let { ControlPreferences(context).importJson(it) }
        if (applyApp) root.optJsonString(COMPANION_JSON_FIELD)?.let { preferences.importCompanionJson(it.toString()) }
        if (applyApp) root.optJsonString(INPUT_REMAP_JSON_FIELD)?.let { InputRemapRepository(context).importJsonBlocking(it) }
        if (applyApp) root.optJsonString(TOUCH_LAYOUTS_JSON_FIELD)?.let {
            com.sbro.emucorev.ui.emulation.TouchControlLayoutRepository(context) { null }.importJson(it)
        }
        if (applyApp) root.optJsonString(SHADERS_JSON_FIELD)?.let {
            com.sbro.emucorev.data.RetroArchShaderSelectionRepository(context).importJson(it)
        }
        if (applyApp) root.optJsonString(STATE_AUTOMATION_JSON_FIELD)?.let {
            com.sbro.emucorev.data.SaveStateAutomationPreferences.importJson(context, it)
        }
        if (applyApp) root.optJSONObject("keyboardMouse")?.let { saved ->
            preferences.keyboardMouseSettings = KeyboardMouseSettingsCodec.decode(saved)
                ?: preferences.keyboardMouseSettings
        }
        if (applyApp) root.optJSONObject("rearTouch")?.let { saved ->
            com.sbro.emucorev.core.input.RearTouchProfileRepository(context).restoreAll(saved)
        }
        if (applyApp) root.optJSONObject("trophySound")?.let { sound ->
            check(trophySoundRepository.restoreBackup(
                modeName = sound.optString("mode", "SYSTEM"),
                uriText = sound.optNullableString("uri"),
                name = sound.optNullableString("name")
            )) { "Could not restore trophy sound preference" }
            trophySoundRepository.refreshCustomAvailability()
        }
        if (applyCustomization) root.optJSONObject("customization")?.let { customization ->
            val coverArt = CoverArtRepository.get(context)
            coverArt.setStyle(customization.optEnum("coverArtStyle", coverArt.style.value))
            customizationPreferences.setCoverSizePercent(
                customization.optInt(
                    "coverSizePercent",
                    customizationPreferences.current.coverSizePercent
                )
            )
            if (customization.has("customFontPath")) {
                val customFontPath = customization.optNullableString("customFontPath")
                val requestedFont = customization.optEnum("appFont", AppFont.SYSTEM)
                if (requestedFont == AppFont.CUSTOM && customFontPath != null && File(customFontPath).isFile) {
                    customizationPreferences.setAppFont(AppFont.CUSTOM, customFontPath)
                } else {
                    customizationPreferences.setAppFont(AppFont.SYSTEM, null)
                }
            } else {
                customizationPreferences.setAppFont(
                    customization.optEnum("appFont", AppFont.SYSTEM)
                )
            }
            if (customization.has("backgroundPath")) {
                val backgroundPath = customization.optNullableString("backgroundPath")
                val backgroundMimeType = customization.optNullableString("backgroundMimeType")
                if (backgroundPath != null && backgroundMimeType != null && File(backgroundPath).isFile) {
                    customizationPreferences.setBackground(backgroundPath, backgroundMimeType)
                } else {
                    customizationPreferences.clearBackground()
                }
            }
            customizationPreferences.setTextSizePercent(
                customization.optInt(
                    "textSizePercent",
                    customizationPreferences.current.textSizePercent
                )
            )
            customizationPreferences.setInterfaceScalePercent(
                customization.optInt(
                    "interfaceScalePercent",
                    customizationPreferences.current.interfaceScalePercent
                )
            )
            // A backup made before the setting existed leaves the speeds as they are.
            customization.optNullableString("animationSpeeds")?.let {
                customizationPreferences.setAnimationSpeeds(AnimationSpeeds.decode(it))
            }
            customizationPreferences.setTouchControlVisualStyle(
                customization.optEnum(
                    "touchControlVisualStyle",
                    customizationPreferences.current.touchControlVisualStyle
                )
            )
            customizationPreferences.setTouchControlPressEffect(
                customization.optEnum(
                    "touchControlPressEffect",
                    customizationPreferences.current.touchControlPressEffect
                )
            )
            customizationPreferences.setGameMenuLayoutStyle(
                customization.optEnum(
                    "gameMenuLayoutStyle",
                    customizationPreferences.current.gameMenuLayoutStyle
                )
            )
            customizationPreferences.setDrawerVisualStyle(
                customization.optEnum(
                    "drawerVisualStyle",
                    customizationPreferences.current.drawerVisualStyle
                )
            )
            // Absent from older backups: the drawer stays as it is.
            if (customization.has("hiddenDrawerItems")) {
                customizationPreferences.setHiddenDrawerItems(sanitizeHiddenDrawerItems(customization.optString("hiddenDrawerItems")))
            }
            if (customization.has("drawerItemOrder")) {
                customizationPreferences.setDrawerItemOrder(sanitizeDrawerItemOrder(customization.optString("drawerItemOrder")))
            }
        }

        // Optional visual domain: older format-1 backups leave the current HUD untouched.
        if (applyCustomization) root.optJSONObject("performanceStats")?.let { saved ->
            PerformanceStatsPreferences(context).use { stats ->
                stats.update { current ->
                    current.copy(
                        mode = if (saved.has("mode")) saved.optEnum("mode", current.mode)
                            else (saved.opt("enabled") as? Boolean)?.let { if (it) StatsMode.DETAILED else StatsMode.OFF } ?: current.mode,
                        position = saved.optEnum("position", current.position),
                        scalePercent = saved.optStatsInt("scalePercent", current.scalePercent),
                        rememberedMode = saved.optEnum("rememberedMode", current.rememberedMode),
                        metricMask = saved.optStatsInt("metricMask", current.metricMask)
                    )
                }
            }
        }

        // Explicit older backups migrate the retired native HUD into the replacement domain.
        if (applyCustomization && !root.has("performanceStats")) root.optJSONObject("core")?.let { old ->
            (old.opt("performanceOverlay") as? Boolean)?.let { enabled ->
                PerformanceStatsPreferences(context).use { stats ->
                    stats.update { it.copy(mode = legacyStatsMode(enabled, old.optInt("performanceOverlayDetail", 0)),
                        position = legacyStatsPosition(old.optInt("performanceOverlayPosition", 2))) }
                }
            }
        }

        if (applyCore) root.optJSONObject("core")?.let { core ->
            // A backup carries only the user's choices: every absent field is today's default. Backups written
            // before the config schema was stamped hold every field and get the same reset as a stale config.yml.
            coreConfigRepository.saveRestored(core.toVitaCoreConfig(VitaCoreConfig()), backupConfigSchema(root))
        }
        return coreConfigRepository.ensureDefaultsPersisted()
    }

    /** Fields that differ from the defaults: a default the user never changed is never pinned by a restore. */
    private fun VitaCoreConfig.toUserSetJson(): JSONObject {
        val json = toJson()
        val defaults = VitaCoreConfig().toJson()
        json.keys().asSequence().toList().forEach { key ->
            if (json.opt(key) == defaults.opt(key)) json.remove(key)
        }
        return json
    }

    fun restoreFrom(uri: Uri): VitaCoreConfig {
        val text = context.contentResolver.openInputStream(uri)?.use { input ->
            input.bufferedReader(Charsets.UTF_8).readText()
        } ?: error("Could not open backup file")

        val root = JSONObject(text)
        require(root.optInt("format", -1) == BACKUP_FORMAT_VERSION) {
            "Unsupported settings backup format"
        }
        restoreJson(root)
        // Files saved before games were in them leave the games as they are.
        root.optJSONObject(GAMES_FIELD)?.let { games ->
            VitaGameSettingsRepository(context).importAll(
                games.keys().asSequence().associateWith { games.optString(it) }, backupConfigSchema(root)
            )
        }
        return coreConfigRepository.ensureDefaultsPersisted()
    }

    private fun VitaCoreConfig.toJson(): JSONObject = JSONObject()
        .put("validationLayer", validationLayer)
        .put("logActiveShaders", logActiveShaders)
        .put("logCompatWarn", logCompatWarn)
        .put("pstvMode", pstvMode)
        .put("customDriverName", customDriverName)
        .put("resolutionMultiplier", resolutionMultiplier.toDouble())
        .put("msaaSamples", msaaSamples)
        .put("highAccuracy", highAccuracy)
        .put("memoryMapping", memoryMapping)
        .put("screenFilter", screenFilter)
        .put("frameGeneration", frameGeneration)
        .put("anisotropicFiltering", anisotropicFiltering)
        .put("asyncPipelineCompilation", asyncPipelineCompilation)
        .put("showCompileShaders", showCompileShaders)
        .put("importTextures", importTextures)
        .put("exportTextures", exportTextures)
        .put("exportAsPng", exportAsPng)
        .put("enableGamepadOverlay", enableGamepadOverlay)
        .put("overlayShowTouchSwitch", overlayShowTouchSwitch)
        .put("overlayScale", overlayScale.toDouble())
        .put("overlayOpacity", overlayOpacity)
        .put("disableMotion", disableMotion)
        .put("touchHaptics", touchHaptics)
        .put("touchHapticsPreset", touchHapticsPreset)
        .put("touchHapticsStrength", touchHapticsStrength)
        .put("gyroMode", gyroMode)
        .put("gyroSensitivity", gyroSensitivity)
        .put("gyroSmoothing", gyroSmoothing)
        .put("gyroInvertX", gyroInvertX)
        .put("gyroInvertY", gyroInvertY)
        .put("analogMultiplier", analogMultiplier.toDouble())
        .put("gamepadDeadzone", gamepadDeadzone.toDouble())
        .put("gamepadTriggerThreshold", gamepadTriggerThreshold.toDouble())
        .put("gamepadButtonProfile", gamepadButtonProfile)
        .put("gamepadBindings", GamepadBindingRules.encode(gamepadBindings))
        .put("gamepadVibration", gamepadVibration)
        .put("gamepadVibrationStrength", gamepadVibrationStrength)
        .put("deviceVibrationFallback", deviceVibrationFallback)
        .put("gamepadSwapSticks", gamepadSwapSticks)
        .put("gamepadInvertLeftX", gamepadInvertLeftX)
        .put("gamepadInvertLeftY", gamepadInvertLeftY)
        .put("gamepadInvertRightX", gamepadInvertRightX)
        .put("gamepadInvertRightY", gamepadInvertRightY)
        .put("gamepadLeftStickNegativeDeadzone", gamepadLeftStickNegativeDeadzone)
        .put("gamepadRightStickNegativeDeadzone", gamepadRightStickNegativeDeadzone)
        .put("gamepadLeftStickAntiDeadzone", gamepadLeftStickAntiDeadzone)
        .put("gamepadRightStickAntiDeadzone", gamepadRightStickAntiDeadzone)
        .put("gamepadLeftStickCurve", gamepadLeftStickCurve)
        .put("gamepadRightStickCurve", gamepadRightStickCurve)
        .put("aspectRatio", aspectRatio)
        .put("frameLimit", frameLimit)
        .put("vSync", vSync)
        .put("audioVolume", audioVolume)
        .put("micEnabled", micEnabled)
        .put("micGainPercent", micGainPercent)
        .put("micInputDevice", micInputDevice)
        .put("ngsEnable", ngsEnable)
        .put("sysButton", sysButton)
        .put("sysLang", sysLang)
        .put("archiveLog", archiveLog)
        .put("logLevel", logLevel)
        .put("fileLoadingDelay", fileLoadingDelay)
        .put("shaderCache", shaderCache)
        .put("psnSignedIn", psnSignedIn)
        .put("httpEnable", httpEnable)
        .put("enableCheats", enableCheats)
        .put("frontCameraType", frontCameraType)
        .put("frontCameraId", frontCameraId)
        .put("frontCameraImage", frontCameraImage)
        .put("frontCameraColor", frontCameraColor)
        .put("backCameraType", backCameraType)
        .put("backCameraId", backCameraId)
        .put("backCameraImage", backCameraImage)
        .put("backCameraColor", backCameraColor)
        .put("screenshotFormat", screenshotFormat)

    private fun JSONObject.toVitaCoreConfig(defaults: VitaCoreConfig): VitaCoreConfig = defaults.copy(
        validationLayer = optBoolean("validationLayer", defaults.validationLayer),
        logActiveShaders = optBoolean("logActiveShaders", defaults.logActiveShaders),
        logCompatWarn = optBoolean("logCompatWarn", defaults.logCompatWarn),
        pstvMode = optBoolean("pstvMode", defaults.pstvMode),
        customDriverName = optString("customDriverName", defaults.customDriverName),
        resolutionMultiplier = optFloat("resolutionMultiplier", defaults.resolutionMultiplier),
        msaaSamples = optInt("msaaSamples", defaults.msaaSamples),
        highAccuracy = optBoolean("highAccuracy", defaults.highAccuracy),
        memoryMapping = GpuMemoryMapping.normalize(optString("memoryMapping", defaults.memoryMapping)),
        screenFilter = optString("screenFilter", defaults.screenFilter),
        frameGeneration = optString("frameGeneration", defaults.frameGeneration),
        anisotropicFiltering = optInt("anisotropicFiltering", defaults.anisotropicFiltering),
        asyncPipelineCompilation = optBoolean("asyncPipelineCompilation", defaults.asyncPipelineCompilation),
        showCompileShaders = optBoolean("showCompileShaders", defaults.showCompileShaders),
        importTextures = optBoolean("importTextures", defaults.importTextures),
        exportTextures = optBoolean("exportTextures", defaults.exportTextures),
        exportAsPng = optBoolean("exportAsPng", defaults.exportAsPng),
        enableGamepadOverlay = optBoolean("enableGamepadOverlay", defaults.enableGamepadOverlay),
        overlayShowTouchSwitch = optBoolean("overlayShowTouchSwitch", defaults.overlayShowTouchSwitch),
        overlayScale = optFloat("overlayScale", defaults.overlayScale),
        overlayOpacity = optInt("overlayOpacity", defaults.overlayOpacity),
        disableMotion = optBoolean("disableMotion", defaults.disableMotion),
        touchHaptics = optBoolean("touchHaptics", defaults.touchHaptics),
        touchHapticsPreset = optInt("touchHapticsPreset", defaults.touchHapticsPreset)
            .coerceIn(VitaCoreConfig.TOUCH_HAPTICS_PRESET_SOFT, VitaCoreConfig.TOUCH_HAPTICS_PRESET_STRONG),
        touchHapticsStrength = optInt("touchHapticsStrength", defaults.touchHapticsStrength)
            .coerceIn(10, 100),
        gyroMode = optInt("gyroMode", defaults.gyroMode)
            .coerceIn(VitaCoreConfig.GYRO_MODE_OFF, VitaCoreConfig.GYRO_MODE_STEERING),
        gyroSensitivity = optInt("gyroSensitivity", defaults.gyroSensitivity)
            .coerceIn(25, 300),
        gyroSmoothing = optInt("gyroSmoothing", defaults.gyroSmoothing)
            .coerceIn(0, 90),
        gyroInvertX = optBoolean("gyroInvertX", defaults.gyroInvertX),
        gyroInvertY = optBoolean("gyroInvertY", defaults.gyroInvertY),
        analogMultiplier = optFloat("analogMultiplier", defaults.analogMultiplier),
        gamepadDeadzone = optFloat("gamepadDeadzone", defaults.gamepadDeadzone),
        gamepadTriggerThreshold = optFloat("gamepadTriggerThreshold", defaults.gamepadTriggerThreshold),
        gamepadButtonProfile = optString("gamepadButtonProfile", defaults.gamepadButtonProfile),
        gamepadBindings = GamepadBindingRules.decode(optString("gamepadBindings")),
        gamepadVibration = optBoolean("gamepadVibration", defaults.gamepadVibration),
        gamepadVibrationStrength = optInt("gamepadVibrationStrength", defaults.gamepadVibrationStrength),
        deviceVibrationFallback = optBoolean("deviceVibrationFallback", defaults.deviceVibrationFallback),
        gamepadSwapSticks = optBoolean("gamepadSwapSticks", defaults.gamepadSwapSticks),
        gamepadInvertLeftX = optBoolean("gamepadInvertLeftX", defaults.gamepadInvertLeftX),
        gamepadInvertLeftY = optBoolean("gamepadInvertLeftY", defaults.gamepadInvertLeftY),
        gamepadInvertRightX = optBoolean("gamepadInvertRightX", defaults.gamepadInvertRightX),
        gamepadInvertRightY = optBoolean("gamepadInvertRightY", defaults.gamepadInvertRightY),
        gamepadLeftStickNegativeDeadzone = optInt("gamepadLeftStickNegativeDeadzone", defaults.gamepadLeftStickNegativeDeadzone).coerceIn(0, 30),
        gamepadRightStickNegativeDeadzone = optInt("gamepadRightStickNegativeDeadzone", defaults.gamepadRightStickNegativeDeadzone).coerceIn(0, 30),
        gamepadLeftStickAntiDeadzone = optInt("gamepadLeftStickAntiDeadzone", defaults.gamepadLeftStickAntiDeadzone).coerceIn(0, 50),
        gamepadRightStickAntiDeadzone = optInt("gamepadRightStickAntiDeadzone", defaults.gamepadRightStickAntiDeadzone).coerceIn(0, 50),
        gamepadLeftStickCurve = optInt("gamepadLeftStickCurve", defaults.gamepadLeftStickCurve).coerceIn(50, 200),
        gamepadRightStickCurve = optInt("gamepadRightStickCurve", defaults.gamepadRightStickCurve).coerceIn(50, 200),
        aspectRatio = when {
            has("aspectRatio") -> optString("aspectRatio", defaults.aspectRatio)
            // a backup of a version that only knew "stretched or not"
            has("stretchDisplayArea") -> AspectRatio.ofStretched(optBoolean("stretchDisplayArea", false)).key
            else -> defaults.aspectRatio
        },
        frameLimit = FrameLimit.normalize(optInt("frameLimit", defaults.frameLimit)),
        vSync = optBoolean("vSync", defaults.vSync),
        audioVolume = optInt("audioVolume", defaults.audioVolume),
        micEnabled = optBoolean("micEnabled", defaults.micEnabled),
        micGainPercent = optInt("micGainPercent", defaults.micGainPercent),
        micInputDevice = optString("micInputDevice", defaults.micInputDevice),
        ngsEnable = optBoolean("ngsEnable", defaults.ngsEnable),
        sysButton = optInt("sysButton", defaults.sysButton),
        sysLang = optInt("sysLang", defaults.sysLang),
        archiveLog = optBoolean("archiveLog", defaults.archiveLog),
        logLevel = optInt("logLevel", defaults.logLevel),
        fileLoadingDelay = optInt("fileLoadingDelay", defaults.fileLoadingDelay),
        shaderCache = optBoolean("shaderCache", defaults.shaderCache),
        psnSignedIn = optBoolean("psnSignedIn", defaults.psnSignedIn),
        httpEnable = optBoolean("httpEnable", defaults.httpEnable),
        enableCheats = optBoolean("enableCheats", defaults.enableCheats),
        frontCameraType = optInt("frontCameraType", defaults.frontCameraType),
        frontCameraId = optString("frontCameraId", defaults.frontCameraId),
        frontCameraImage = optString("frontCameraImage", defaults.frontCameraImage),
        frontCameraColor = optLongValue("frontCameraColor", defaults.frontCameraColor),
        backCameraType = optInt("backCameraType", defaults.backCameraType),
        backCameraId = optString("backCameraId", defaults.backCameraId),
        backCameraImage = optString("backCameraImage", defaults.backCameraImage),
        backCameraColor = optLongValue("backCameraColor", defaults.backCameraColor),
        screenshotFormat = optInt("screenshotFormat", defaults.screenshotFormat),
    ).withValidCameraSources()

    private fun JSONObject.optFloat(name: String, fallback: Float): Float {
        return if (has(name)) optDouble(name, fallback.toDouble()).toFloat() else fallback
    }

    private fun JSONObject.optStatsInt(name: String, fallback: Int): Int {
        val value = opt(name)
        if (value is Int) return value
        if (value is Long && value in Int.MIN_VALUE.toLong()..Int.MAX_VALUE.toLong()) return value.toInt()
        return fallback
    }

    private fun JSONObject.optLongValue(name: String, fallback: Long): Long {
        return if (has(name)) optLong(name, fallback) else fallback
    }

    /** A nested JSON object stored as a string (or, from older writers, as an object). */
    private fun JSONObject.optJsonString(name: String): JSONObject? {
        val value = opt(name)
        return if (value is JSONObject) {
            value
        } else if (value is String) {
            runCatching { JSONObject(value) }.getOrNull()
        } else {
            null
        }
    }

    private fun JSONObject.optNullableString(name: String): String? {
        return if (!has(name) || isNull(name)) null else optString(name).takeIf(String::isNotBlank)
    }

    private inline fun <reified T : Enum<T>> JSONObject.optEnum(name: String, fallback: T): T {
        val value = optString(name, fallback.name)
        return enumValues<T>().firstOrNull { it.name == value } ?: fallback
    }

    private fun JSONObject.putNullable(name: String, value: String?): JSONObject {
        return put(name, value ?: JSONObject.NULL)
    }

    companion object {
        private const val BACKUP_FORMAT_VERSION = 1
        private const val CONFIG_SCHEMA_FIELD = "configSchemaVersion"
        private const val GAMES_FIELD = "games"
        internal const val CONTROLS_JSON_FIELD = "controlsJson"
        internal const val INPUT_REMAP_JSON_FIELD = "inputRemapJson"
        internal const val COMPANION_JSON_FIELD = "companionDisplayJson"
        internal const val TOUCH_LAYOUTS_JSON_FIELD = "touchLayoutsJson"
        internal const val SHADERS_JSON_FIELD = "shadersJson"
        internal const val STATE_AUTOMATION_JSON_FIELD = "stateAutomationJson"

        /** Config schema a backup was written with; backups from before the stamp count as 0. */
        fun backupConfigSchema(root: JSONObject): Int = root.optInt(CONFIG_SCHEMA_FIELD, 0)
    }
}
