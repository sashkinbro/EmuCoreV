// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.nativeui.shell

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PorterDuff
import android.graphics.PorterDuffColorFilter
import android.graphics.Rect
import android.graphics.RectF
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import android.text.TextUtils
import com.sbro.emucorev.nativeui.ShellTextDirection
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone
import kotlin.math.abs
import kotlin.math.roundToInt

/** Options of the native shell mode only (never the application's own settings). */
class ShellSettings(context: Context) {
    private val prefs = context.getSharedPreferences("native_shell_settings", Context.MODE_PRIVATE)

    var waveTheme: String
        get() = prefs.getString("wave_theme", DEFAULT_THEME) ?: DEFAULT_THEME
        set(value) = prefs.edit().putString("wave_theme", value).apply()
    var systemSounds: Boolean
        get() = prefs.getBoolean("system_sounds", true)
        set(value) = prefs.edit().putBoolean("system_sounds", value).apply()
    /** Sound & Display > System Music: the theme's Home BGM. */
    var systemMusic: Boolean
        get() = prefs.getBoolean("system_music", true)
        set(value) = prefs.edit().putBoolean("system_music", value).apply()
    /** 0 full screen (adaptive), 1 original 960x544 aspect. */
    var displayArea: Int
        get() = prefs.getInt("display_area", 0)
        set(value) = prefs.edit().putInt("display_area", value).apply()
    // The quick menu's brightness and this page's are one value (the quick menu's preferences).
    private val quickMenu = context.getSharedPreferences("native_shell_quick_menu", Context.MODE_PRIVATE)
    /** Sound & Display > Brightness: window brightness 0..1, negative = the device setting. */
    var brightness: Float
        get() = quickMenu.getFloat("brightness", -1f)
        set(value) = quickMenu.edit().putFloat("brightness", value).apply()
    /** Sound & Display > Start Screensaver (/CONFIG/DISPLAY/dimming_interval): seconds, 0 = off. */
    var screensaver: Int
        get() = prefs.getInt("screensaver", 0)
        set(value) = prefs.edit().putInt("screensaver", value).apply()
    /** Accessibility > Larger Text / Bold Text. */
    var largerText: Boolean
        get() = prefs.getBoolean("larger_text", false)
        set(value) = prefs.edit().putBoolean("larger_text", value).apply()
    var boldText: Boolean
        get() = prefs.getBoolean("bold_text", false)
        set(value) = prefs.edit().putBoolean("bold_text", value).apply()
    /** Notifications > Enable Notification Alerts. */
    var notificationAlerts: Boolean
        get() = prefs.getBoolean("notification_alerts", true)
        set(value) = prefs.edit().putBoolean("notification_alerts", value).apply()
    /** Notifications > Download Status > Show on Screen. */
    var downloadShow: Boolean
        get() = prefs.getBoolean("download_show", true)
        set(value) = prefs.edit().putBoolean("download_show", value).apply()
    /** Notifications > Download Status > Play Sound. */
    var downloadSound: Boolean
        get() = prefs.getBoolean("download_sound", true)
        set(value) = prefs.edit().putBoolean("download_sound", value).apply()

    // Pages that only keep their value here (the core has nothing to act on): Power Save, Flight Mode, Network,
    // Devices, Security.
    /** Settings > System > System Information > MAC Address: a pseudo address made once and kept (locally administered, unicast). */
    val macAddress: String
        get() {
            prefs.getString("mac_address", null)?.let { return it }
            val bytes = ByteArray(6).also { java.security.SecureRandom().nextBytes(it) }
            bytes[0] = ((bytes[0].toInt() and 0xFC) or 0x02).toByte()
            val value = bytes.joinToString(":") { "%02X".format(it) }
            prefs.edit().putString("mac_address", value).apply()
            return value
        }
    /** Settings > Flight Mode (/CONFIG/SYSTEM/flight_mode). */
    var flightMode: Boolean
        get() = prefs.getBoolean("flight_mode", false)
        set(value) = prefs.edit().putBoolean("flight_mode", value).apply()
    /** Power Save > Enter Standby Mode Automatically (/CONFIG/POWER_SAVING/suspend_interval), seconds; default 3 minutes. */
    var standbyInterval: Int
        get() = prefs.getInt("standby_interval", 180)
        set(value) = prefs.edit().putInt("standby_interval", value).apply()
    /** Power Save > Show battery percentage. PROVISIONAL: not a firmware option; the status bar then shows the level next to the battery icon. */
    var showBatteryPercent: Boolean
        get() = prefs.getBoolean("show_battery_percent", false)
        set(value) = prefs.edit().putBoolean("show_battery_percent", value).apply()
    /** Network > Wi-Fi Settings: Wi-Fi and Save Access Point Automatically. */
    var wifiOn: Boolean
        get() = prefs.getBoolean("wifi_on", true)
        set(value) = prefs.edit().putBoolean("wifi_on", value).apply()
    var saveApAutomatically: Boolean
        get() = prefs.getBoolean("save_ap_auto", true)
        set(value) = prefs.edit().putBoolean("save_ap_auto", value).apply()
    /** Devices: Bluetooth Feature (/CONFIG/BT/bt_enable), its microphone priority (bt_mic), controller vibration. */
    var bluetoothOn: Boolean
        get() = prefs.getBoolean("bt_enable", false)
        set(value) = prefs.edit().putBoolean("bt_enable", value).apply()
    var bluetoothMic: Boolean
        get() = prefs.getBoolean("bt_mic", false)
        set(value) = prefs.edit().putBoolean("bt_mic", value).apply()
    var controllerVibration: Boolean
        get() = prefs.getBoolean("controller_vibration", true)
        set(value) = prefs.edit().putBoolean("controller_vibration", value).apply()
    /** Devices > External Keyboard > Type (index of the language list). */
    var keyboardType: Int
        get() = prefs.getInt("keyboard_type", 3)
        set(value) = prefs.edit().putInt("keyboard_type", value).apply()
    internal val passcode = PasscodeStore(prefs)
    /** Security > Screen Lock > Confirm passcode when unlocking. */
    var requirePasscode: Boolean
        get() = prefs.getBoolean("require_passcode", false)
        set(value) = prefs.edit().putBoolean("require_passcode", value).apply()

    /** Settings > Format > Restore Settings: every option back to its default. */
    fun restore() {
        prefs.edit().clear().apply()
        quickMenu.edit().clear().apply()
    }

    companion object { const val DEFAULT_THEME = "effects_default_0512_01" }
}

/**
 * The firmware system settings games read as well (SceSystemParam): language (SceSystemParamLang,
 * 0 Japanese ... 19 Turkish), date format (0 YYYY/MM/DD, 1 DD/MM/YYYY, 2 MM/DD/YYYY) and time
 * format (0 12-hour, 1 24-hour).
 */
data class ShellSystemSettings(val language: Int, val dateFormat: Int, val timeFormat: Int)

/** A launch error kept for Settings > System > Error History. */
data class ShellError(val epochMillis: Long, val titleId: String, val title: String, val message: String, val seen: Boolean = true)

/** The connection of the device as Internet Connection Status and Test show it. */
class ShellConnection(val kind: Kind, val signalPercent: Int?, val address: String?, val gateway: String?,
    val dns: List<String>, val online: Boolean) {
    enum class Kind { NONE, WIFI, MOBILE, LAN }
}

/** What Settings needs from the shell besides drawing pages. */
interface SettingsActions {
    val settings: ShellSettings
    fun applyDisplayArea(mode: Int)
    fun exitMode()
    /** Installed custom themes and the active one. */
    val customThemes: List<ShellThemes.Theme>
    val activeCustomTheme: String?
    fun selectWaveTheme(name: String)
    fun selectCustomTheme(id: String)
    fun installTheme()
    fun deleteTheme(id: String)
    /** Background and wave colour (ARGB) of a wave theme's picture. */
    fun waveTile(name: String): Pair<Int, Int>?
    /** The firmware's own picture of its default theme. */
    val defaultThemePicture: File?
    val startPhoto: File
    val hasStartPhoto: Boolean
    fun pickStartPhoto()
    fun clearStartPhoto()
    /** Home Screen Backgrounds > Enter Edit Mode: Home in edit mode, where each page chooses its background. */
    fun enterHomeEditMode()
    fun applyMusic()
    /** Language, date and time format, shared with the games. */
    var system: ShellSystemSettings
    /** The system language changed: titles and LiveAreas follow it. */
    fun applyLanguage()
    fun applyClock()
    fun applyBrightness()
    /** The brightness shown while [ShellSettings.brightness] follows the device (0..1). */
    val deviceBrightness: Float
    fun applyNotifications()
    /** Show battery percentage changed: the status bar text is drawn or removed. */
    fun applyBatteryPercent()

