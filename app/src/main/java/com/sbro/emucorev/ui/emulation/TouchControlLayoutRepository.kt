// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import android.content.Context
import org.json.JSONArray
import org.json.JSONObject
import androidx.core.content.edit
import com.sbro.emucorev.core.vita.Emulator

data class TouchControlElement(
    val id: String,
    val x: Float,
    val y: Float,
    val width: Float,
    val height: Float,
    val visible: Boolean = true,
    val analogMode: TouchAnalogMode = TouchAnalogMode.Stick,
    val actionId: String = id,
    val secondaryActionId: String? = null,
    val opacity: Int = CONTROL_OPACITY_MAX
)

internal const val CONTROL_OPACITY_MIN = 10
internal const val CONTROL_OPACITY_MAX = 100
internal const val CONTROL_OPACITY_STEP = 10

internal fun TouchControlElement.normalized(): TouchControlElement {
    val safeWidth = width.takeIf(Float::isFinite)?.coerceIn(0.015f, 0.5f) ?: 0.08f
    val safeHeight = height.takeIf(Float::isFinite)?.coerceIn(0.015f, 0.5f) ?: 0.08f
    return copy(
        x = x.takeIf(Float::isFinite)?.coerceIn(0f, 1f - safeWidth) ?: 0.5f,
        y = y.takeIf(Float::isFinite)?.coerceIn(0f, 1f - safeHeight) ?: 0.5f,
        width = safeWidth, height = safeHeight,
        secondaryActionId = secondaryActionId?.takeIf { it in TouchControlIds.BUTTON_IDS && it != actionId },
        opacity = opacity.coerceIn(CONTROL_OPACITY_MIN, CONTROL_OPACITY_MAX)
    )
}

enum class TouchAnalogMode(val storageValue: String) {
    Stick("stick"),
    TouchArea("touch_area");

    companion object {
        fun fromStorage(value: String?): TouchAnalogMode {
            return entries.firstOrNull { it.storageValue == value } ?: Stick
        }
    }
}

