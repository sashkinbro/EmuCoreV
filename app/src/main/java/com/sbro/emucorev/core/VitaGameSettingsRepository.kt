// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import com.sbro.emucorev.data.KeyboardMouseSettings
import com.sbro.emucorev.data.KeyboardMouseSettingsCodec
import org.json.JSONObject
import org.w3c.dom.Element
import org.w3c.dom.Document
import java.io.File
import java.io.StringWriter
import javax.xml.parsers.DocumentBuilderFactory
import javax.xml.transform.OutputKeys
import javax.xml.transform.TransformerFactory
import javax.xml.transform.dom.DOMSource
import javax.xml.transform.stream.StreamResult

data class VitaGameSettingsProfile(
    val config: VitaCoreConfig,
    val customDriverOverride: String?,
    val keyboardMouse: KeyboardMouseSettings? = null,
    /** Field names the user changed for this game (ConfigOverrides.LEGACY_PINNED for a legacy profile); null = no profile. */
    val overrides: Set<String>? = null,
    val globalGamepadBindings: GamepadBindings = emptyMap()
)

class VitaGameSettingsRepository(private val context: Context) {
    private val globalRepository = VitaCoreConfigRepository(context)
    private val configDirectory: File
        get() {
            val base = EmulatorStorage.runtimeRoot(context)
            return File(base, "config")
        }

    /** Blank or malformed ids (path separators, dots) never reach a file name. */
    private fun isUsableTitleId(titleId: String): Boolean = TitleIds.isValid(titleId.trim())

    fun customConfigFile(titleId: String): File {
        val safeId = requireNotNull(TitleIds.sanitizeOrNull(titleId)) { "Invalid title id" }
        return File(configDirectory, "config_$safeId.xml")
    }

    fun hasCustomConfig(titleId: String): Boolean {
        if (!isUsableTitleId(titleId)) return false
        val file = customConfigFile(titleId)
        return file.isFile && !isLaunchOnlyConfig(file)
    }

    fun loadEffective(titleId: String): VitaCoreConfig {
        val profile = loadProfile(titleId)
        return profile.config.copy(gamepadBindings = GamepadBindingRules.merge(
            profile.globalGamepadBindings, profile.config.gamepadBindings
        ))
    }

    fun loadProfile(titleId: String): VitaGameSettingsProfile {
        val global = globalRepository.ensureDefaultsPersisted()
        val baseConfig = global.copy(gamepadBindings = emptyMap())
        if (!isUsableTitleId(titleId)) {
            return VitaGameSettingsProfile(baseConfig, null, globalGamepadBindings = global.gamepadBindings)
        }
        // Global -> built-in title default -> the user's override (same order as the native core).
        val base = TitleDefaults.applyTo(titleId, baseConfig)
        val file = customConfigFile(titleId)
        val profile = if (file.exists()) {
            runCatching { readCustomConfig(file, base) }.getOrDefault(VitaGameSettingsProfile(base, null))
        } else {
            VitaGameSettingsProfile(base, null)
        }
        // Same rule as the native core (profile_overrides::apply): only the pinned fields leave the global settings.
        val effective = ConfigOverrides.merge(base, profile.config, profile.overrides.orEmpty())
            .copy(customDriverName = profile.config.customDriverName)
        return profile.copy(config = effective.clampedToUiRanges(), globalGamepadBindings = global.gamepadBindings)
    }

    fun save(titleId: String, config: VitaCoreConfig) {
        if (!isUsableTitleId(titleId)) return
        val override = loadProfile(titleId).customDriverOverride
        saveProfile(titleId, config, override)
    }

    fun saveProfile(titleId: String, config: VitaCoreConfig, customDriverOverride: String?) {
        saveProfile(titleId, config, customDriverOverride, loadProfile(titleId).keyboardMouse)
    }