    /** Flight Mode changed: the status bar shows its icon. */
    fun applyFlightMode()
    /** Larger Text / Bold Text changed: the shell's text is drawn again. */
    fun applyText()
    /** Version of the installed system software (firmware PUP), null when unknown. */
    val systemSoftwareVersion: String?
    /** Free and total bytes of the emulated memory card, null when unknown. */
    val memoryCard: Pair<Long, Long>?
    val connection: ShellConnection
    /** The entry of Error History was opened: its mark goes. */
    fun errorSeen(error: ShellError)
    val errorHistory: List<ShellError>
    /** Intellectual Property Notices: (title, text) of every notice this application carries. */
    val notices: List<Pair<String, String>>
    /** True when a system software update file can be installed (the host's firmware installer). */
    val systemUpdateAvailable: Boolean
    fun systemUpdate()
    /** Format > Restore Settings. */
    fun restoreSettings()
    /** Runs the passcode dialog; [done] follows once it was set or entered rightly. */
    fun askPasscode(change: Boolean, done: () -> Unit)
    /** Confirm passcode when unlocking changed. */
    fun applyPasscode()
}

/**
 * Settings (NPXS10015) for this mode. The tree, its order and its items are the firmware's
 * (vs0:app/NPXS10015/eboot.bin carries the system_settings XML of every page: root
 * system_settings.xml; theme_settings, sound_settings, datetime_settings, language_settings,
 * notification_settings(_status), accessibility, console_info, reset, update_settings),
 * strings from the *_plugin RCOs. Items the firmware hides on a handheld Vita (PS TV,
 * mobile network, development) are left out; items that exist on a Vita but have nothing to act
 * on here are shown disabled. Pages are laid out from system_settings_main templates: 960x64
 * header from y 32 (32 px bold title, 960x2 separator 69cb3790), 960x448 list from y 96, 840x80
 * buttons (bg 29b91f26, glow d0a272a1), 60x60 icon, 28 px bold label, 20 px bold value, 46x46
 * arrow 1845d10d or check box 23f741a2. A firmware "list" opens the PAF popup list
 * (system_settings_core page_popup_list_view) with its choices; page options (theme preview) are
 * the options corner button's popup list.
 */
class SettingsApp(private val actions: SettingsActions) : ShellApp(TITLE_ID) {
    private data class Ref(val key: Int, val arg: String = "")

    private class Item(
        val label: String,
        val icon: Int = 0,
        val value: String? = null,
        val check: Boolean? = null,
        val arrow: Boolean = false,
        val enabled: Boolean = true,
        /** Multi-line text without a button plate. */
        val text: Boolean = false,
        /** Preview images drawn side by side (theme preview). */
        val images: List<File?>? = null,
        /** A PAF slidebar with this value (0..1), reported to [onSlide]. */
        val slider: Float = -1f,
        val onSlide: ((Float) -> Unit)? = null,
        /** What the row does, behind its "?" button. */
        val help: String? = null,
        /** A picture tile, three in a line. */
        val tile: Tile? = null,
        /** A button of its own width in the middle, at least this wide. */
        val button: Float = 0f,
        /** The text of a page above its picture (template d7e925ae). */
        val pageText: Boolean = false,
        /** No wrench before the label. */
        val bare: Boolean = false,
        /** An icon of its own, further in (the entries of Notifications). */
        val inset: Boolean = false,
        /** Label and value as two columns of thin text without a plate (the information pages). */
        val info: Boolean = false,
        /** Free and total bytes of the memory card, between two lines. */
        val card: Pair<Long, Long>? = null,
        /** The second, smaller line of an Error History entry. */
        val detail: String? = null,
        /** An Error History entry that was not opened yet. */
        val unread: Boolean = false,
        /** The greeting of the PlayStation Network page. */
        val greeting: Boolean = false,
        val action: (() -> Unit)? = null,
    ) {
        val selectable get() = enabled && (action != null || onSlide != null) && !text && images == null
    }

    /** A tile of theme_settings template a3deb845: a picture, or an icon on the frame. */
    private class Tile(val picture: File? = null, val wave: Pair<Int, Int>? = null, val icon: Int = 0, val filled: Boolean = false)

    private val stack = ArrayList<Ref>()
    @Volatile private var shown: List<Item> = emptyList()
    /** The page's options (options corner button / triangle), set while the page is built. */
    @Volatile private var pageOptions: List<Pair<String, () -> Unit>> = emptyList()
    /** What each item of the open popup list does. */
    @Volatile private var popupChoices: List<() -> Unit> = emptyList()
    /** The row the last selection came from (a popup list points at it). */
    private var lastRow = -1
    @Volatile private var currentHost: ShellAppHost? = null

    /** Rebuilds the visible page after an asynchronous change (theme install, photo pick). */
    fun refresh() {
        val host = currentHost ?: return
        if (stack.isNotEmpty()) show(host, ShellTransition.REPLACE)
    }

    override fun open(host: ShellAppHost) {
        stack.clear()
        stack += Ref(ROOT)
        show(host, ShellTransition.OPEN)
    }

    override fun onRow(host: ShellAppHost, key: Int, row: Int) {
        if (stack.lastOrNull()?.key != key) return
        when {
            row == OPTIONS_ROW -> pageOptions.takeIf { it.isNotEmpty() }?.let { options ->
                popupChoices = options.map { it.second }
                host.popup(options.map { it.first }, OPTIONS_ROW)
            }
            row <= HELP_ROW_BASE -> shown.getOrNull(HELP_ROW_BASE - row)?.let { item -> item.help?.let { host.help(item.label, it) } }
            row <= POPUP_ROW_BASE -> popupChoices.getOrNull(POPUP_ROW_BASE - row)?.invoke()
            row <= SLIDER_ROW_BASE -> shown.firstOrNull { it.onSlide != null }?.onSlide?.invoke((SLIDER_ROW_BASE - row) / 1000f)
            else -> {
                lastRow = row
                shown.getOrNull(row)?.takeIf { it.selectable }?.action?.invoke()
            }
        }
    }

    override fun onBack(host: ShellAppHost, key: Int) {
        // The first page: the application stays running behind its LiveArea, where it was.
        if (stack.size <= 1) { host.close(); return }
        stack.removeAt(stack.lastIndex)
        show(host, ShellTransition.POP)
    }

    private fun push(host: ShellAppHost, ref: Ref) {
        stack += ref
        show(host, ShellTransition.PUSH)
    }

    /** Back to the parent page (a choice was made in a list). */
    private fun pop(host: ShellAppHost) = onBack(host, stack.last().key)

    private fun replace(host: ShellAppHost) = show(host, ShellTransition.REPLACE)

    private fun show(host: ShellAppHost, transition: ShellTransition) {
        currentHost = host
        host.show(page(host, stack.last()), transition)
    }

    private fun page(host: ShellAppHost, ref: Ref): ShellPage {
        pageOptions = emptyList()
        val (title, items) = build(host, ref)
        shown = items
        val text = PafText(host.resources)
        val icon = if (ref.key in WRENCH_PAGES) ICON_ITEM else 0
        // Theme and Background: only the first row has the wrench, the others are set in.
        val rows = if (items.any { it.tile != null }) items.mapIndexed { index, it -> tileRow(host, text, it, index, items.size) }
            else items.mapIndexed { index, it ->
                when {
                    it.info -> infoRow(text, it, index == 0)
                    it.card != null -> cardRow(host, text, it)
                    it.detail != null -> errorRow(host, text, it)
                    it.greeting -> greetingRow(text, it.label)
                    ref.key == IP_NOTICE -> noticeRow(text, it.label)
                    else -> row(host, text, it, icon, ref.key == THEME_BACKGROUND && index > 0)
                }
            }
        val background = when (ref.key) {
            PSN -> BACKGROUND_PSN
            IP_NOTICE -> 0
            else -> BACKGROUND
        }
        return ShellPage(TITLE_ID, ref.key, background, header(host, text, title),
            floatArrayOf(0f, 32f, 960f, 64f), floatArrayOf(0f, 96f, 960f, 448f), rows,
            options = pageOptions.isNotEmpty(),
            cornerColor = when (ref.key) {
                PSN -> CORNER_BLUE
                IP_NOTICE -> CORNER_GREY
                in DARK_CORNER_PAGES -> CORNER_DARK
                else -> CORNER_GREEN
            })
    }

