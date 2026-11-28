package com.sbro.emucorev.core

import com.sbro.emucorev.BuildConfig

/**
 * Every scalar option of the native core's config.yml (config.h CONFIG_INDIVIDUAL) with its default as the core
 * serializes it. The core only writes values that differ from these defaults; the app uses the table to tell a
 * stored choice from a stale copy of a default and to drop keys the core no longer knows.
 * VitaCoreConfigDefaultsParityTest checks it against config.h, so a changed default cannot drift.
 */
internal object NativeCoreConfigDefaults {
    val defaults: Map<String, String> = linkedMapOf(
        "initial-setup" to "false",
        "gdbstub" to "false",
        "log-active-shaders" to "false",
        "log-uniforms" to "false",
        "log-compat-warn" to "false",
        "validation-layer" to "false",
        "pstv-mode" to "false",
        "show-mode" to "false",
        "demo-mode" to "false",
        "apps-list-grid" to "false",
        "stretch_the_display_area" to "false",
        "fullscreen_hd_res_pixel_perfect" to "false",
        "archive-log" to "false",
        "backend-renderer" to "Vulkan",
        "custom-driver-name" to "",
        "gpu-idx" to "0",
        "resolution-multiplier" to "1",
        "screen-filter" to "Bilinear",
        "v-sync" to "true",
        "anisotropic-filtering" to "1",
        "texture-cache" to "true",
        "async-pipeline-compilation" to "true",
        "show-compile-shaders" to "false",
        "show-shader-cache-warn" to "true",
        "import-textures" to "false",
        "export-textures" to "false",
        "export-as-png" to "true",
        "boot-apps-full-screen" to "false",
        "enable-cheats" to "true",
        "show-live-area-screen" to "false",
        "audio-backend" to "SDL",
        "audio-volume" to "100",
        "ngs-enable" to "true",
        "sys-button" to "1",
        "sys-lang" to "1",
        "sys-date-format" to "2",
        "sys-time-format" to "0",
        "cpu-pool-size" to "10",
        "modules-mode" to "0",
        "delay-background" to "4",
        "delay-start" to "30",
        "background-alpha" to "0.3",
        "log-level" to (if (BuildConfig.DEBUG) "3" else "6"),
        "cpu-opt" to "true",
        "pref-path" to "",
        "discord-rich-presence" to "false",
        "wait-for-debugger" to "false",
        "color-surface-debug" to "false",
        "screenshot-format" to "1",
        "disable-motion" to "false",
        "controller-analog-multiplier" to "1",
        "keyboard-button-select" to "ShiftRight",
        "keyboard-button-start" to "Enter",
        "keyboard-button-up" to "ArrowUp",
        "keyboard-button-right" to "ArrowRight",
        "keyboard-button-down" to "ArrowDown",
        "keyboard-button-left" to "ArrowLeft",
        "keyboard-button-l1" to "KeyQ",
        "keyboard-button-r1" to "KeyE",
        "keyboard-button-l2" to "KeyU",
        "keyboard-button-r2" to "KeyO",
        "keyboard-button-l3" to "KeyF",
        "keyboard-button-r3" to "KeyH",
        "keyboard-button-triangle" to "KeyV",
        "keyboard-button-circle" to "KeyC",
        "keyboard-button-cross" to "KeyX",
        "keyboard-button-square" to "KeyZ",
        "keyboard-leftstick-left" to "KeyA",
        "keyboard-leftstick-right" to "KeyD",
        "keyboard-leftstick-up" to "KeyW",
        "keyboard-leftstick-down" to "KeyS",
        "keyboard-rightstick-left" to "KeyJ",
        "keyboard-rightstick-right" to "KeyL",
        "keyboard-rightstick-up" to "KeyI",
        "keyboard-rightstick-down" to "KeyK",
        "keyboard-button-psbutton" to "KeyP",
        "keyboard-gui-fullscreen" to "F11",
        "keyboard-gui-toggle-touch" to "KeyT",
        "keyboard-toggle-texture-replacement" to "Unbound",
        "keyboard-take-screenshot" to "Unbound",
        "keyboard-pinch-modifier" to "Unbound",
        "keyboard-alternate-pinch-in" to "Unbound",
        "keyboard-alternate-pinch-out" to "Unbound",
        "keyboard-button-select-alt" to "Unbound",
        "keyboard-button-start-alt" to "Unbound",
        "keyboard-button-up-alt" to "Unbound",
        "keyboard-button-right-alt" to "Unbound",
        "keyboard-button-down-alt" to "Unbound",
        "keyboard-button-left-alt" to "Unbound",
        "keyboard-button-l1-alt" to "Unbound",
        "keyboard-button-r1-alt" to "Unbound",
        "keyboard-button-l2-alt" to "Unbound",
        "keyboard-button-r2-alt" to "Unbound",
        "keyboard-button-l3-alt" to "Unbound",
        "keyboard-button-r3-alt" to "Unbound",
        "keyboard-button-triangle-alt" to "Unbound",
        "keyboard-button-circle-alt" to "Unbound",
        "keyboard-button-cross-alt" to "Unbound",
        "keyboard-button-square-alt" to "Unbound",
        "keyboard-leftstick-left-alt" to "Unbound",
        "keyboard-leftstick-right-alt" to "Unbound",
        "keyboard-leftstick-up-alt" to "Unbound",
        "keyboard-leftstick-down-alt" to "Unbound",
        "keyboard-rightstick-left-alt" to "Unbound",
        "keyboard-rightstick-right-alt" to "Unbound",
        "keyboard-rightstick-up-alt" to "Unbound",
        "keyboard-rightstick-down-alt" to "Unbound",
        "keyboard-button-psbutton-alt" to "Unbound",
        "keyboard-gui-fullscreen-alt" to "Unbound",
        "keyboard-gui-toggle-touch-alt" to "Unbound",
        "keyboard-toggle-texture-replacement-alt" to "Unbound",
        "keyboard-take-screenshot-alt" to "Unbound",
        "keyboard-pinch-modifier-alt" to "Unbound",
        "keyboard-alternate-pinch-in-alt" to "Unbound",
        "keyboard-alternate-pinch-out-alt" to "Unbound",
        "user-id" to "",
        "user-auto-connect" to "false",
        "user-lang" to "",
        "show-welcome" to "true",
        "warn-missing-firmware" to "true",
        "check-for-updates" to "false",
        "check-for-updates-mode" to "0",
        "file-loading-delay" to "0",
        "shader-cache" to "true",
        "current-ime-lang" to "4",
        "psn-signed-in" to "0",
        "http-enable" to "true",
        "http-timeout-attempts" to "50",
        "http-timeout-sleep-ms" to "100",
        "http-read-end-attempts" to "10",
        "http-read-end-sleep-ms" to "250",
        "adhoc-addr" to "0",
        "front-camera-type" to "2",
        "front-camera-id" to "",
        "front-camera-image" to "",
        "front-camera-color" to "4294967295",
        "back-camera-type" to "2",
        "back-camera-id" to "",
        "back-camera-image" to "",
        "back-camera-color" to "4294967295",
        "use-angle" to "false",
        "tracy-primitive-impl" to "false"
    )