    fun saveProfile(
        titleId: String,
        config: VitaCoreConfig,
        customDriverOverride: String?,
        keyboardMouse: KeyboardMouseSettings?,
        changed: Set<String>? = null
    ) {
        if (!isUsableTitleId(titleId)) return
        synchronized(CONFIG_IO_LOCK) {
            // [changed]: what the user touched; without it everything that differs from the stored effective config.
            // Nothing else is taken from [config]: the general settings may have changed since the editor read them.
            val current = loadProfile(titleId)
            val edited = changed ?: ConfigOverrides.changed(current.config, config)
            val overrides = ConfigOverrides.ownAfter(current.overrides.orEmpty(), edited, config, generalFor(titleId))
            saveProfileInternal(titleId, ConfigOverrides.merge(current.config, config, edited), customDriverOverride, keyboardMouse, overrides)
        }
    }

    /** What the game runs with as long as it has nothing of its own. */
    private fun generalFor(titleId: String): VitaCoreConfig =
        TitleDefaults.applyTo(titleId, globalRepository.ensureDefaultsPersisted().copy(gamepadBindings = emptyMap())).clampedToUiRanges()

    private fun saveProfileInternal(
        titleId: String,
        config: VitaCoreConfig,
        customDriverOverride: String?,
        keyboardMouse: KeyboardMouseSettings?,
        overrides: Set<String>
    ) {
        if (!isUsableTitleId(titleId)) return
        synchronized(CONFIG_IO_LOCK) {
            val base = globalRepository.ensureDefaultsPersisted()
            val effectiveConfig = config.copy(customDriverName = customDriverOverride ?: base.customDriverName).clampedToUiRanges()
            configDirectory.mkdirs()
            writeCustomConfig(
                customConfigFile(titleId),
                effectiveConfig,
                customDriverOverride.driverMode(),
                keyboardMouse,
                overrides = overrides
            )
        }
    }

    /**
     * Menu path: stores [config] as the game's effective settings but marks only [changed] as user overrides, so
     * every other value keeps following the global settings. [released] fields stop being overrides. Reads just the
     * profile file.
     */
    fun saveOverrides(titleId: String, config: VitaCoreConfig, changed: Set<String>, released: Set<String> = emptySet()) {
        if (!isUsableTitleId(titleId)) return
        synchronized(CONFIG_IO_LOCK) {
            val base = globalRepository.ensureDefaultsPersisted()
            val file = customConfigFile(titleId)
            val stored = if (file.isFile) runCatching { readCustomConfig(file, base) }.getOrNull() else null
            val launchOnly = file.isFile && isLaunchOnlyConfig(file)
            val existing = if (launchOnly) emptySet() else stored?.overrides.orEmpty()
            val overrides = ConfigOverrides.ownAfter(existing, changed, config, generalFor(titleId)) - released
            val driverOverride = if (launchOnly) null else stored?.customDriverOverride
            val updated = if (stored != null) ConfigOverrides.merge(config, stored.config, existing - changed - released) else config
            val effectiveConfig = updated.copy(customDriverName = driverOverride ?: base.customDriverName).clampedToUiRanges()
            configDirectory.mkdirs()
            writeCustomConfig(file, effectiveConfig, driverOverride.driverMode(),
                if (launchOnly) null else stored?.keyboardMouse, overrides = overrides)
        }
    }

    /** The game's own frame generation mode, pinned even when it equals the general one; null follows the general settings. */
    fun setFrameGeneration(titleId: String, mode: String?) {
        if (!isUsableTitleId(titleId)) return
        synchronized(CONFIG_IO_LOCK) {
            if (mode == null && !hasCustomConfig(titleId)) return
            val profile = loadProfile(titleId)
            val config = profile.config.copy(frameGeneration = mode ?: globalRepository.ensureDefaultsPersisted().frameGeneration)
            val field = VitaCoreConfig::frameGeneration.name
            val overrides = profile.overrides.orEmpty().let { if (mode == null) it - field else it + field }
            saveProfileInternal(titleId, config, profile.customDriverOverride, profile.keyboardMouse, overrides)
        }
    }

    /** Persists or clears a game-specific keyboard/mouse override without touching other settings. */
    fun updateKeyboardMouse(titleId: String, keyboardMouse: KeyboardMouseSettings?) {
        if (!isUsableTitleId(titleId)) return
        // one lock over the read and the write: another change of the same profile must not get lost between them
        synchronized(CONFIG_IO_LOCK) {
            val profile = loadProfile(titleId)
            if (keyboardMouse == null && (profile.keyboardMouse == null || !customConfigFile(titleId).exists())) return
            // Keep the override set: a keyboard/mouse change must not pin the other settings of the game.
            saveProfileInternal(titleId, profile.config, profile.customDriverOverride, keyboardMouse,
                profile.overrides.orEmpty())
        }
    }