    private fun build(host: ShellAppHost, ref: Ref): Pair<String, List<Item>> {
        val s = actions.settings
        fun str(id: Int) = host.string(id)
        fun link(label: Int, icon: Int = 0, value: String? = null, arrow: Boolean = true, key: Int, inset: Boolean = false) =
            Item(str(label), icon, value, arrow = arrow, inset = inset, action = { push(host, Ref(key)) })
        // Arrow and check box as the console has them on this row.
        fun greyed(label: Int, icon: Int = 0, help: Int = 0, check: Boolean? = null, arrow: Boolean = false, bare: Boolean = false) =
            Item(str(label), icon, check = check, arrow = arrow, enabled = false, bare = bare, inset = icon != 0,
                help = if (help != 0) str(help) else null)
        fun toggle(label: Int, checked: Boolean, set: (Boolean) -> Unit) =
            Item(str(label), check = checked, action = { set(!checked); replace(host) })
        fun info(label: Int, value: String) = Item(str(label), value = value, info = true)
        /**
         * A firmware list item: its value, and its choices in the PAF popup list (min_width of the
         * list element); a choice is applied and the page shows the new value.
         */
        fun list(label: Int, choices: List<String>, selected: Int, minWidth: Float = 0f, set: (Int) -> Unit) =
            Item(str(label), value = choices.getOrNull(selected), action = {
                popupChoices = choices.indices.map { index -> { set(index); replace(host) } }
                host.popup(choices, lastRow, minWidth, selected)
            })
        return when (ref.key) {
            // system_settings.xml: the retail order; sandbox, framework test, IDU and debug items are development only.
            ROOT -> str(R.string.native_ui_settings) to listOf(
                Item(str(R.string.native_ui_set_flight_mode), ICON_FLIGHT_MODE, check = s.flightMode,
                    help = str(R.string.native_ui_set_flight_mode_help),
                    action = { s.flightMode = !s.flightMode; actions.applyFlightMode(); replace(host) }),
                Item(str(R.string.native_ui_set_system_update), ICON_SYSTEM_UPDATE, arrow = true,
                    enabled = actions.systemUpdateAvailable, action = { push(host, Ref(SYSTEM_UPDATE)) }),
                link(R.string.native_ui_set_network, ICON_NETWORK, key = NETWORK),
                link(R.string.native_ui_set_psn, ICON_PSN, key = PSN),
                link(R.string.native_ui_set_devices, ICON_DEVICES, key = DEVICES),
                link(R.string.native_ui_set_notifications, ICON_NOTIFICATIONS, key = NOTIFICATIONS),
                link(R.string.native_ui_set_sound_display, ICON_SOUND, key = SOUND_DISPLAY),
                link(R.string.native_ui_set_theme_background, ICON_THEME, key = THEME_BACKGROUND),
                link(R.string.native_ui_set_location_data, ICON_LOCATION, key = LOCATION),
                link(R.string.native_ui_set_security, ICON_SECURITY, key = SECURITY),
                link(R.string.native_ui_set_date_time, ICON_CLOCK, key = DATE_TIME),
                link(R.string.native_ui_set_language, ICON_LANGUAGE, key = LANGUAGE),
                link(R.string.native_ui_set_accessibility, ICON_ACCESSIBILITY, key = ACCESSIBILITY),
                link(R.string.native_ui_set_system, ICON_SYSTEM, key = SYSTEM),
                link(R.string.native_ui_set_format, ICON_FORMAT, key = FORMAT),
                link(R.string.native_ui_set_power_save, ICON_POWER_SAVE, key = POWER_SAVE),
                // EmuCoreV addition, last as the firmware appends its extra (development) items.
                Item(str(R.string.native_ui_set_exit_mode), ICON_EXIT, action = { actions.exitMode() }),
            )
            // powersave_settings: Enter Standby Mode Automatically (retail list 1, 3, 5, 10, 30 minutes, default 3).
            POWER_SAVE -> str(R.string.native_ui_set_power_save) to listOf(
                list(R.string.native_ui_set_standby_auto, STANDBY_VALUES.map { standbyLabel(host, it) },
                    STANDBY_VALUES.indexOf(s.standbyInterval)) { s.standbyInterval = STANDBY_VALUES[it] },
                // EmuCoreV addition (PROVISIONAL, beyond the firmware), after the firmware's item.
                toggle(R.string.native_ui_set_show_battery_percent, s.showBatteryPercent) {
                    s.showBatteryPercent = it; actions.applyBatteryPercent()
                },
            )
            // network_settings: Wi-Fi Settings, Internet Connection Test and Status (no connection of its own here).
            NETWORK -> str(R.string.native_ui_set_network) to listOf(
                link(R.string.native_ui_set_wifi_settings, arrow = false, key = WIFI),
                link(R.string.native_ui_set_inet_test, arrow = false, key = INET_TEST),
                link(R.string.native_ui_set_inet_status, arrow = false, key = INET_STATUS),
            )
            WIFI -> str(R.string.native_ui_set_wifi_settings) to listOf(
                toggle(R.string.native_ui_set_wifi, s.wifiOn) { s.wifiOn = it },
                toggle(R.string.native_ui_set_save_ap_auto, s.saveApAutomatically) { s.saveApAutomatically = it },
            )
            // wifi_settings: what the console's own test and status name, taken from the connection of the device.
            INET_TEST -> {
                val connection = actions.connection
                fun result(good: Boolean) = str(if (good) R.string.native_ui_net_successful else R.string.native_ui_net_failed)
                str(R.string.native_ui_set_inet_test) to listOf(
                    info(R.string.native_ui_net_obtain_ip, result(connection.address != null)),
                    info(R.string.native_ui_net_connection, result(connection.online)),
                )
            }
            INET_STATUS -> {
                val connection = actions.connection
                str(R.string.native_ui_set_inet_status) to listOfNotNull(
                    info(R.string.native_ui_set_network, str(when (connection.kind) {
                        ShellConnection.Kind.NONE -> R.string.native_ui_net_not_connected
                        ShellConnection.Kind.WIFI -> R.string.native_ui_set_wifi
                        ShellConnection.Kind.MOBILE -> R.string.native_ui_net_mobile
                        ShellConnection.Kind.LAN -> R.string.native_ui_net_lan
                    })),
                    connection.signalPercent?.let { info(R.string.native_ui_net_signal, "$it%") },
                    connection.address?.let { info(R.string.native_ui_net_ip, it) },
                    connection.gateway?.let { info(R.string.native_ui_net_gateway, it) },
                    connection.dns.getOrNull(0)?.let { info(R.string.native_ui_net_dns1, it) },
                    connection.dns.getOrNull(1)?.let { info(R.string.native_ui_net_dns2, it) },
                )
            }
            // peripherals_settings: wireless controllers, Bluetooth devices, external keyboard.
            DEVICES -> str(R.string.native_ui_set_devices) to listOf(
                link(R.string.native_ui_set_wireless_controllers, arrow = false, key = CONTROLLERS),
                link(R.string.native_ui_set_bt_devices, arrow = false, key = BLUETOOTH),
                link(R.string.native_ui_set_external_keyboard, arrow = false, key = KEYBOARD),
            )
            CONTROLLERS -> str(R.string.native_ui_set_wireless_controllers) to listOf(
                toggle(R.string.native_ui_set_enable_vibration, s.controllerVibration) { s.controllerVibration = it },
            )
            BLUETOOTH -> str(R.string.native_ui_set_bt_devices) to listOf(
                toggle(R.string.native_ui_set_bt, s.bluetoothOn) { s.bluetoothOn = it },
                toggle(R.string.native_ui_set_bt_mic, s.bluetoothMic) { s.bluetoothMic = it },
            )
            // The firmware's keyboard type list is the keyboard layouts; the system languages stand in. PROVISIONAL.
            KEYBOARD -> str(R.string.native_ui_set_external_keyboard) to listOf(
                list(R.string.native_ui_set_type, SYSTEM_LANGUAGES.map { str(it.second) },
                    s.keyboardType.coerceIn(0, SYSTEM_LANGUAGES.size - 1), SYSTEM_LANGUAGE_MIN_WIDTH) { s.keyboardType = it },
            )
            // security_settings: Screen Lock asks for the passcode, or for a new one when there is none.
            SECURITY -> str(R.string.native_ui_set_security) to listOf(
                Item(str(R.string.native_ui_set_screen_lock), action = {
                    val first = !s.passcode.isSet
                    actions.askPasscode(change = false) {
                        // PROVISIONAL: a new passcode is asked for at once.
                        if (first) { s.requirePasscode = true; actions.applyPasscode() }
                        push(host, Ref(SCREEN_LOCK))
                    }
                }),
            )
            SCREEN_LOCK -> str(R.string.native_ui_set_screen_lock) to listOf(
                toggle(R.string.native_ui_set_require_passcode, s.requirePasscode) { s.requirePasscode = it; actions.applyPasscode() },
                Item(str(R.string.native_ui_set_change_passcode), action = { actions.askPasscode(change = true) {} }),
            )
            // psn_settings: the sign-up entry (no account services here).
            PSN -> str(R.string.native_ui_set_psn) to listOf(
                Item(str(R.string.native_ui_psn_welcome), greeting = true),
                greyed(R.string.native_ui_set_signup, arrow = true),
            )
            // location_settings: the switch; there is no location to give to games here.
            LOCATION -> str(R.string.native_ui_set_location_data) to
                listOf(greyed(R.string.native_ui_set_use_location, help = R.string.native_ui_set_use_location_help, check = false))
            // update_settings: Wi-Fi, PS3 and PC; the update file comes from the host's firmware installer.
            SYSTEM_UPDATE -> str(R.string.native_ui_set_system_update) to listOf(
                greyed(R.string.native_ui_set_update_wifi),
                Item(str(R.string.native_ui_set_update_pc), arrow = true, action = { actions.systemUpdate() }),
                greyed(R.string.native_ui_set_update_ps3),
            )
            // notification_settings: the main switch, then the function entries (eboot table LAUPDATE,
            // LOGSTATUS0, FRIEND_ST, FRIEND_REQ); only downloads exist here.
            NOTIFICATIONS -> str(R.string.native_ui_set_notifications) to listOf(
                toggle(R.string.native_ui_set_enable_alerts, s.notificationAlerts) {
                    s.notificationAlerts = it; actions.applyNotifications()
                },
                greyed(R.string.native_ui_set_livearea_status, ICON_LIVEAREA, arrow = true),
                link(R.string.native_ui_set_download_status, ICON_DOWNLOADS, key = DOWNLOAD_STATUS, inset = true),
                greyed(R.string.native_ui_set_friends_online, ICON_FRIENDS, arrow = true),
                greyed(R.string.native_ui_set_friend_requests, ICON_FRIENDS, arrow = true),
            )
            // notification_settings_status.
            DOWNLOAD_STATUS -> str(R.string.native_ui_set_download_status) to listOf(
                toggle(R.string.native_ui_set_show_on_screen, s.downloadShow) {
                    s.downloadShow = it; actions.applyNotifications()
                },
                greyed(R.string.native_ui_set_light_ps_button, check = false),
                toggle(R.string.native_ui_set_play_sound, s.downloadSound) { s.downloadSound = it },
            )
            // sound_settings: Resolution and RGB Range are PS TV only; Display Area Settings (also PS TV)
            // is this mode's display area. System Sounds is an EmuCoreV addition, last.
            SOUND_DISPLAY -> str(R.string.native_ui_set_sound_display) to listOf(
                link(R.string.native_ui_set_brightness, key = BRIGHTNESS),
                list(R.string.native_ui_set_display_area,
                    listOf(str(R.string.native_ui_set_full), str(R.string.native_ui_set_original)), s.displayArea) {
                    s.displayArea = it; actions.applyDisplayArea(it)
                },
                list(R.string.native_ui_set_screensaver, SCREENSAVER_VALUES.map { screensaverLabel(host, it) },
                    SCREENSAVER_VALUES.indexOf(s.screensaver)) {
                    s.screensaver = SCREENSAVER_VALUES[it]; actions.applyBrightness()
                },
                toggle(R.string.native_ui_set_system_music, s.systemMusic) { s.systemMusic = it; actions.applyMusic() },
                greyed(R.string.native_ui_set_avls, help = R.string.native_ui_set_avls_help, check = false),
                greyed(R.string.native_ui_set_mute_automatically, help = R.string.native_ui_set_mute_help, check = false),
                toggle(R.string.native_ui_set_system_sounds, s.systemSounds) { s.systemSounds = it },
            )
            // display_brightness_setting: one PAF slidebar (the quick menu's slidebar style 30396cea).
            BRIGHTNESS -> {
                val level = (if (s.brightness < 0f) actions.deviceBrightness else s.brightness).coerceIn(0f, 1f)
                str(R.string.native_ui_set_brightness) to listOf(
                    Item(str(R.string.native_ui_set_brightness), slider = level, onSlide = { value ->
                        s.brightness = value.coerceIn(0.01f, 1f)
                        actions.applyBrightness()
                    }),
                )
            }
            // theme_settings: Theme, Start Screen, Home Screen Backgrounds.
            THEME_BACKGROUND -> str(R.string.native_ui_set_theme_background) to listOf(
                link(R.string.native_ui_set_theme, value = themeName(host), arrow = false, key = THEME),
                link(R.string.native_ui_set_start_screen, key = START_SCREEN),
                link(R.string.native_ui_set_home_backgrounds, key = HOME_BACKGROUNDS),
            )
            THEME -> str(R.string.native_ui_set_theme) to buildList {
                val custom = actions.activeCustomTheme
                fun wave(label: Int, effect: String, tile: Tile) = Item(str(label), tile = tile,
                    check = custom == null && s.waveTheme == effect,
                    action = { actions.selectWaveTheme(effect); replace(host) })
                add(wave(R.string.native_ui_set_default, ShellSettings.DEFAULT_THEME, Tile(actions.defaultThemePicture)))
                STANDARD_THEMES.forEach { (effect, name) -> add(wave(name, effect, Tile(wave = actions.waveTile(effect)))) }
                actions.customThemes.forEach { theme ->
                    add(Item(theme.title, check = theme.id == custom,
                        tile = Tile(theme.homePreview ?: theme.homeBackgrounds.firstOrNull() ?: theme.startScreen),
                        action = { push(host, Ref(THEME_DETAIL, theme.id)) }))
                }
                add(Item(str(R.string.native_ui_set_install_theme), tile = Tile(icon = ICON_THEME, filled = true),
                    action = { actions.installTheme() }))
            }
            // setting_list_custom_theme_detail, template 0cf82630: the Home and Start screen previews
            // (360 wide each) and the paf "Select" button; Information and Delete in the options
            // (theme_settings corner_button template 2ef44d83, paf common style d7220c5c).
            THEME_DETAIL -> {
                val theme = actions.customThemes.firstOrNull { it.id == ref.arg } ?: return emptyPage(host)
                theme.title to listOf(
                    Item("", images = listOf(theme.homePreview ?: theme.homeBackgrounds.firstOrNull(),
                        theme.startPreview ?: theme.startScreen)),
                    Item(str(R.string.native_ui_set_select), button = 346f, action = { actions.selectCustomTheme(theme.id); pop(host) }),
                ).also {
                    pageOptions = listOf(
                        str(R.string.native_ui_information) to { push(host, Ref(THEME_INFO, theme.id)) },
                        str(R.string.native_ui_set_delete) to { push(host, Ref(THEME_DELETE, theme.id)) },
                    )
                }
            }
            // setting_list_custom_theme_information: Name, Provider, Updated, Size, Version.
            THEME_INFO -> {
                val theme = actions.customThemes.firstOrNull { it.id == ref.arg } ?: return emptyPage(host)
                val none = str(R.string.native_ui_set_value_none)
                str(R.string.native_ui_information) to listOf(
                    info(R.string.native_ui_info_name, theme.title),
                    info(R.string.native_ui_set_provider, theme.provider ?: none),
                    info(R.string.native_ui_info_updated, date(theme.dir.lastModified())),
                    info(R.string.native_ui_info_size, host.formatSize(theme.dir.walkTopDown()
                        .filter(File::isFile).sumOf(File::length))),
                    info(R.string.native_ui_info_version, theme.version ?: none),
                )
            }
            THEME_DELETE -> {
                val theme = actions.customThemes.firstOrNull { it.id == ref.arg } ?: return emptyPage(host)
                theme.title to listOf(
                    Item(str(R.string.native_ui_set_delete_theme_confirm), text = true),
                    Item(str(R.string.native_ui_ok), action = {
                        actions.deleteTheme(theme.id)
                        // Back to the theme list (the preview of a deleted theme is gone).
                        while (stack.size > 1 && stack.last().key != THEME) stack.removeAt(stack.lastIndex)
                        show(host, ShellTransition.POP)
                    }),
                    Item(str(R.string.native_ui_cancel), action = { pop(host) }),
                )
            }
            START_SCREEN -> str(R.string.native_ui_set_start_screen) to listOf(
                Item(str(R.string.native_ui_set_image), check = actions.hasStartPhoto,
                    tile = Tile(actions.startPhoto.takeIf { actions.hasStartPhoto }, icon = ICON_PHOTOS, filled = true),
                    action = { actions.pickStartPhoto() }),
                Item(str(R.string.native_ui_set_default), check = !actions.hasStartPhoto, tile = Tile(actions.defaultThemePicture),
                    action = { actions.clearStartPhoto(); replace(host) }),
            )
            // Template d7e925ae: the text and the "Enter Edit Mode" button; each Home page chooses its
            // background in edit mode.
            HOME_BACKGROUNDS -> str(R.string.native_ui_set_home_backgrounds) to listOf(
                Item(str(R.string.native_ui_set_home_backgrounds_info), pageText = true),
                Item(str(R.string.native_ui_set_enter_edit_mode), button = 400f, action = { actions.enterHomeEditMode() }),
            )
            // datetime_settings: the clock and time zone are Android's (set automatically).
            DATE_TIME -> {
                val system = actions.system
                str(R.string.native_ui_set_date_time) to listOf(
                    link(R.string.native_ui_set_date_time_settings, key = DATE_TIME_SETTINGS),
                    Item(str(R.string.native_ui_set_time_zone),
                        value = utcOffset(), enabled = false),
                    Item(str(R.string.native_ui_set_daylight_saving), check = true, enabled = false),
                    list(R.string.native_ui_set_date_format, DATE_FORMATS.map(::str), system.dateFormat) {
                        actions.system = actions.system.copy(dateFormat = it); actions.applyClock()
                    },
                    list(R.string.native_ui_set_time_format,
                        listOf(str(R.string.native_ui_set_clock12), str(R.string.native_ui_set_clock24)), system.timeFormat) {
                        actions.system = actions.system.copy(timeFormat = it); actions.applyClock()
                    },
                )
            }
            DATE_TIME_SETTINGS -> str(R.string.native_ui_set_date_time_settings) to listOf(
                Item(str(R.string.native_ui_set_set_automatically), check = true, enabled = false),
                greyed(R.string.native_ui_set_set_manually),
            )
            // language_settings: System Language; Input Languages (keyboards) have no keyboard here.
            LANGUAGE -> str(R.string.native_ui_set_language) to listOf(
                list(R.string.native_ui_set_system_language, SYSTEM_LANGUAGES.map { str(it.second) },
                    SYSTEM_LANGUAGES.indexOfFirst { it.first == actions.system.language }, SYSTEM_LANGUAGE_MIN_WIDTH) { index ->
                    val language = SYSTEM_LANGUAGES[index].first
                    if (language != actions.system.language) push(host, Ref(LANGUAGE_CONFIRM, language.toString()))
                },
            )
            // "The system will close all applications in use to reflect the changes..." (Yes / No).
            LANGUAGE_CONFIRM -> str(R.string.native_ui_set_system_language) to listOf(
                Item(str(R.string.native_ui_set_close_apps_confirm), text = true),
                Item(str(R.string.native_ui_yes), action = {
                    ref.arg.toIntOrNull()?.let { actions.system = actions.system.copy(language = it) }
                    actions.applyLanguage()
                    pop(host)
                }),
                Item(str(R.string.native_ui_no), action = { pop(host) }),
            )
            // accessibility: Larger Text and Bold Text change the shell's text; zoom, colours, captions,
            // the controller mapping (no per-button remap in the core) and the quick menu entry have
            // nothing to act on.
            ACCESSIBILITY -> str(R.string.native_ui_set_accessibility) to listOf(
                greyed(R.string.native_ui_set_zoom, arrow = true, bare = true),
                greyed(R.string.native_ui_set_invert_colors, check = false),
                toggle(R.string.native_ui_set_larger_text, s.largerText) { s.largerText = it; actions.applyText() },
                toggle(R.string.native_ui_set_bold_text, s.boldText) { s.boldText = it; actions.applyText() },
                greyed(R.string.native_ui_set_high_contrast, help = R.string.native_ui_set_high_contrast_help, check = false),
                greyed(R.string.native_ui_set_closed_captions, arrow = true),
                greyed(R.string.native_ui_set_button_assignments, arrow = true),
                greyed(R.string.native_ui_set_quick_menu, help = R.string.native_ui_set_quick_menu_help, check = false),
            )
            // console_info: the handheld rows (PS TV, mobile network and PS Mobile rows left out).
            SYSTEM -> str(R.string.native_ui_set_system) to listOf(
                link(R.string.native_ui_set_system_information, key = SYSTEM_INFO),
                greyed(R.string.native_ui_set_auto_start, help = R.string.native_ui_set_auto_start_help, arrow = true),
                link(R.string.native_ui_set_error_history, key = ERROR_HISTORY),
                link(R.string.native_ui_set_ip_notices, key = IP_NOTICES),
            )
            SYSTEM_INFO -> {
                val none = str(R.string.native_ui_set_value_none)
                str(R.string.native_ui_set_system_information) to listOf(
                    info(R.string.native_ui_set_system_software,
                        actions.systemSoftwareVersion?.let { it + " " + str(R.string.native_ui_set_edition_suffix) } ?: none),
                    info(R.string.native_ui_set_mac_address, s.macAddress),
                    actions.memoryCard?.let { Item(str(R.string.native_ui_set_memory_card), card = it) }
                        ?: info(R.string.native_ui_set_memory_card, none),
                )
            }
            // id_error_history: up to ten entries, newest first.
            ERROR_HISTORY -> str(R.string.native_ui_set_error_history) to actions.errorHistory.take(10)
                .mapIndexed { index, error ->
                    Item(error.title.ifBlank { error.titleId }, value = dateTime(error.epochMillis), detail = error.message,
                        unread = !error.seen, action = { actions.errorSeen(error); push(host, Ref(ERROR_DETAIL, index.toString())) })
                }.ifEmpty { listOf(Item(str(R.string.native_ui_set_no_history), text = true)) }
            // id_error_details.
            ERROR_DETAIL -> {
                val error = actions.errorHistory.getOrNull(ref.arg.toIntOrNull() ?: -1) ?: return emptyPage(host)
                val name = error.title.ifBlank { error.titleId }
                // The errors here have no code and no NAT type.
                name to listOf(
                    // Below a day also how long ago, on a line of its own (real Vita).
                    info(R.string.native_ui_set_date, listOfNotNull(dateTime(error.epochMillis),
                        ShellTransferText.agoText(System.currentTimeMillis(), error.epochMillis, host::string)?.ifEmpty { null }).joinToString("\n")),
                    info(R.string.native_ui_set_application, if (name == error.titleId) name else name + "\n(" + error.titleId + ")"),
                    info(R.string.native_ui_set_system_software, actions.systemSoftwareVersion ?: str(R.string.native_ui_set_value_none)),
                    info(R.string.native_ui_set_message, error.message),
                )
            }
            // id_legal_information shows the notices full screen; here one page per notice.
            IP_NOTICES -> str(R.string.native_ui_set_ip_notices) to actions.notices.mapIndexed { index, (title, _) ->
                Item(title, arrow = true, action = { push(host, Ref(IP_NOTICE, index.toString())) })
            }
            IP_NOTICE -> {
                val notice = actions.notices.getOrNull(ref.arg.toIntOrNull() ?: -1) ?: return emptyPage(host)
                notice.first to notice.second.split("\n\n").filter { it.isNotBlank() }.map { Item(it.trim(), text = true) }
            }
            // reset: memory card format and system restore have no counterpart here.
            FORMAT -> str(R.string.native_ui_set_format) to listOf(
                greyed(R.string.native_ui_set_clear_learning_dictionary),
                greyed(R.string.native_ui_set_format_memory_card),
                link(R.string.native_ui_set_restore_settings, key = RESTORE_SETTINGS),
                greyed(R.string.native_ui_set_restore_system),
            )
            // init_setting (navi ok_cancel): the description, then the confirmation.
            RESTORE_SETTINGS -> str(R.string.native_ui_set_restore_settings) to listOf(
                Item(str(R.string.native_ui_set_restore_settings_info), text = true),
                Item(str(R.string.native_ui_set_restore), action = { push(host, Ref(RESTORE_CONFIRM)) }),
            )
            RESTORE_CONFIRM -> str(R.string.native_ui_set_restore_settings) to listOf(
                Item(str(R.string.native_ui_set_restore_settings_confirm), text = true),
                Item(str(R.string.native_ui_yes), action = {
                    actions.restoreSettings()
                    stack.clear()
                    stack += Ref(ROOT)
                    show(host, ShellTransition.POP)
                }),
                Item(str(R.string.native_ui_no), action = { pop(host) }),
            )
            else -> emptyPage(host)
        }
    }