    /** config.h CONFIG_DEBUG_ONLY: debug builds only, a release core neither reads nor writes them. */
    val debugOnlyDefaults: Map<String, String> = linkedMapOf(
        "tu-debug" to "",
        "hang-dump-seconds" to "0"
    )

    /** config.h CONFIG_VECTOR: block sequences the app cannot round-trip; the core falls back to its defaults. */
    val sequenceKeys: Set<String> = linkedSetOf(
        "controller-binds",
        "controller-axis-binds",
        "controller-led-color",
        "lle-modules",
        "ime-langs",
        "tracy-advanced-profiling-modules"
    )

    /** The scalar keys the core of this build reads. */
    val forBuild: Map<String, String> = if (BuildConfig.DEBUG) defaults + debugOnlyDefaults else defaults

    /** Whether [value] is the core default [default]: numbers compare as numbers ("1.0" is "1", 0.300000012 is 0.3). */
    fun sameValue(value: String, default: String): Boolean {
        if (value == default) return true
        val number = value.toDoubleOrNull()
        val defaultNumber = default.toDoubleOrNull()
        if (number != null && defaultNumber != null) return kotlin.math.abs(number - defaultNumber) <= 1e-6 * maxOf(1.0, kotlin.math.abs(defaultNumber))
        return value.equals(default, ignoreCase = true) && value.lowercase() in setOf("true", "false")
    }
}