    /** Existing launch callers run on Dispatchers.IO or the session thread; never starts an EGL probe. */
    fun syncEffectiveDriverForLaunch(titleId: String, refuse: (String) -> Boolean = { false }): VitaCoreConfig = synchronized(CONFIG_IO_LOCK) {
        val profile = loadProfile(titleId)
        val effectiveName = resolveGpuDriverForLaunch(profile.config.customDriverName,
            DeviceGpuInfoProvider.get(context),
            if (profile.config.customDriverName.isBlank()) emptyList() else GpuDriverManager(context).listInstalledDrivers())
            .let { if (refuse(it)) "" else it }
        val effective = profile.config.copy(customDriverName = effectiveName)
        if (!isUsableTitleId(titleId)) return@synchronized effective
        val file = customConfigFile(titleId)
        val realProfile = file.isFile && !isLaunchOnlyConfig(file)
        if (!realProfile && effectiveName == profile.config.customDriverName) {
            // A prior temporary fallback must not pin future global settings or look like a profile.
            if (file.exists()) check(file.delete()) { "Could not remove temporary launch config" }
        } else if (!realProfile) {
            configDirectory.mkdirs()
            writeCustomConfig(file, effective, DRIVER_MODE_GLOBAL, null, launchOnly = true)
        } else {
            writeLaunchProjection(file, effective, profile.customDriverOverride)
        }
        effective
    }

    fun update(titleId: String, transform: (VitaCoreConfig) -> VitaCoreConfig): VitaCoreConfig {
        val profile = loadProfile(titleId)
        val updated = transform(profile.config)
        saveProfile(titleId, updated, profile.customDriverOverride)
        return updated
    }

    fun reset(titleId: String) {
        if (!isUsableTitleId(titleId)) return
        synchronized(CONFIG_IO_LOCK) {
            customConfigFile(titleId).delete()
        }
    }

    /**
     * Per-game files copied back from a backup or a cloud profile go through the same read and write as every
     * profile, so attributes this build no longer knows are dropped. Files of an older config schema also stop
     * pinning the renderer, accuracy and debug fields, which then follow the global settings again.
     */
    fun sanitizeRestoredProfiles(configSchemaVersion: Int) {
        val resetFields = if (configSchemaVersion < VitaCoreConfigRepository.CONFIG_SCHEMA_VERSION)
            VitaCoreConfigRepository.SCHEMA_RESET_FIELDS else emptySet()
        configDirectory.listFiles().orEmpty().forEach { file ->
            val titleId = file.name.removePrefix("config_").removeSuffix(".xml")
            if (!file.isFile || file.name != "config_$titleId.xml" || !isUsableTitleId(titleId) || isLaunchOnlyConfig(file)) return@forEach
            synchronized(CONFIG_IO_LOCK) {
                val base = globalRepository.ensureDefaultsPersisted()
                val stored = runCatching { readCustomConfig(file, base) }.getOrNull() ?: return@synchronized
                val overrides = stored.overrides.orEmpty() - resetFields
                val config = ConfigOverrides.merge(stored.config, base, resetFields).copy(customDriverName = stored.config.customDriverName)
                writeCustomConfig(file, config.clampedToUiRanges(), stored.customDriverOverride.driverMode(), stored.keyboardMouse,
                    overrides = overrides)
            }
        }
    }

    /** Every game's own settings as they are stored, by title id, for a settings file. */
    fun exportAll(): Map<String, String> = synchronized(CONFIG_IO_LOCK) {
        configDirectory.listFiles().orEmpty().mapNotNull { file ->
            val titleId = file.name.removePrefix("config_").removeSuffix(".xml")
            if (hasCustomConfig(titleId) && customConfigFile(titleId).name == file.name) titleId to file.readText() else null
        }.toMap().toSortedMap()
    }