    private fun emptyPage(host: ShellAppHost) = host.string(R.string.native_ui_settings) to emptyList<Item>()

    private fun themeName(host: ShellAppHost): String {
        val custom = actions.activeCustomTheme
        actions.customThemes.firstOrNull { it.id == custom }?.let { return it.title }
        val name = STANDARD_THEMES.firstOrNull { it.first == actions.settings.waveTheme }?.second
        return host.string(name ?: R.string.native_ui_set_default)
    }

    private fun standbyLabel(host: ShellAppHost, seconds: Int) =
        host.string(R.string.native_ui_set_after_minutes).format(seconds / 60)

    private fun screensaverLabel(host: ShellAppHost, seconds: Int) =
        if (seconds <= 0) host.string(R.string.native_ui_set_off)
        else host.string(R.string.native_ui_set_after_minutes).format(seconds / 60)

    /** In the format chosen in Date & Time. */
    private fun date(epochMillis: Long) = SimpleDateFormat(when (actions.system.dateFormat) {
        1 -> "dd/MM/yyyy"
        2 -> "MM/dd/yyyy"
        else -> "yyyy/MM/dd"
    }, Locale.ROOT).format(Date(epochMillis))

    private fun dateTime(epochMillis: Long) = date(epochMillis) + "  " +
        SimpleDateFormat(if (actions.system.timeFormat == 0) "h:mm:ss a" else "HH:mm:ss", Locale.ROOT).format(Date(epochMillis))

