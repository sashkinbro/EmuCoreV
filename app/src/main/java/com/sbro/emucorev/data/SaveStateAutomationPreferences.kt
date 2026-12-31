// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import android.content.Context
import java.io.Closeable
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONObject

data class SaveStateAutomationSettings(
    val autoSaveOnExit: Boolean = false,
    val autoLoadOnStart: Boolean = false
)

/** Frontend options are independent for every title, including homebrew. */
class SaveStateAutomationPreferences(context: Context, titleId: String) : Closeable {
    private val title = titleId.trim()
    private val prefix = "game:${title.length}:$title:"
    private val prefs = store(context)
    val current: SaveStateAutomationSettings get() = if (title.isEmpty()) SaveStateAutomationSettings() else
        SaveStateAutomationSettings(prefs.all[prefix + "save"] == true, prefs.all[prefix + "load"] == true)
    private val mutableSettings = MutableStateFlow(current)
    val settings = mutableSettings.asStateFlow()
    private val listener = android.content.SharedPreferences.OnSharedPreferenceChangeListener { _, key ->
        if (key == null || key.startsWith(prefix)) mutableSettings.value = current
    }

    init { prefs.registerOnSharedPreferenceChangeListener(listener); mutableSettings.value = current }

    fun setAutoSaveOnExit(enabled: Boolean) { if (title.isNotEmpty()) prefs.edit().putBoolean(prefix + "save", enabled).apply() }
    fun setAutoLoadOnStart(enabled: Boolean) { if (title.isNotEmpty()) prefs.edit().putBoolean(prefix + "load", enabled).apply() }
    fun reset() { prefs.edit().remove(prefix + "save").remove(prefix + "load").apply() }
    override fun close() { prefs.unregisterOnSharedPreferenceChangeListener(listener) }

    companion object {
        private val STORED_KEY = Regex("game:[0-9]{1,4}:.{1,200}:(save|load)")

        private fun store(context: Context) = context.applicationContext.getSharedPreferences("save_state_automation", Context.MODE_PRIVATE)

        /** The options of every title. */
        fun exportJson(context: Context): JSONObject = JSONObject().apply {
            store(context).all.forEach { (key, value) -> if (value is Boolean && STORED_KEY.matches(key)) put(key, value) }
        }

        fun importJson(context: Context, json: JSONObject) {
            val editor = store(context).edit().clear()
            json.keys().forEach { key ->
                val value = json.opt(key)
                if (value is Boolean && STORED_KEY.matches(key)) editor.putBoolean(key, value)
            }
            editor.apply()
        }
    }
}