    /** Puts back what [exportAll] gave; games that are not in [profiles] keep theirs. */
    fun importAll(profiles: Map<String, String>, configSchemaVersion: Int) {
        val usable = profiles.filter { (titleId, text) -> isUsableTitleId(titleId) && text.isNotBlank() }
        if (usable.isEmpty()) return
        synchronized(CONFIG_IO_LOCK) {
            configDirectory.mkdirs()
            usable.forEach { (titleId, text) -> customConfigFile(titleId).writeText(text) }
        }
        sanitizeRestoredProfiles(configSchemaVersion)
    }

    private fun readCustomConfig(file: File, base: VitaCoreConfig): VitaGameSettingsProfile {
        val doc = DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(file)
        val root = doc.documentElement ?: return VitaGameSettingsProfile(base, null)
        if (root.childElement("emucorev")?.boolAttr(LAUNCH_ONLY_ATTRIBUTE, false) == true) {
            return VitaGameSettingsProfile(base, null)
        }
        var config = base
        var rawDriverName: String? = null
        var driverMode: String? = null
        var requestedDriverName: String? = null
        var keyboardMouse: KeyboardMouseSettings? = null
        var overrides: Set<String>? = null

        root.childElement("gpu")?.let { gpu ->
            rawDriverName = gpu.stringAttrOrNull("custom-driver-name")
            config = config.copy(
                customDriverName = gpu.stringAttr("custom-driver-name", config.customDriverName),
                resolutionMultiplier = gpu.floatAttr("resolution-multiplier", config.resolutionMultiplier),
                msaaSamples = gpu.intAttr("msaa-samples", config.msaaSamples),
                highAccuracy = gpu.boolAttr("high-accuracy", config.highAccuracy),
                memoryMapping = GpuMemoryMapping.normalize(gpu.getAttribute("memory-mapping").ifBlank { config.memoryMapping }),
                screenFilter = gpu.stringAttr("screen-filter", config.screenFilter),
                frameGeneration = gpu.stringAttr("frame-generation", config.frameGeneration),
                vSync = gpu.boolAttr("v-sync", config.vSync),
                anisotropicFiltering = gpu.intAttr("anisotropic-filtering", config.anisotropicFiltering),
                asyncPipelineCompilation = gpu.boolAttr("async-pipeline-compilation", config.asyncPipelineCompilation),
                importTextures = gpu.boolAttr("import-textures", config.importTextures),
                exportTextures = gpu.boolAttr("export-textures", config.exportTextures),
                exportAsPng = gpu.boolAttr("export-as-png", config.exportAsPng),
                frameLimit = FrameLimit.normalize(gpu.intAttr("frame-limit", config.frameLimit)),
                shaderCache = gpu.boolAttr("shader-cache", config.shaderCache),
                showCompileShaders = gpu.boolAttr("show-compile-shaders", config.showCompileShaders),
            )
        }
        root.childElement("audio")?.let { audio ->
            config = config.copy(
                audioVolume = audio.intAttr("audio-volume", config.audioVolume),
                ngsEnable = audio.boolAttr("enable-ngs", config.ngsEnable)
            )
        }
        root.childElement("system")?.let { system ->
            config = config.copy(
                pstvMode = system.boolAttr("pstv-mode", config.pstvMode),
                sysButton = system.intAttr("sys-button", config.sysButton),
                sysLang = system.intAttr("sys-lang", config.sysLang)
            )
        }
        root.childElement("emulator")?.let { emulator ->
            config = config.copy(
                fileLoadingDelay = emulator.intAttr("file-loading-delay", config.fileLoadingDelay),
                aspectRatio = when {
                    emulator.hasAttribute("aspect-ratio") -> AspectRatio.of(emulator.getAttribute("aspect-ratio")).key
                    // a profile of a version that only knew "stretched or not"
                    emulator.hasAttribute("stretch-the-display-area") -> AspectRatio.ofStretched(emulator.boolAttr("stretch-the-display-area", false)).key
                    else -> config.aspectRatio
                },
            )
        }
        root.childElement("debug")?.let { debug ->
            config = config.copy(
                logActiveShaders = debug.boolAttr("log-active-shaders", config.logActiveShaders),
                validationLayer = debug.boolAttr("validation-layer", config.validationLayer)
            )
        }
        root.childElement("network")?.let { network ->
            config = config.copy(psnSignedIn = network.boolAttr("psn-signed-in", config.psnSignedIn))
        }
        root.childElement("emucorev")?.let { own ->
            driverMode = own.stringAttrOrNull("gpu-driver-mode")
            requestedDriverName = own.stringAttrOrNull(REQUESTED_DRIVER_ATTRIBUTE)
            overrides = own.stringAttrOrNull(OVERRIDES_ATTRIBUTE)?.let(ConfigOverrides::decode)
            keyboardMouse = own.childElement("keyboard-mouse")
                ?.textContent
                ?.takeIf { it.isNotBlank() }
                ?.let { raw -> runCatching { KeyboardMouseSettingsCodec.decode(JSONObject(raw)) }.getOrNull() }
            config = config.copy(
                enableGamepadOverlay = own.boolAttr("enable-gamepad-overlay", config.enableGamepadOverlay),
                overlayShowTouchSwitch = own.boolAttr("overlay-show-touch-switch", config.overlayShowTouchSwitch),
                overlayScale = own.floatAttr("overlay-scale", config.overlayScale),
                overlayOpacity = own.intAttr("overlay-opacity", config.overlayOpacity),
                touchHaptics = own.boolAttr("touch-haptics", config.touchHaptics),
                touchHapticsPreset = own.intAttr("touch-haptics-preset", config.touchHapticsPreset)
                    .coerceIn(VitaCoreConfig.TOUCH_HAPTICS_PRESET_SOFT, VitaCoreConfig.TOUCH_HAPTICS_PRESET_STRONG),
                touchHapticsStrength = own.intAttr("touch-haptics-strength", config.touchHapticsStrength)
                    .coerceIn(10, 100),
                gyroMode = own.intAttr("gyro-mode", config.gyroMode)
                    .coerceIn(VitaCoreConfig.GYRO_MODE_OFF, VitaCoreConfig.GYRO_MODE_STEERING),
                gyroSensitivity = own.intAttr("gyro-sensitivity", config.gyroSensitivity)
                    .coerceIn(25, 300),
                gyroSmoothing = own.intAttr("gyro-smoothing", config.gyroSmoothing)
                    .coerceIn(0, 90),
                gyroInvertX = own.boolAttr("gyro-invert-x", config.gyroInvertX),
                gyroInvertY = own.boolAttr("gyro-invert-y", config.gyroInvertY),
                analogMultiplier = own.floatAttr("controller-analog-multiplier", config.analogMultiplier),
                gamepadDeadzone = own.floatAttr("gamepad-deadzone", config.gamepadDeadzone),
                gamepadTriggerThreshold = own.floatAttr("gamepad-trigger-threshold", config.gamepadTriggerThreshold),
                gamepadButtonProfile = own.stringAttr("gamepad-button-profile", config.gamepadButtonProfile),
                gamepadBindings = GamepadBindingRules.decode(own.stringAttrOrNull("gamepad-bindings")),
                gamepadVibration = own.boolAttr("gamepad-vibration", config.gamepadVibration),
                gamepadVibrationStrength = own.intAttr("gamepad-vibration-strength", config.gamepadVibrationStrength),
                deviceVibrationFallback = own.boolAttr("device-vibration-fallback", config.deviceVibrationFallback),
                gamepadSwapSticks = own.boolAttr("gamepad-swap-sticks", config.gamepadSwapSticks),
                gamepadInvertLeftX = own.boolAttr("gamepad-invert-left-x", config.gamepadInvertLeftX),
                gamepadInvertLeftY = own.boolAttr("gamepad-invert-left-y", config.gamepadInvertLeftY),
                gamepadInvertRightX = own.boolAttr("gamepad-invert-right-x", config.gamepadInvertRightX),
                gamepadInvertRightY = own.boolAttr("gamepad-invert-right-y", config.gamepadInvertRightY),
                gamepadLeftStickNegativeDeadzone = own.intAttr("gamepad-left-stick-negative-deadzone", config.gamepadLeftStickNegativeDeadzone).coerceIn(0, 30),
                gamepadRightStickNegativeDeadzone = own.intAttr("gamepad-right-stick-negative-deadzone", config.gamepadRightStickNegativeDeadzone).coerceIn(0, 30),
                gamepadLeftStickAntiDeadzone = own.intAttr("gamepad-left-stick-anti-deadzone", config.gamepadLeftStickAntiDeadzone).coerceIn(0, 50),
                gamepadRightStickAntiDeadzone = own.intAttr("gamepad-right-stick-anti-deadzone", config.gamepadRightStickAntiDeadzone).coerceIn(0, 50),
                gamepadLeftStickCurve = own.intAttr("gamepad-left-stick-curve", config.gamepadLeftStickCurve).coerceIn(50, 200),
                gamepadRightStickCurve = own.intAttr("gamepad-right-stick-curve", config.gamepadRightStickCurve).coerceIn(50, 200),
                micEnabled = own.boolAttr("mic-enabled", config.micEnabled),
                micGainPercent = own.intAttr("mic-gain", config.micGainPercent),
                micInputDevice = own.stringAttr("mic-input-device", config.micInputDevice)
            )
        }

        val customDriverOverride = resolveDriverOverride(driverMode,
            if (driverMode == DRIVER_MODE_CUSTOM) requestedDriverName ?: rawDriverName else rawDriverName, base)
        return VitaGameSettingsProfile(
            config = config.copy(customDriverName = customDriverOverride ?: base.customDriverName),
            customDriverOverride = customDriverOverride,
            keyboardMouse = keyboardMouse,
            overrides = overrides ?: ConfigOverrides.LEGACY_PINNED
        )
    }