class TouchControlLayoutRepository(
    context: Context,
    private val activeTitleIdProvider: () -> String? = {
        (context as? Emulator)?.currentGameIdOrIntent()
    }
) {
    private val preferences = context.applicationContext.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    fun load(): List<TouchControlElement>? {
        val rawTitleId = activeTitleIdProvider()
        val titleId = rawTitleId?.let(::normalizeTitleId)
        if (rawTitleId != null && titleId == null) return loadGlobal()
        return titleId?.let(::loadForGame) ?: loadGlobal()
    }

    /** The original layout_v1 value remains the global profile for existing installs. */
    fun loadGlobal(): List<TouchControlElement>? {
        val raw = preferences.getString(KEY_LAYOUT, null)
        if (raw == null) {
            preferences.edit { putBoolean(KEY_SHOULDER_VISIBILITY_MIGRATED, true) }
            return null
        }
        val elements = decode(raw) ?: return null
        if (!preferences.getBoolean(KEY_SHOULDER_VISIBILITY_MIGRATED, false)) {
            val migrated = elements.map { element ->
                if (element.id == TouchControlIds.L2 || element.id == TouchControlIds.R2) {
                    element.copy(visible = false)
                } else {
                    element
                }
            }
            saveGlobal(migrated)
            preferences.edit { putBoolean(KEY_SHOULDER_VISIBILITY_MIGRATED, true) }
            return migrated
        }
        return elements
    }

    fun loadForGame(titleId: String): List<TouchControlElement>? {
        val key = gameLayoutKey(titleId) ?: return null
        return preferences.getString(key, null)?.let(::decode)
    }

    fun loadEffective(titleId: String): List<TouchControlElement>? =
        loadForGame(titleId) ?: loadGlobal()

    fun hasGameOverride(titleId: String): Boolean = loadForGame(titleId) != null

    fun save(elements: List<TouchControlElement>) {
        val rawTitleId = activeTitleIdProvider()
        val titleId = rawTitleId?.let(::normalizeTitleId)
        if (rawTitleId != null) {
            if (titleId != null) saveForGame(titleId, elements)
        } else {
            saveGlobal(elements)
        }
    }

    fun saveGlobal(elements: List<TouchControlElement>) {
        preferences.edit {
            putString(KEY_LAYOUT, encode(elements))
            putBoolean(KEY_SHOULDER_VISIBILITY_MIGRATED, true)
        }
    }

    fun saveForGame(titleId: String, elements: List<TouchControlElement>) {
        val key = gameLayoutKey(titleId) ?: return
        preferences.edit { putString(key, encode(elements)) }
    }

    fun clearForGame(titleId: String) {
        val key = gameLayoutKey(titleId) ?: return
        preferences.edit { remove(key) }
    }

    fun reset() {
        val rawTitleId = activeTitleIdProvider()
        val titleId = rawTitleId?.let(::normalizeTitleId)
        if (rawTitleId != null) {
            if (titleId != null) clearForGame(titleId)
        } else {
            resetGlobal()
        }
    }

    fun resetGlobal() {
        preferences.edit { remove(KEY_LAYOUT) }
    }

    /** "My layouts": named layouts the editor can save and apply in one tap. */
    fun savedLayouts(): List<SavedTouchLayout> = runCatching {
        val array = JSONArray(preferences.getString(KEY_SAVED_LAYOUTS, null) ?: return emptyList())
        buildList {
            for (index in 0 until array.length()) {
                val item = array.optJSONObject(index) ?: continue
                val layout = item.optJSONArray("layout")?.toString()?.let(::decode)?.takeIf { it.isNotEmpty() } ?: continue
                val id = item.optString("id").takeIf { it.isNotBlank() } ?: continue
                add(SavedTouchLayout(id, item.optString("name").take(MAX_LAYOUT_NAME), layout))
            }
        }.take(MAX_SAVED_LAYOUTS)
    }.getOrDefault(emptyList())

    /** Returns false when [MAX_SAVED_LAYOUTS] are already kept. */
    fun saveNamedLayout(name: String, elements: List<TouchControlElement>): Boolean {
        val current = savedLayouts()
        if (current.size >= MAX_SAVED_LAYOUTS) return false
        val entry = SavedTouchLayout(java.util.UUID.randomUUID().toString(), name.take(MAX_LAYOUT_NAME), elements)
        writeSavedLayouts(current + entry)
        return true
    }

    fun deleteNamedLayout(id: String) {
        writeSavedLayouts(savedLayouts().filterNot { it.id == id })
    }

    private fun writeSavedLayouts(layouts: List<SavedTouchLayout>) {
        val array = JSONArray()
        layouts.take(MAX_SAVED_LAYOUTS).forEach { layout ->
            array.put(
                JSONObject()
                    .put("id", layout.id)
                    .put("name", layout.name)
                    .put("layout", JSONArray(encode(layout.elements)))
            )
        }
        preferences.edit { putString(KEY_SAVED_LAYOUTS, array.toString()) }
    }

    /** One layout as a shareable file, like EmuCoreX's layout export. */
    fun encodeLayoutDocument(name: String, elements: List<TouchControlElement>): String =
        JSONObject()
            .put("format", LAYOUT_DOCUMENT_FORMAT)
            .put("name", name.take(MAX_LAYOUT_NAME))
            .put("layout", JSONArray(encode(elements)))
            .toString(2)

    /** A layout file's name and elements, or null when the text is not an EmuCoreV touch layout. */
    fun decodeLayoutDocument(text: String): SavedTouchLayout? = runCatching {
        val root = JSONObject(text)
        if (root.optString("format") != LAYOUT_DOCUMENT_FORMAT) return null
        val elements = root.optJSONArray("layout")?.toString()?.let(::decode)?.takeIf { it.isNotEmpty() } ?: return null
        SavedTouchLayout(java.util.UUID.randomUUID().toString(), root.optString("name").trim().take(MAX_LAYOUT_NAME), elements)
    }.getOrNull()

    /** Every stored layout (global, per game, saved ones) for the settings backups. */
    fun exportJson(): JSONObject {
        val json = JSONObject()
        preferences.all.forEach { (key, value) ->
            when {
                key == KEY_LAYOUT || key.startsWith(KEY_GAME_LAYOUT_PREFIX) || key == KEY_SAVED_LAYOUTS ->
                    (value as? String)?.let { json.put(key, it) }
                key == KEY_SHOULDER_VISIBILITY_MIGRATED -> (value as? Boolean)?.let { json.put(key, it) }
            }
        }
        return json
    }

    /** Replaces the stored layouts with a backup's; entries that do not decode are dropped. */
    fun importJson(json: JSONObject) {
        preferences.edit {
            preferences.all.keys.filter {
                it == KEY_LAYOUT || it.startsWith(KEY_GAME_LAYOUT_PREFIX) || it == KEY_SAVED_LAYOUTS
            }.forEach(::remove)
            json.keys().forEach { key ->
                when {
                    key == KEY_LAYOUT || (key.startsWith(KEY_GAME_LAYOUT_PREFIX) &&
                        normalizeTitleId(key.removePrefix(KEY_GAME_LAYOUT_PREFIX)) != null) -> {
                        val raw = json.optString(key)
                        if (decode(raw) != null) putString(key, raw)
                    }
                    key == KEY_SAVED_LAYOUTS -> {
                        val raw = json.optString(key)
                        if (runCatching { JSONArray(raw) }.isSuccess) putString(key, raw)
                    }
                    key == KEY_SHOULDER_VISIBILITY_MIGRATED -> putBoolean(key, json.optBoolean(key, true))
                }
            }
        }
    }

    private fun encode(elements: List<TouchControlElement>): String {
        val array = JSONArray()
        elements.distinctBy { it.id }.map { it.normalized() }.forEach { element ->
            array.put(
                JSONObject()
                    .put("id", element.id)
                    .put("x", element.x)
                    .put("y", element.y)
                    .put("width", element.width)
                    .put("height", element.height)
                    .put("visible", element.visible)
                    .put("analogMode", element.analogMode.storageValue)
                    .put("actionId", element.actionId)
                    .put("secondaryActionId", element.secondaryActionId)
                    .put("opacity", element.opacity)
            )
        }
        return array.toString()
    }

    private fun decode(raw: String): List<TouchControlElement>? = runCatching {
        val array = JSONArray(raw)
        buildList {
            for (index in 0 until array.length()) {
                val element = runCatching {
                    val item = array.getJSONObject(index)
                    TouchControlElement(
                        id = item.getString("id"),
                        x = item.getDouble("x").toFloat(),
                        y = item.getDouble("y").toFloat(),
                        width = item.getDouble("width").toFloat(),
                        height = item.getDouble("height").toFloat(),
                        visible = item.optBoolean("visible", true),
                        actionId = item.optString("actionId", item.getString("id")),
                        secondaryActionId = item.optString("secondaryActionId").takeIf { it.isNotBlank() },
                        analogMode = TouchAnalogMode.fromStorage(
                            if (item.has("analogMode")) item.optString("analogMode") else null
                        ),
                        opacity = item.optInt("opacity", CONTROL_OPACITY_MAX)
                    ).coerceToCanvas()
                }.getOrNull()
                if (element != null) add(element)
            }
        }
    }.getOrNull()

    private fun gameLayoutKey(titleId: String): String? =
        normalizeTitleId(titleId)?.let { "$KEY_GAME_LAYOUT_PREFIX$it" }

    private fun normalizeTitleId(titleId: String): String? = titleId.trim().uppercase()
        .takeIf { it.length in 1..32 && it.all { char -> char in 'A'..'Z' || char in '0'..'9' } }

    private fun TouchControlElement.coerceToCanvas(): TouchControlElement = normalized()

    private companion object {
        const val PREFS_NAME = "touch_control_layout"
        const val KEY_LAYOUT = "layout_v1"
        const val KEY_GAME_LAYOUT_PREFIX = "layout_v1_game_"
        const val KEY_SHOULDER_VISIBILITY_MIGRATED = "shoulder_visibility_migrated_v1"
        const val KEY_SAVED_LAYOUTS = "saved_layouts_v1"
        const val MAX_LAYOUT_NAME = 40
        const val LAYOUT_DOCUMENT_FORMAT = "emucorev-touch-layout-v1"
    }
}

/** A named touch layout from the editor's "My layouts". */
data class SavedTouchLayout(val id: String, val name: String, val elements: List<TouchControlElement>)

/** How many named layouts the editor keeps. */
internal const val MAX_SAVED_LAYOUTS = 10

object TouchControlIds {
    const val L2 = "l2"
    const val L1 = "l1"
    const val R2 = "r2"
    const val R1 = "r1"
    const val DPAD_UP = "dpad_up"
    const val DPAD_DOWN = "dpad_down"
    const val DPAD_LEFT = "dpad_left"
    const val DPAD_RIGHT = "dpad_right"
    const val LEFT_STICK = "left_stick"
    const val RIGHT_STICK = "right_stick"
    const val TRIANGLE = "triangle"
    const val CROSS = "cross"
    const val SQUARE = "square"
    const val CIRCLE = "circle"
    const val SELECT = "select"
    const val START = "start"
    const val TOUCH = "touch"

    val BUTTON_IDS = setOf(L2, L1, R2, R1, DPAD_UP, DPAD_DOWN, DPAD_LEFT, DPAD_RIGHT,
        TRIANGLE, CROSS, SQUARE, CIRCLE, SELECT, START)
}
