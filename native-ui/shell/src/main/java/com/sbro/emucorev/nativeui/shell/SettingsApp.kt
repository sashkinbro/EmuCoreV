package com.sbro.emucorev.nativeui.shell

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.RectF
import android.text.Layout
import android.text.StaticLayout
import java.io.File
import java.text.DateFormat
import java.util.Date
import java.util.TimeZone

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
data class ShellError(val epochMillis: Long, val titleId: String, val title: String, val message: String)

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
    /** Larger Text / Bold Text changed: the shell's text is drawn again. */
    fun applyText()
    /** Version of the installed system software (firmware PUP), null when unknown. */
    val systemSoftwareVersion: String?
    /** Free and total bytes of the emulated memory card, null when unknown. */
    val memoryCard: Pair<Long, Long>?
    val errorHistory: List<ShellError>
    /** Intellectual Property Notices: (title, text) of every notice this application carries. */
    val notices: List<Pair<String, String>>
    /** True when a system software update file can be installed (the host's firmware installer). */
    val systemUpdateAvailable: Boolean
    fun systemUpdate()
    /** Format > Restore Settings. */
    fun restoreSettings()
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
        val action: (() -> Unit)? = null,
    ) {
        val selectable get() = enabled && (action != null || onSlide != null) && !text && images == null
    }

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
            row <= POPUP_ROW_BASE -> popupChoices.getOrNull(POPUP_ROW_BASE - row)?.invoke()
            row <= SLIDER_ROW_BASE -> shown.firstOrNull { it.onSlide != null }?.onSlide?.invoke((SLIDER_ROW_BASE - row) / 1000f)
            else -> {
                lastRow = row
                shown.getOrNull(row)?.takeIf { it.selectable }?.action?.invoke()
            }
        }
    }

    override fun onBack(host: ShellAppHost, key: Int) {
        if (stack.size <= 1) { stack.clear(); host.close(); return }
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
        val rows = items.map { row(host, text, it) }
        return ShellPage(TITLE_ID, ref.key, BACKGROUND, header(host, text, title),
            floatArrayOf(0f, 32f, 960f, 64f), floatArrayOf(0f, 96f, 960f, 448f), rows,
            options = pageOptions.isNotEmpty())
    }

    private fun build(host: ShellAppHost, ref: Ref): Pair<String, List<Item>> {
        val s = actions.settings
        fun str(id: Int) = host.string(id)
        fun link(label: Int, icon: Int = 0, value: String? = null, key: Int) =
            Item(str(label), icon, value, arrow = true, action = { push(host, Ref(key)) })
        fun greyed(label: Int, icon: Int = 0) = Item(str(label), icon, enabled = false)
        fun toggle(label: Int, checked: Boolean, set: (Boolean) -> Unit) =
            Item(str(label), check = checked, action = { set(!checked); replace(host) })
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
                    action = { s.flightMode = !s.flightMode; replace(host) }),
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
                link(R.string.native_ui_set_wifi_settings, key = WIFI),
                link(R.string.native_ui_set_inet_test, key = INET_TEST),
                link(R.string.native_ui_set_inet_status, key = INET_STATUS),
            )
            WIFI -> str(R.string.native_ui_set_wifi_settings) to listOf(
                toggle(R.string.native_ui_set_wifi, s.wifiOn) { s.wifiOn = it },
                toggle(R.string.native_ui_set_save_ap_auto, s.saveApAutomatically) { s.saveApAutomatically = it },
            )
            INET_TEST -> str(R.string.native_ui_set_inet_test) to
                listOf(Item(str(R.string.native_ui_set_value_none), text = true))
            INET_STATUS -> str(R.string.native_ui_set_inet_status) to
                listOf(Item(str(R.string.native_ui_set_value_none), text = true))
            // peripherals_settings: wireless controllers, Bluetooth devices, external keyboard.
            DEVICES -> str(R.string.native_ui_set_devices) to listOf(
                link(R.string.native_ui_set_wireless_controllers, key = CONTROLLERS),
                link(R.string.native_ui_set_bt_devices, key = BLUETOOTH),
                link(R.string.native_ui_set_external_keyboard, key = KEYBOARD),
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
            // security_settings: Screen Lock (passcode); the passcode itself is not kept here.
            SECURITY -> str(R.string.native_ui_set_security) to listOf(
                link(R.string.native_ui_set_screen_lock, key = SCREEN_LOCK),
            )
            SCREEN_LOCK -> str(R.string.native_ui_set_screen_lock) to listOf(
                toggle(R.string.native_ui_set_require_passcode, s.requirePasscode) { s.requirePasscode = it },
                Item(str(R.string.native_ui_set_change_passcode)),
            )
            // psn_settings: the sign-up entry (no account services here).
            PSN -> str(R.string.native_ui_set_psn) to listOf(Item(str(R.string.native_ui_set_signup)))
            // location_settings: the list of applications that use location data, empty here.
            LOCATION -> str(R.string.native_ui_set_location_data) to
                listOf(Item(str(R.string.native_ui_set_value_none), text = true))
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
                greyed(R.string.native_ui_set_livearea_status),
                link(R.string.native_ui_set_download_status, key = DOWNLOAD_STATUS),
                greyed(R.string.native_ui_set_friends_online),
                greyed(R.string.native_ui_set_friend_requests),
            )
            // notification_settings_status.
            DOWNLOAD_STATUS -> str(R.string.native_ui_set_download_status) to listOf(
                toggle(R.string.native_ui_set_show_on_screen, s.downloadShow) {
                    s.downloadShow = it; actions.applyNotifications()
                },
                greyed(R.string.native_ui_set_light_ps_button),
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
                greyed(R.string.native_ui_set_avls),
                greyed(R.string.native_ui_set_mute_automatically),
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
                link(R.string.native_ui_set_theme, key = THEME),
                link(R.string.native_ui_set_start_screen, key = START_SCREEN),
                link(R.string.native_ui_set_home_backgrounds, key = HOME_BACKGROUNDS),
            )
            THEME -> str(R.string.native_ui_set_theme) to buildList {
                val custom = actions.activeCustomTheme
                fun wave(name: String) = { actions.selectWaveTheme(name); replace(host) }
                add(Item(str(R.string.native_ui_set_default),
                    check = custom == null && s.waveTheme == ShellSettings.DEFAULT_THEME,
                    action = wave(ShellSettings.DEFAULT_THEME)))
                STANDARD_THEMES.forEach { (effect, name) ->
                    add(Item(str(name), check = custom == null && s.waveTheme == effect, action = wave(effect)))
                }
                actions.customThemes.forEach { theme ->
                    add(Item(theme.title, check = theme.id == custom, action = { push(host, Ref(THEME_DETAIL, theme.id)) }))
                }
                add(Item(str(R.string.native_ui_set_install_theme), arrow = true, action = { actions.installTheme() }))
            }
            // setting_list_custom_theme_detail, template 0cf82630: the Home and Start screen previews
            // (360 wide each) and the paf "Select" button; Information and Delete in the options
            // (theme_settings corner_button template 2ef44d83, paf common style d7220c5c).
            THEME_DETAIL -> {
                val theme = actions.customThemes.firstOrNull { it.id == ref.arg } ?: return emptyPage(host)
                theme.title to listOf(
                    Item("", images = listOf(theme.homePreview ?: theme.homeBackgrounds.firstOrNull(),
                        theme.startPreview ?: theme.startScreen)),
                    Item(str(R.string.native_ui_set_select), action = { actions.selectCustomTheme(theme.id); pop(host) }),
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
                    Item(str(R.string.native_ui_info_name), value = theme.title, enabled = false),
                    Item(str(R.string.native_ui_set_provider), value = theme.provider ?: none, enabled = false),
                    Item(str(R.string.native_ui_info_updated), value = DateFormat.getDateInstance(DateFormat.MEDIUM)
                        .format(Date(theme.dir.lastModified())), enabled = false),
                    Item(str(R.string.native_ui_info_size), value = host.formatSize(theme.dir.walkTopDown()
                        .filter(File::isFile).sumOf(File::length)), enabled = false),
                    Item(str(R.string.native_ui_info_version), value = theme.version ?: none, enabled = false),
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
                Item(str(R.string.native_ui_set_default), check = !actions.hasStartPhoto,
                    action = { actions.clearStartPhoto(); replace(host) }),
                Item(str(R.string.native_ui_set_choose_image), check = actions.hasStartPhoto,
                    action = { actions.pickStartPhoto() }),
            )
            // Template d7e925ae: the text and the "Enter Edit Mode" button; each Home page chooses its
            // background in edit mode.
            HOME_BACKGROUNDS -> str(R.string.native_ui_set_home_backgrounds) to listOf(
                Item(str(R.string.native_ui_set_home_backgrounds_info), text = true),
                Item(str(R.string.native_ui_set_enter_edit_mode), action = { actions.enterHomeEditMode() }),
            )
            // datetime_settings: the clock and time zone are Android's (set automatically).
            DATE_TIME -> {
                val system = actions.system
                str(R.string.native_ui_set_date_time) to listOf(
                    link(R.string.native_ui_set_date_time_settings, key = DATE_TIME_SETTINGS),
                    Item(str(R.string.native_ui_set_time_zone),
                        value = TimeZone.getDefault().getDisplayName(false, TimeZone.LONG), enabled = false),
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
                greyed(R.string.native_ui_set_zoom),
                greyed(R.string.native_ui_set_invert_colors),
                toggle(R.string.native_ui_set_larger_text, s.largerText) { s.largerText = it; actions.applyText() },
                toggle(R.string.native_ui_set_bold_text, s.boldText) { s.boldText = it; actions.applyText() },
                greyed(R.string.native_ui_set_high_contrast),
                greyed(R.string.native_ui_set_closed_captions),
                greyed(R.string.native_ui_set_button_assignments),
                greyed(R.string.native_ui_set_quick_menu),
            )
            // console_info: the handheld rows (PS TV, mobile network and PS Mobile rows left out).
            SYSTEM -> str(R.string.native_ui_set_system) to listOf(
                link(R.string.native_ui_set_system_information, key = SYSTEM_INFO),
                greyed(R.string.native_ui_set_auto_start),
                link(R.string.native_ui_set_error_history, key = ERROR_HISTORY),
                link(R.string.native_ui_set_ip_notices, key = IP_NOTICES),
            )
            SYSTEM_INFO -> {
                val none = str(R.string.native_ui_set_value_none)
                str(R.string.native_ui_set_system_information) to listOf(
                    // Information rows: plain plate and white text, not selectable (they are not disabled).
                    Item(str(R.string.native_ui_set_system_software),
                        value = actions.systemSoftwareVersion?.let { it + " " + str(R.string.native_ui_set_edition_suffix) } ?: none),
                    Item(str(R.string.native_ui_set_mac_address), value = s.macAddress),
                    Item(str(R.string.native_ui_set_memory_card), value = actions.memoryCard?.let { (free, total) ->
                        str(R.string.native_ui_set_free_space) + " " + host.formatSize(free) + " / " +
                            str(R.string.native_ui_set_capacity) + " " + host.formatSize(total)
                    } ?: none),
                )
            }
            // id_error_history: up to ten entries, newest first.
            ERROR_HISTORY -> str(R.string.native_ui_set_error_history) to actions.errorHistory.take(10)
                .mapIndexed { index, error ->
                    Item(error.title.ifBlank { error.titleId }, value = dateTime(error.epochMillis), arrow = true,
                        action = { push(host, Ref(ERROR_DETAIL, index.toString())) })
                }.ifEmpty { listOf(Item(str(R.string.native_ui_set_no_history), text = true)) }
            // id_error_details.
            ERROR_DETAIL -> {
                val error = actions.errorHistory.getOrNull(ref.arg.toIntOrNull() ?: -1) ?: return emptyPage(host)
                val none = str(R.string.native_ui_set_value_none)
                none to listOf(
                    Item(str(R.string.native_ui_set_date), value = dateTime(error.epochMillis)),
                    Item(str(R.string.native_ui_set_error_code), value = none),
                    Item(str(R.string.native_ui_set_application), value = error.title.ifBlank { error.titleId }),
                    Item(str(R.string.native_ui_set_nat_type), value = none),
                    Item(str(R.string.native_ui_set_system_software), value = actions.systemSoftwareVersion ?: none),
                    Item(str(R.string.native_ui_set_message)),
                    Item(error.message, text = true),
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

    private fun standbyLabel(host: ShellAppHost, seconds: Int) =
        host.string(R.string.native_ui_set_after_minutes).format(seconds / 60)

    private fun screensaverLabel(host: ShellAppHost, seconds: Int) =
        if (seconds <= 0) host.string(R.string.native_ui_set_off)
        else host.string(R.string.native_ui_set_after_minutes).format(seconds / 60)

    private fun dateTime(epochMillis: Long) =
        DateFormat.getDateTimeInstance(DateFormat.SHORT, DateFormat.SHORT).format(Date(epochMillis))

    private fun header(host: ShellAppHost, text: PafText, title: String): Bitmap {
        val bitmap = Bitmap.createBitmap(960, 64, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        text.line(c, title, 480f, 32f, 760f, text.paint(32f, bold = true), Paint.Align.CENTER)
        c.drawTexture(host.texture(SEPARATOR), RectF(0f, 62f, 960f, 64f))
        return bitmap
    }

    private fun row(host: ShellAppHost, text: PafText, item: Item): ShellRow {
        item.images?.let { return previewRow(it) }
        if (item.onSlide != null) return ShellRow(null, 0, ROW_GLOW, 60f, 840f, 80f, true, item.slider)
        if (item.text) return textRow(text, item.label)
        val bitmap = Bitmap.createBitmap(840, 80, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        // A disabled PAF widget (libpaf 0x810e203a, as the quick menu draws it): planes and images at
        // colour (1, 1, 1, 0.3), text at 2/3 of that alpha and 0xe6/0x100 brightness. The plate is
        // then drawn here (stretched like the native plate) so that it carries the alpha.
        val alpha = if (item.enabled) 255 else DISABLED_ALPHA
        if (!item.enabled) c.drawTexture(host.texture(ROW_PLATE), RectF(0f, 0f, 840f, 80f), alpha)
        val textColor = if (item.enabled) Color.WHITE else DISABLED_TEXT_COLOR
        var labelX = 24f
        if (item.icon != 0) {
            c.drawTexture(host.texture(item.icon), RectF(20f, 10f, 80f, 70f), alpha)
            labelX = 96f
        }
        val trailing = if (item.arrow || item.check != null) 70f else 24f
        val valuePaint = text.paint(20f, bold = true, color = textColor)
        // The value takes the room it needs (up to 520 px); the label keeps the rest, so "Free Space ... / Capacity ..." is not cut.
        val valueWidth = item.value?.let { minOf(520f, valuePaint.measureText(it) + 8f) } ?: 0f
        val label = text.paint(28f, bold = true, color = textColor)
        text.line(c, item.label, labelX, 40f, 840f - labelX - trailing - valueWidth - 16f, label)
        item.value?.let {
            text.line(c, it, 840f - trailing, 40f, valueWidth, valuePaint, Paint.Align.RIGHT)
        }
        if (item.arrow) c.drawTexture(host.texture(ARROW), RectF(774f, 17f, 820f, 63f), alpha)
        item.check?.let { checked ->
            // Check box texture holds two 64x64 frames (unchecked, checked).
            host.texture(CHECK_BOX)?.let { box ->
                val frame = if (checked) 1 else 0
                c.drawBitmap(box, Rect(0, frame * 64, 64, frame * 64 + 64), RectF(774f, 17f, 820f, 63f),
                    Paint(Paint.FILTER_BITMAP_FLAG).apply { this.alpha = alpha })
            }
        }
        return ShellRow(bitmap, if (item.enabled) ROW_PLATE else 0, if (item.selectable) ROW_GLOW else 0, 60f, 840f, 80f,
            item.selectable)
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

    /** Theme preview: Home and Start screen images, 360x204 each (template 0cf82630; spacing PROVISIONAL). */
    private fun previewRow(images: List<File?>): ShellRow {
        val bitmap = Bitmap.createBitmap(840, 224, Bitmap.Config.ARGB_8888)
        val c = Canvas(bitmap)
        images.take(2).forEachIndexed { index, file ->
            val left = 50f + index * 380f
            ShellThemes.decode(file ?: return@forEachIndexed, 720)?.let { image ->
                try { c.drawTexture(image, RectF(left, 10f, left + 360f, 214f)) } finally { image.recycle() }
            }
        }
        return ShellRow(bitmap, 0, 0, 60f, 840f, 224f, false)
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

        /** Standard wave colour themes: libpaf effect and localized colour name. */
        val STANDARD_THEMES = listOf(
            "effects_black" to R.string.native_ui_color_black,
            "effects_blueTB_0513_01" to R.string.native_ui_color_blue,
            "effects_bluewhite_05" to R.string.native_ui_color_light_blue,
            "effects_turquoise_0513_01" to R.string.native_ui_color_turquoise,
            "effects_green_0512_01" to R.string.native_ui_color_green,
            "effects_limegreen_0513_02" to R.string.native_ui_color_lime,
            "effects_yellow_0512_01" to R.string.native_ui_color_yellow,
            "effects_marrygold" to R.string.native_ui_color_marigold,
            "effects_0408_01_orange" to R.string.native_ui_color_orange,
            "effects_redTB_0513_01" to R.string.native_ui_color_red,
            "effects_0406_ruby" to R.string.native_ui_color_ruby,
            "effects_peach_0512_001" to R.string.native_ui_color_peach,
            "effects_purplered" to R.string.native_ui_color_magenta,
            "effects_purple_01" to R.string.native_ui_color_purple,
            "effects_0407_purple_01" to R.string.native_ui_color_violet,
            "effects_0518_gray_FLAT" to R.string.native_ui_color_gray,
        )

        const val BACKGROUND = 0xa67cb5df.toInt()
        const val ROW_PLATE = 0x29b91f26
        const val ROW_GLOW = 0xd0a272a1.toInt()
        const val SEPARATOR = 0x69cb3790
        const val ARROW = 0x1845d10d
        const val CHECK_BOX = 0x23f741a2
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
            ROW_PLATE to "images/system_settings_main/29b91f26.png",
            ROW_GLOW to "images/system_settings_main/d0a272a1.png",
            SEPARATOR to "images/system_settings_main/69cb3790.png",
            ARROW to "images/paf-common-resource/1845d10d.png",
            CHECK_BOX to "images/paf-common-resource/23f741a2.png",
        ) + ICONS.associateWith { "images/system_settings_plugin/%08x.png".format(it) }
    }
}