    private fun writeCustomConfig(
        file: File,
        config: VitaCoreConfig,
        driverMode: String,
        keyboardMouse: KeyboardMouseSettings?,
        launchOnly: Boolean = false,
        overrides: Set<String> = emptySet()
    ) {
        val doc = DocumentBuilderFactory.newInstance().newDocumentBuilder().newDocument()
        val root = doc.createElement("config")
        doc.appendChild(root)

        root.appendChild(doc.createElement("core").apply {
            appendChild(doc.createElement("lle-modules"))
        })
        root.appendChild(doc.createElement("cpu").apply {
            setAttribute("cpu-opt", true.toString())
        })
        root.appendChild(doc.createElement("gpu").apply {
            setAttribute("gpu-idx", "0")
            setAttribute("custom-driver-name", config.customDriverName)
            setAttribute("resolution-multiplier", config.resolutionMultiplier.toString())
            setAttribute("msaa-samples", config.msaaSamples.toString())
            setAttribute("high-accuracy", config.highAccuracy.toString())
            setAttribute("memory-mapping", GpuMemoryMapping.normalize(config.memoryMapping))
            setAttribute("screen-filter", config.screenFilter)
            setAttribute("frame-generation", config.frameGeneration)
            setAttribute("v-sync", config.vSync.toString())
            setAttribute("anisotropic-filtering", config.anisotropicFiltering.toString())
            setAttribute("async-pipeline-compilation", config.asyncPipelineCompilation.toString())
            setAttribute("import-textures", config.importTextures.toString())
            setAttribute("export-textures", config.exportTextures.toString())
            setAttribute("export-as-png", config.exportAsPng.toString())
            setAttribute("frame-limit", FrameLimit.normalize(config.frameLimit).toString())
            setAttribute("shader-cache", config.shaderCache.toString())
            setAttribute("show-compile-shaders", config.showCompileShaders.toString())
        })
        root.appendChild(doc.createElement("audio").apply {
            setAttribute("audio-volume", config.audioVolume.toString())
            setAttribute("enable-ngs", config.ngsEnable.toString())
        })
        root.appendChild(doc.createElement("system").apply {
            setAttribute("pstv-mode", config.pstvMode.toString())
            setAttribute("sys-button", config.sysButton.toString())
            setAttribute("sys-lang", config.sysLang.toString())
            appendChild(doc.createElement("ime-langs").apply {
                appendChild(doc.createElement("lang").apply { textContent = "4" })
            })
        })
        root.appendChild(doc.createElement("emulator").apply {
            setAttribute("file-loading-delay", config.fileLoadingDelay.toString())
            setAttribute("aspect-ratio", config.aspectRatio)
        })
        root.appendChild(doc.createElement("debug").apply {
            setAttribute("log-active-shaders", config.logActiveShaders.toString())
            setAttribute("validation-layer", config.validationLayer.toString())
        })
        root.appendChild(doc.createElement("network").apply {
            setAttribute("psn-signed-in", config.psnSignedIn.toString())
        })
        root.appendChild(doc.createElement("emucorev").apply {
            setAttribute("gpu-driver-mode", driverMode)
            if (driverMode == DRIVER_MODE_CUSTOM) setAttribute(REQUESTED_DRIVER_ATTRIBUTE, config.customDriverName)
            if (launchOnly) setAttribute(LAUNCH_ONLY_ATTRIBUTE, "true")
            // always written: a profile without it is read as a legacy profile (ConfigOverrides.LEGACY_PINNED)
            val pinned = if (config.gamepadBindings.isEmpty()) overrides - "gamepadBindings" else overrides
            setAttribute(OVERRIDES_ATTRIBUTE, ConfigOverrides.encode(pinned))
            setAttribute("enable-gamepad-overlay", config.enableGamepadOverlay.toString())
            setAttribute("overlay-show-touch-switch", config.overlayShowTouchSwitch.toString())
            setAttribute("overlay-scale", config.overlayScale.toString())
            setAttribute("overlay-opacity", config.overlayOpacity.toString())
            setAttribute("touch-haptics", config.touchHaptics.toString())
            setAttribute("touch-haptics-preset", config.touchHapticsPreset.toString())
            setAttribute("touch-haptics-strength", config.touchHapticsStrength.toString())
            setAttribute("gyro-mode", config.gyroMode.toString())
            setAttribute("gyro-sensitivity", config.gyroSensitivity.toString())
            setAttribute("gyro-smoothing", config.gyroSmoothing.toString())
            setAttribute("gyro-invert-x", config.gyroInvertX.toString())
            setAttribute("gyro-invert-y", config.gyroInvertY.toString())
            setAttribute("controller-analog-multiplier", config.analogMultiplier.toString())
            setAttribute("gamepad-deadzone", config.gamepadDeadzone.toString())
            setAttribute("gamepad-trigger-threshold", config.gamepadTriggerThreshold.toString())
            setAttribute("gamepad-button-profile", config.gamepadButtonProfile)
            if (config.gamepadBindings.isNotEmpty()) {
                setAttribute("gamepad-bindings", GamepadBindingRules.encode(config.gamepadBindings))
            }
            setAttribute("gamepad-vibration", config.gamepadVibration.toString())
            setAttribute("gamepad-vibration-strength", config.gamepadVibrationStrength.toString())
            setAttribute("device-vibration-fallback", config.deviceVibrationFallback.toString())
            setAttribute("gamepad-swap-sticks", config.gamepadSwapSticks.toString())
            setAttribute("gamepad-invert-left-x", config.gamepadInvertLeftX.toString())
            setAttribute("gamepad-invert-left-y", config.gamepadInvertLeftY.toString())
            setAttribute("gamepad-invert-right-x", config.gamepadInvertRightX.toString())
            setAttribute("gamepad-invert-right-y", config.gamepadInvertRightY.toString())
            setAttribute("gamepad-left-stick-negative-deadzone", config.gamepadLeftStickNegativeDeadzone.toString())
            setAttribute("gamepad-right-stick-negative-deadzone", config.gamepadRightStickNegativeDeadzone.toString())
            setAttribute("gamepad-left-stick-anti-deadzone", config.gamepadLeftStickAntiDeadzone.toString())
            setAttribute("gamepad-right-stick-anti-deadzone", config.gamepadRightStickAntiDeadzone.toString())
            setAttribute("gamepad-left-stick-curve", config.gamepadLeftStickCurve.toString())
            setAttribute("gamepad-right-stick-curve", config.gamepadRightStickCurve.toString())
            setAttribute("mic-enabled", config.micEnabled.toString())
            setAttribute("mic-gain", config.micGainPercent.toString())
            setAttribute("mic-input-device", config.micInputDevice)
            if (keyboardMouse != null) {
                appendChild(doc.createElement("keyboard-mouse").apply {
                    textContent = KeyboardMouseSettingsCodec.encode(keyboardMouse).toString()
                })
            }
        })

        writeDocument(file, doc)
    }