    /** The time zone as a real Vita names it: "UTC+02:00", without daylight saving time. */
    private fun utcOffset(): String {
        val minutes = TimeZone.getDefault().rawOffset / 60000
        return "UTC%s%02d:%02d".format(Locale.ROOT, if (minutes < 0) "-" else "+", abs(minutes) / 60, abs(minutes) % 60)
    }

    private fun header(host: ShellAppHost, text: PafText, title: String): Bitmap {
        val bitmap = Bitmap.createBitmap(960, 64, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        text.line(c, title, 480f, 33.5f, 760f, text.paint(32f, bold = true), Paint.Align.CENTER)
        c.drawTexture(host.texture(SEPARATOR), RectF(0f, 62f, 960f, 64f))
        return bitmap
    }

    /**
     * A row as a real Vita shows it, in the 840 px wide row that starts at x 60: the icon at its own size (80 on the
     * root, the 60 px wrench below it), the label from x 208, the value up to x 807, arrow and check box around 790.
     * A row with a check box has no plate. A label that does not fit is set smaller, then in two lines.
     */
    private fun row(host: ShellAppHost, text: PafText, item: Item, pageIcon: Int, setIn: Boolean = false): ShellRow {
        item.images?.let { return previewRow(it) }
        if (item.button > 0f) return buttonRow(host, text, item)
        if (item.pageText) return pageTextRow(host, text, item.label)
        if (item.onSlide != null) return sliderRow(host, item)
        if (item.text) return textRow(text, item.label)
        val bitmap = Bitmap.createBitmap(840, 80, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        // A disabled PAF widget (libpaf 0x810e203a, as the quick menu draws it): planes and images at
        // colour (1, 1, 1, 0.3), text at 2/3 of that alpha and 0xe6/0x100 brightness. The plate is
        // then drawn here (stretched like the native plate) so that it carries the alpha.
        val alpha = if (item.enabled) 255 else DISABLED_ALPHA
        val plate = item.check == null
        if (plate && !item.enabled) c.drawTexture(host.texture(ROW_PLATE), RectF(0f, 0f, 840f, 80f), alpha)
        val textColor = if (item.enabled) Color.WHITE else DISABLED_TEXT_COLOR
        val iconLeft = if (item.inset) 134f else 70f
        if (item.icon != 0) c.drawTexture(host.texture(item.icon), RectF(iconLeft, 0f, iconLeft + 80f, 80f), alpha)
        else if (pageIcon != 0 && !setIn && !item.bare) c.drawTexture(host.texture(pageIcon), RectF(88f, 10f, 148f, 70f), alpha)
        val marked = item.arrow || item.check != null
        val valueRight = if (marked) 690f else 749f
        val valuePaint = text.paint(20f, bold = true, color = textColor)
        // The value takes the room it needs, up to 420 px or what a short label leaves, so "Free Space ... / Capacity ..."
        // is not cut.
        val valueWidth = item.value?.let {
            val room = valueRight - LABEL_X - 16f - text.paint(28f, bold = true, color = textColor).measureText(item.label)
            minOf(maxOf(420f, room), valuePaint.measureText(it) + 8f)
        } ?: 0f
        val labelX = LABEL_X + if (item.inset) 66f else if (setIn) 32f else 0f
        val labelWidth = when {
            item.inset -> 404f
            item.value != null -> valueRight - valueWidth - 16f - LABEL_X
            // system_settings_main template 6386d9a1, with a "?" and a check box location_settings af37fb60.
            item.help != null && item.check != null -> 399f
            marked || item.help != null -> 470f
            else -> 600f
        }
        val labelRight = label(c, text, item.label, labelWidth, textColor, labelX, if (pageIcon == 0) 41f else 42f)
        val help = if (item.help != null) labelRight + 40f else 0f
        if (help > 0f) c.drawTexture(host.texture(HELP_BUTTON), RectF(help - 32f, 8f, help + 32f, 72f))
        item.value?.let {
            text.line(c, it, valueRight, 46f, valueWidth, valuePaint, Paint.Align.RIGHT)
        }
        // Arrows and check boxes of the first page stand 3.5 px further right than those of the pages below it.
        val markShift = if (pageIcon == 0) 0f else -3.5f
        if (item.arrow) c.drawTexture(host.texture(ARROW), RectF(707f + markShift, 17f, 753f + markShift, 63f), alpha)
        item.check?.let { checked ->
            // Check box texture holds two 64x64 frames (unchecked, checked).
            host.texture(CHECK_BOX)?.let { box ->
                val frame = if (checked) 1 else 0
                c.drawBitmap(box, Rect(0, frame * 64, 64, frame * 64 + 64), RectF(698f + markShift, 8f, 762f + markShift, 72f),
                    Paint(Paint.FILTER_BITMAP_FLAG).apply { this.alpha = alpha })
            }
        }
        val glow = when {
            !item.selectable -> 0
            plate -> ROW_GLOW
            else -> CHECK_GLOW
        }
        // The box itself inside its 64 px picture.
        return ShellRow(bitmap, if (plate && item.enabled) ROW_PLATE else 0, glow, 60f, 840f, 80f, item.selectable, help = help,
            focusRect = if (plate) null else floatArrayOf(707f + markShift, 17f, 46f, 46f), checked = item.check == true)
    }

    /** Draws the label; returns where its text ends. */
    private fun label(c: Canvas, text: PafText, value: String, width: Float, color: Int, x: Float, centre: Float): Float {
        val large = text.paint(28f, bold = true, color = color)
        val rtl = ShellTextDirection.isRtl()
        fun line(paint: TextPaint): Float {
            text.line(c, value, x, centre, width, paint)
            return x + if (rtl) width else paint.measureText(value)
        }
        if (large.measureText(value) <= width) return line(large)
        val small = text.paint(24f, bold = true, color = color)
        if (small.measureText(value) <= width) return line(small)
        val layout = StaticLayout.Builder.obtain(value, 0, value.length, small, width.toInt())
            .setMaxLines(2).setEllipsize(TextUtils.TruncateAt.END).setIncludePad(false)
            .setLineSpacing(28f - (small.descent() - small.ascent()), 1f).build()
        c.save()
        c.translate(x, centre - layout.height * .5f)
        layout.draw(c)
        c.restore()
        return x + if (rtl) width else (0 until layout.lineCount).maxOf(layout::getLineMax)
    }

    /** Lines of [pitch] px; the middle of the first one stands at [centre]. Returns how many there are. */
    private fun lines(c: Canvas, value: String, paint: TextPaint, x: Float, centre: Float, width: Int, pitch: Float): Int {
        val layout = lineLayout(value, paint, width, pitch)
        c.save()
        c.translate(x, centre - layout.getLineBaseline(0) - (paint.descent() + paint.ascent()) * .5f)
        layout.draw(c)
        c.restore()
        return layout.lineCount
    }

    private fun lineLayout(value: String, paint: TextPaint, width: Int, pitch: Float) =
        StaticLayout.Builder.obtain(value, 0, value.length, paint, width).setIncludePad(false)
            .setLineSpacing(pitch - (paint.descent() - paint.ascent()), 1f).build()

    /** An information page of a real Vita: thin text, the label from x 100 and the value from x 490, lines of 40 px. */
    private fun infoRow(text: PafText, item: Item, first: Boolean): ShellRow {
        val paint = text.paint(28f)
        val value = item.value.orEmpty()
        val count = maxOf(lineLayout(item.label, paint, 376, 40f).lineCount, lineLayout(value, paint, 400, 40f).lineCount)
        val top = if (first) 12 else 0
        val height = top + 20 + 40 * count
        val bitmap = Bitmap.createBitmap(840, height, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        lines(c, item.label, paint, 40f, top + 32.5f, 376, 40f)
        lines(c, value, paint, 430f, top + 32.5f, 400, 40f)
        return ShellRow(bitmap, 0, 0, 60f, 840f, height.toFloat(), false)
    }

    /** System Information > Memory Card: capacity and free space between two lines (the console's content manager is not here). */
    private fun cardRow(host: ShellAppHost, text: PafText, item: Item): ShellRow {
        val (free, total) = checkNotNull(item.card)
        val bitmap = Bitmap.createBitmap(840, 110, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        // An engraved line, one pixel after the other.
        val line = Paint()
        for (top in floatArrayOf(9f, 101f)) intArrayOf(0x19FFFFFF, 0x38000000, 0x0DFFFFFF, 0x17FFFFFF).forEachIndexed { index, color ->
            line.color = color
            c.drawRect(39f, top + index, 800f, top + index + 1f, line)
        }
        text.line(c, item.label, 40f, 46f, 376f, text.paint(28f))
        val small = text.paint(20f)
        listOf(R.string.native_ui_set_capacity to total, R.string.native_ui_set_free_space to free).forEachIndexed { index, (label, bytes) ->
            val size = host.formatSize(bytes)
            val width = small.measureText(size)
            text.line(c, host.string(label), 430f, 46f + 30f * index, 278f - width, small)
            text.line(c, size, 717f, 46f + 30f * index, width + 2f, small, Paint.Align.RIGHT)
        }
        return ShellRow(bitmap, 0, 0, 60f, 840f, 110f, false)
    }

    /** An entry of Error History: what failed and why, the time at the right, an orange mark until it was opened. */
    private fun errorRow(host: ShellAppHost, text: PafText, item: Item): ShellRow {
        val bitmap = Bitmap.createBitmap(840, 80, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        if (item.unread) c.drawTexture(host.texture(UNREAD_MARK), RectF(35f, 18f, 79f, 62f))
        val time = text.paint(21f)
        val width = time.measureText(item.value.orEmpty()) + 2f
        text.line(c, item.value.orEmpty(), 747f, 27f, width, time, Paint.Align.RIGHT)
        text.line(c, item.label, 91f, 26f, 640f - width, text.paint(28f, bold = true))
        text.line(c, item.detail.orEmpty(), 91f, 56f, 656f, text.paint(20f))
        return ShellRow(bitmap, ROW_PLATE, ROW_GLOW, 60f, 840f, 80f, item.selectable)
    }

    private fun greetingRow(text: PafText, value: String): ShellRow {
        val bitmap = Bitmap.createBitmap(840, 186, Bitmap.Config.ARGB_8888)
        lines(Canvas(bitmap), value, text.paint(22f), 169f, 65f, 600, 27f)
        return ShellRow(bitmap, 0, 0, 60f, 840f, 186f, false)
    }

    /** A paragraph of the notices: the console sets them over the whole width of a black page. */
    private fun noticeRow(text: PafText, value: String): ShellRow {
        val paint = text.paint(24f)
        val height = lineLayout(value, paint, 900, 31f).lineCount * 31 + 23
        val bitmap = Bitmap.createBitmap(904, height, Bitmap.Config.ARGB_8888)
        lines(Canvas(bitmap), value, paint, 0f, 27f, 900, 31f)
        return ShellRow(bitmap, 0, 0, 30f, 904f, height.toFloat(), false)
    }

    /** Free text over the full width, wrapped (page descriptions, confirmations). */
    private fun textRow(text: PafText, value: String): ShellRow {
        val paint = text.paint(24f, bold = true)
        val layout = StaticLayout.Builder.obtain(value, 0, value.length, paint, 792)
            .setAlignment(Layout.Alignment.ALIGN_NORMAL).build()
        val height = maxOf(80, layout.height + 24)
        val bitmap = Bitmap.createBitmap(840, height, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        c.translate(24f, (height - layout.height) * .5f)
        layout.draw(c)
        return ShellRow(bitmap, 0, 0, 60f, 840f, height.toFloat(), false)
    }

    /** Theme preview: Home and Start screen images, 360x204 each (template 0cf82630). */
    private fun previewRow(images: List<File?>): ShellRow {
        val bitmap = Bitmap.createBitmap(840, 303, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        images.take(2).forEachIndexed { index, file ->
            val left = 45f + index * 390f
            ShellThemes.decode(file ?: return@forEachIndexed, 720)?.let { image ->
                try { c.drawTexture(image, RectF(left, 60f, left + 360f, 264f)) } finally { image.recycle() }
            }
        }
        return ShellRow(bitmap, 0, 0, 60f, 840f, 303f, false)
    }

    /** Brightness: the slidebar in the middle of the page between a small and a large sun (sound_settings). */
    private fun sliderRow(host: ShellAppHost, item: Item): ShellRow {
        val bitmap = Bitmap.createBitmap(840, 336, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        c.drawTexture(host.texture(SUN_SMALL), RectF(82f, 140f, 138f, 196f))
        c.drawTexture(host.texture(SUN_LARGE), RectF(702f, 140f, 758f, 196f))
        return ShellRow(bitmap, SLIDER_KNOB, SLIDER_GLOW, 60f, 840f, 336f, true, item.slider)
    }

    /** A paf button (74319925, 28 px bold) in the middle of the page. */
    private fun buttonRow(host: ShellAppHost, text: PafText, item: Item): ShellRow {
        val paint = text.paint(28f, bold = true, shadow = true)
        val width = maxOf(item.button, paint.measureText(item.label) + 40f).coerceAtMost(800f).roundToInt()
        val bitmap = Bitmap.createBitmap(width + 14, 60, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        c.drawNinePatch(host.texture(BUTTON), RectF(0f, 0f, width + 14f, 60f), 24)
        text.line(c, item.label, 7f + width * .5f, 31f, width - 16f, paint, Paint.Align.CENTER)
        return ShellRow(bitmap, 0, BUTTON_GLOW, 480f - bitmap.width * .5f, bitmap.width.toFloat(), 60f, item.selectable,
            focusRect = floatArrayOf(7f, 7f, width.toFloat(), 46f))
    }

    /** Home Screen Backgrounds (template d7e925ae): what to do, and the picture of Home in edit mode under it. */
    private fun pageTextRow(host: ShellAppHost, text: PafText, value: String): ShellRow {
        val paint = text.paint(28f)
        val layout = StaticLayout.Builder.obtain(value, 0, value.length, paint, 760).setIncludePad(false)
            .setLineSpacing(40f - (paint.descent() - paint.ascent()), 1f).build()
        val top = 30f
        val picture = top + layout.lineCount * 40f + 26f
        val height = (picture + 205f).toInt()
        val bitmap = Bitmap.createBitmap(840, height, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        c.save()
        c.translate(44f, top)
        layout.draw(c)
        c.restore()
        c.drawTexture(host.texture(EDIT_MODE_PICTURE), RectF(181f, picture, 659f, picture + 180f))
        return ShellRow(bitmap, 0, 0, 60f, 840f, height.toFloat(), false)
    }

    /**
     * A tile of the Theme and Start Screen pages (theme_settings template a3deb845): a 226x128 picture in a 240x142 frame,
     * a tick on the chosen one, two lines of 22 px below. Up to three stand 110 px below the title, more in lines of 220.
     */
    private fun tileRow(host: ShellAppHost, text: PafText, item: Item, index: Int, count: Int): ShellRow {
        val tile = checkNotNull(item.tile)
        val top = if (count <= 3) 110f else 12f
        val height = if (count <= 3) 304 else 220
        val bitmap = Bitmap.createBitmap(252, height, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        val inner = RectF(13f, top + 7f, 239f, top + 135f)
        fun centred(id: Int) = host.texture(id)?.let { icon ->
            c.drawTexture(icon, RectF(126f - icon.width * .5f, top + 71f - icon.height * .5f,
                126f + icon.width * .5f, top + 71f + icon.height * .5f))
        }
        val picture = tile.picture?.let { ShellThemes.decode(it, 480) }
        c.save()
        c.clipPath(Path().apply { addRoundRect(inner, 5f, 5f, Path.Direction.CW) })
        if (picture != null) {
            val scale = maxOf(inner.width() / picture.width, inner.height() / picture.height)
            val w = picture.width * scale * .5f
            val h = picture.height * scale * .5f
            c.drawTexture(picture, RectF(126f - w, top + 71f - h, 126f + w, top + 71f + h))
            picture.recycle()
        } else tile.wave?.let { (background, wave) ->
            c.drawColor(background)
            host.texture(WAVE_MASK)?.let { mask ->
                c.drawBitmap(mask, null, inner, Paint(Paint.FILTER_BITMAP_FLAG).apply {
                    colorFilter = PorterDuffColorFilter(wave, PorterDuff.Mode.SRC_IN)
                })
            }
        }
        c.restore()
        if (tile.icon != 0 && picture == null) centred(tile.icon)
        if (item.check == true) centred(TICK)
        c.drawTexture(host.texture(if (tile.filled && picture == null) TILE_FRAME_FILLED else TILE_FRAME),
            RectF(0f, top - 6f, 252f, top + 148f))
        val paint = text.paint(22f)
        val layout = StaticLayout.Builder.obtain(item.label, 0, item.label.length, paint, 238).setIncludePad(false)
            .setMaxLines(2).setEllipsize(TextUtils.TruncateAt.END)
            .setLineSpacing(26f - (paint.descent() - paint.ascent()), 1f).build()
        c.translate(7f, top + 168f - layout.getLineBaseline(0))
        layout.draw(c)
        return ShellRow(bitmap, 0, TILE_GLOW, 96f + 258f * (index % 3), 252f, height.toFloat(), item.selectable,
            sameLine = index % 3 > 0, focusRect = floatArrayOf(7f, top + 1f, 238f, 140f))
    }

    companion object {
        const val TITLE_ID = "NPXS10015"
        private const val ROOT = 0
        private const val SYSTEM_UPDATE = 1
        private const val NOTIFICATIONS = 2
        private const val DOWNLOAD_STATUS = 3
        private const val SOUND_DISPLAY = 4
        private const val BRIGHTNESS = 5
        private const val THEME_BACKGROUND = 8
        private const val THEME = 9
        private const val THEME_DETAIL = 10
        private const val THEME_INFO = 11
        private const val THEME_DELETE = 12
        private const val START_SCREEN = 13
        private const val HOME_BACKGROUNDS = 14
        private const val DATE_TIME = 15
        private const val DATE_TIME_SETTINGS = 16
        private const val LANGUAGE = 19
        private const val LANGUAGE_CONFIRM = 21
        private const val ACCESSIBILITY = 22
        private const val SYSTEM = 23
        private const val SYSTEM_INFO = 24
        private const val ERROR_HISTORY = 25
        private const val ERROR_DETAIL = 26
        private const val IP_NOTICES = 27
        private const val IP_NOTICE = 28
        private const val FORMAT = 29
        private const val RESTORE_SETTINGS = 30
        private const val RESTORE_CONFIRM = 31
        private const val POWER_SAVE = 40
        private const val NETWORK = 41
        private const val WIFI = 42
        private const val INET_TEST = 43
        private const val INET_STATUS = 44
        private const val DEVICES = 45
        private const val CONTROLLERS = 46
        private const val BLUETOOTH = 47
        private const val KEYBOARD = 48
        private const val SECURITY = 49
        private const val SCREEN_LOCK = 50
        private const val PSN = 51
        private const val LOCATION = 52
        /** powersave_settings auto_standby values (seconds). */
        private val STANDBY_VALUES = listOf(60, 180, 300, 600, 1800)

        /** libpaf 0x810e203a disabled widget: alpha 0.3; text alpha 0.3 * 2/3 at 0xe6/0x100 brightness. */
        private const val DISABLED_ALPHA = 77
        /** The back button of a real Vita's Settings: green like the page, dark on Devices and the pages below it. */
        private const val CORNER_GREEN = 0xcc00cd09.toInt()
        private const val CORNER_DARK = 0xff140105.toInt()
        private const val CORNER_BLUE = 0xcc0f49a3.toInt()
        private const val CORNER_GREY = 0xcc292638.toInt()
        private val DARK_CORNER_PAGES = setOf(DEVICES, CONTROLLERS, KEYBOARD)
        /** Pages whose rows carry the wrench (real Vita); the lists of values and information below them do not. */
        private val WRENCH_PAGES = setOf(SOUND_DISPLAY, THEME_BACKGROUND, DATE_TIME, LANGUAGE, ACCESSIBILITY, SYSTEM, FORMAT,
            POWER_SAVE, NETWORK, WIFI, DEVICES, SECURITY, PSN, LOCATION, NOTIFICATIONS,
            DOWNLOAD_STATUS, SYSTEM_UPDATE, DATE_TIME_SETTINGS, SCREEN_LOCK, CONTROLLERS, BLUETOOTH)
        private const val DISABLED_TEXT_COLOR = 0x33E5E5E5
        /** language_settings system_lang min_width. */
        private const val SYSTEM_LANGUAGE_MIN_WIDTH = 542f
        /** sound_settings screensaver list values (seconds), in the firmware order. */
        val SCREENSAVER_VALUES = listOf(300, 900, 1800, 0)
        /** datetime_settings list_date_format values 0..2. */
        private val DATE_FORMATS = listOf(R.string.native_ui_set_date_ymd, R.string.native_ui_set_date_dmy,
            R.string.native_ui_set_date_mdy)

        /** language_settings system_lang items in their firmware order (SceSystemParamLang, name). */
        val SYSTEM_LANGUAGES = listOf(
            14 to R.string.native_ui_lang_da, 4 to R.string.native_ui_lang_de, 18 to R.string.native_ui_lang_en_gb,
            1 to R.string.native_ui_lang_en_us, 3 to R.string.native_ui_lang_es, 2 to R.string.native_ui_lang_fr,
            5 to R.string.native_ui_lang_it, 6 to R.string.native_ui_lang_nl, 15 to R.string.native_ui_lang_no,
            16 to R.string.native_ui_lang_pl, 17 to R.string.native_ui_lang_pt_br, 7 to R.string.native_ui_lang_pt_pt,
            8 to R.string.native_ui_lang_ru, 12 to R.string.native_ui_lang_fi, 13 to R.string.native_ui_lang_sv,
            19 to R.string.native_ui_lang_tr, 0 to R.string.native_ui_lang_ja, 9 to R.string.native_ui_lang_ko,
            11 to R.string.native_ui_lang_zh_s, 10 to R.string.native_ui_lang_zh_t,
        )

        /**
         * Standard wave colour themes: libpaf effect and localized colour name. The effect names are internal and do not
         * tell the colour ("effects_yellow..." is white); the colours are those of the Vita's background list (wave_tiles.h).
         */
        val STANDARD_THEMES = listOf(
            "effects_black" to R.string.native_ui_color_black,
            "effects_0415_A5" to R.string.native_ui_color_blue,
            "effects_0518_dalia" to R.string.native_ui_color_light_blue,
            "effects_green_0512_01" to R.string.native_ui_color_turquoise,
            "effects_limegreen_0513_02" to R.string.native_ui_color_green,
            "effects_color_vari_2g_01" to R.string.native_ui_color_lime,
            "effects_A1" to R.string.native_ui_color_yellow,
            "effects_bluewhite_05" to R.string.native_ui_color_marigold,
            "effects_original_01" to R.string.native_ui_color_orange,
            "effects_0406_ruby" to R.string.native_ui_color_red,
            "effects_0407_purple_01" to R.string.native_ui_color_ruby,
            "effects_casis" to R.string.native_ui_color_peach,
            "effects_purplered" to R.string.native_ui_color_magenta,
            "effects_purple_01" to R.string.native_ui_color_purple,
            "effects_blue_FLAT" to R.string.native_ui_color_violet,
            "effects_color_vari_2g_04" to R.string.native_ui_color_gray,
        )

        const val BACKGROUND = 0xa67cb5df.toInt()
        const val ROW_PLATE = 0x29b91f26
        const val ROW_GLOW = 0xd0a272a1.toInt()
        const val SEPARATOR = 0x69cb3790
        const val ARROW = 0x1845d10d
        const val SUN_SMALL = 0xd51a8f65.toInt()
        const val SUN_LARGE = 0x940317cd.toInt()
        const val SLIDER_KNOB = 0xfd5cbb73.toInt()
        const val SLIDER_GLOW = 0x0defb7f6
        const val BACKGROUND_PSN = 0x316754d2
        const val UNREAD_MARK = 0x0bfc1adc
        const val ICON_LIVEAREA = 0x86645d41.toInt()
        const val ICON_DOWNLOADS = 0x2133ceeb
        const val ICON_FRIENDS = 0xf7988312.toInt()
        const val CHECK_BOX = 0x23f741a2
        const val CHECK_GLOW = 0xad721c77.toInt()
        const val BUTTON = 0x74319925
        const val BUTTON_GLOW = 0x9b7bed4b.toInt()
        // theme_settings_plugin: the frame of a tile (empty, filled), its glow, the tick, the photo folder, Home in edit mode.
        const val TILE_FRAME = 0xa6b4269e.toInt()
        const val TILE_FRAME_FILLED = 0x8e336a76.toInt()
        const val TILE_GLOW = 0xecb8eaa5.toInt()
        const val TICK = 0xdd791eb6.toInt()
        const val ICON_PHOTOS = 0x684716cf
        const val EDIT_MODE_PICTURE = 0x63f2d357
        /** The wave of a background tile (applauncher). */
        const val WAVE_MASK = 0xe3d268a9.toInt()
        /** The wrench of the rows below the root. */
        const val ICON_ITEM = 0x68ecc7c3
        /** The "?" button. */
        const val HELP_BUTTON = 0xd644fb58.toInt()
        const val HELP_GLOW = 0xe4c0127d.toInt()
        /** Labels start at x 208 of the screen, rows at 60. */
        private const val LABEL_X = 148f
        // system_settings_plugin textures: the root icons (resource id = SHA-1 of tex_<name>).
        const val ICON_FLIGHT_MODE = 0xd9984a1c.toInt()
        const val ICON_SYSTEM_UPDATE = 0x203f77b8
        const val ICON_NETWORK = 0x755f4760
        const val ICON_PSN = 0x99bf0163.toInt()
        const val ICON_DEVICES = 0xdbfa479c.toInt()
        const val ICON_NOTIFICATIONS = 0x1b9bdf87
        const val ICON_SOUND = 0xfd6e99ec.toInt()
        const val ICON_THEME = 0xaaa8294e.toInt()
        const val ICON_LOCATION = 0x3aa88f0e
        const val ICON_SECURITY = 0x6d4822bc
        const val ICON_CLOCK = 0xcb2a108c.toInt()
        const val ICON_LANGUAGE = 0x8e2027fc.toInt()
        const val ICON_ACCESSIBILITY = 0xc98d8eea.toInt()
        const val ICON_SYSTEM = 0x7d17ab35
        const val ICON_FORMAT = 0xedeedd53.toInt()
        const val ICON_POWER_SAVE = 0x6e1f4007
        /** The one system_settings_plugin texture no root item uses (its tex_ name is not recovered). */
        const val ICON_EXIT = 0xf7cd75a9.toInt()

        private val ICONS = listOf(ICON_FLIGHT_MODE, ICON_SYSTEM_UPDATE, ICON_NETWORK, ICON_PSN, ICON_DEVICES,
            ICON_NOTIFICATIONS, ICON_SOUND, ICON_THEME, ICON_LOCATION, ICON_SECURITY, ICON_CLOCK, ICON_LANGUAGE,
            ICON_ACCESSIBILITY, ICON_SYSTEM, ICON_FORMAT, ICON_POWER_SAVE, ICON_EXIT)

        val TEXTURES = mapOf(
            BACKGROUND to "images/system_settings_main/a67cb5df.png",
            BACKGROUND_PSN to "images/psn_settings_plugin/316754d2.png",
            SUN_SMALL to "images/sound_settings_plugin/d51a8f65.png",
            SUN_LARGE to "images/sound_settings_plugin/940317cd.png",
            SLIDER_KNOB to "images/paf-common-resource/fd5cbb73.png",
            SLIDER_GLOW to "images/paf-common-resource/0defb7f6.png",
            UNREAD_MARK to "images/console_info_plugin/0bfc1adc.png",
            ROW_PLATE to "images/system_settings_main/29b91f26.png",
            ROW_GLOW to "images/system_settings_main/d0a272a1.png",
            SEPARATOR to "images/system_settings_main/69cb3790.png",
            ARROW to "images/paf-common-resource/1845d10d.png",
            CHECK_BOX to "images/paf-common-resource/23f741a2.png",
            ICON_ITEM to "images/system_settings_main/68ecc7c3.png",
            CHECK_GLOW to "images/paf-common-resource/ad721c77.png",
            BUTTON to "images/paf-common-resource/74319925.png",
            BUTTON_GLOW to "images/paf-common-resource/9b7bed4b.png",
            WAVE_MASK to "images/applauncher_plugin/e3d268a9.png",
            HELP_BUTTON to "images/system_settings_main/d644fb58.png",
            HELP_GLOW to "images/system_settings_main/e4c0127d.png",
        ) + ICONS.associateWith { "images/system_settings_plugin/%08x.png".format(it) } +
            listOf(ICON_LIVEAREA, ICON_DOWNLOADS, ICON_FRIENDS)
                .associateWith { "images/notification_settings_plugin/%08x.png".format(it) } +
            listOf(TILE_FRAME, TILE_FRAME_FILLED, TILE_GLOW, TICK, ICON_PHOTOS, EDIT_MODE_PICTURE)
                .associateWith { "images/theme_settings_plugin/%08x.png".format(it) }
    }
}