    private fun isLaunchOnlyConfig(file: File): Boolean = runCatching {
        DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(file).documentElement
            ?.childElement("emucorev")?.boolAttr(LAUNCH_ONLY_ATTRIBUTE, false) == true
    }.getOrDefault(false)

    /** Only driver projection metadata changes; unrelated native and app elements stay in the DOM. */
    private fun writeLaunchProjection(file: File, effective: VitaCoreConfig, requestedOverride: String?) {
        val doc = runCatching { DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(file) }.getOrNull()
        val root = doc?.documentElement
        if (root == null) {
            writeCustomConfig(file, effective, requestedOverride.driverMode(), null)
            return
        }
        val gpu = root.childElement("gpu") ?: doc.createElement("gpu").also(root::appendChild)
        gpu.setAttribute("custom-driver-name", effective.customDriverName)
        val own = root.childElement("emucorev") ?: doc.createElement("emucorev").also(root::appendChild)
        own.setAttribute("gpu-driver-mode", requestedOverride.driverMode())
        own.removeAttribute(LAUNCH_ONLY_ATTRIBUTE)
        if (requestedOverride != null && requestedOverride.isNotBlank()) {
            own.setAttribute(REQUESTED_DRIVER_ATTRIBUTE, requestedOverride)
        } else own.removeAttribute(REQUESTED_DRIVER_ATTRIBUTE)
        writeDocument(file, doc)
    }

    private fun writeDocument(file: File, doc: Document) {
        val output = StringWriter()
        TransformerFactory.newInstance().newTransformer().apply {
            setOutputProperty(OutputKeys.INDENT, "yes")
            setOutputProperty(OutputKeys.ENCODING, "utf-8")
        }.transform(DOMSource(doc), StreamResult(output))
        AtomicTextFile.write(file, output.toString())
    }

    private fun resolveDriverOverride(mode: String?, rawDriverName: String?, base: VitaCoreConfig): String? {
        return when (mode) {
            DRIVER_MODE_GLOBAL -> null
            DRIVER_MODE_SYSTEM -> ""
            DRIVER_MODE_CUSTOM -> rawDriverName.orEmpty()
            else -> when (rawDriverName) {
                null -> null
                base.customDriverName -> null
                else -> rawDriverName
            }
        }
    }

    private fun String?.driverMode(): String {
        return when {
            this == null -> DRIVER_MODE_GLOBAL
            this.isBlank() -> DRIVER_MODE_SYSTEM
            else -> DRIVER_MODE_CUSTOM
        }
    }

    private fun Element.childElement(name: String): Element? {
        val nodes = getElementsByTagName(name)
        for (index in 0 until nodes.length) {
            val element = nodes.item(index) as? Element ?: continue
            if (element.parentNode == this) return element
        }
        return null
    }

    private fun Element.stringAttr(name: String, default: String): String =
        if (hasAttribute(name)) getAttribute(name) else default

    private fun Element.stringAttrOrNull(name: String): String? =
        if (hasAttribute(name)) getAttribute(name) else null

    private fun Element.boolAttr(name: String, default: Boolean): Boolean =
        if (hasAttribute(name)) getAttribute(name).toBooleanStrictOrNull() ?: default else default

    private fun Element.intAttr(name: String, default: Int): Int =
        if (hasAttribute(name)) getAttribute(name).toIntOrNull() ?: default else default

    private fun Element.floatAttr(name: String, default: Float): Float =
        if (hasAttribute(name)) getAttribute(name).toFloatOrNull() ?: default else default

    companion object {
        private val CONFIG_IO_LOCK = Any()
        private const val DRIVER_MODE_GLOBAL = "global"
        private const val DRIVER_MODE_SYSTEM = "system"
        private const val DRIVER_MODE_CUSTOM = "custom"
        private const val REQUESTED_DRIVER_ATTRIBUTE = "gpu-driver-requested"
        private const val LAUNCH_ONLY_ATTRIBUTE = "gpu-driver-launch-only"
        private const val OVERRIDES_ATTRIBUTE = "user-overrides"
    }
}

/** Requested settings stay unchanged; this value is only for the native next-launch projection. */
internal fun resolveGpuDriverForLaunch(
    requestedName: String, device: DeviceGpuSnapshot, installed: List<InstalledGpuDriver>
): String = GpuDriverCompatibility.resolveSelection(
    requestedName, null, device, installed
).nextLaunchName
