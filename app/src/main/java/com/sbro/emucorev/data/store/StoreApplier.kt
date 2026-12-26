// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data.store

import android.content.Context
import android.graphics.Color
import android.net.Uri
import com.sbro.emucorev.data.AppFont
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.ControlPreferences
import com.sbro.emucorev.data.CustomizationFileStore
import com.sbro.emucorev.data.CustomizationPreferences
import com.sbro.emucorev.data.GameMenuMotions
import com.sbro.emucorev.data.TouchControlPressEffect
import com.sbro.emucorev.data.TrophySoundRepository
import com.sbro.emucorev.data.theme.ThemePackageRepository
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.withContext
import java.io.File

enum class StoreApplyResult { APPLIED, NEEDS_PRO, NOT_INSTALLED, UNSUPPORTED, FAILED }

/** An installed Store controls skin, resolved to files. Rendering is up to the touch-overlay UI. */
data class ControlSkin(
    val dir: File,
    /** control id -> image. */
    val images: Map<String, File>,
    /** control id -> image shown while pressed (from the "<id>_pressed" entries). */
    val pressed: Map<String, File>,
    /** ARGB tint, or null for none. */
    val tint: Int?,
    /** 0..1. */
    val opacity: Float,
    /** Null = keep the user's press-effect preference. */
    val pressEffect: TouchControlPressEffect?
)

object StoreControlSkins {
    /** Loads the skin of installed controls package [packId]; null if missing, layout-only or unreadable. */
    fun load(context: Context, packId: String?): ControlSkin? {
        if (packId.isNullOrBlank() || !StoreInstalls.ID_PATTERN.matches(packId)) return null
        val dir = File(StoreInstalls.kindDirectory(context, StoreKind.CONTROLS), packId)
        return runCatching {
            val manifest = StoreInstalls.JSON.decodeFromString<ControlsManifest>(
                File(dir, StoreInstalls.CONTROLS_JSON).readText()
            )
            val skin = manifest.skin?.takeIf { it.images.isNotEmpty() } ?: return null
            val images = LinkedHashMap<String, File>()
            val pressed = LinkedHashMap<String, File>()
            skin.images.forEach { (controlId, name) ->
                val file = File(dir, name).takeIf { it.isFile && it.parentFile == dir } ?: return@forEach
                if (controlId.endsWith(PRESSED_SUFFIX)) {
                    pressed[controlId.removeSuffix(PRESSED_SUFFIX)] = file
                } else {
                    images[controlId] = file
                }
            }
            if (images.isEmpty()) return null
            ControlSkin(
                dir = dir,
                images = images,
                pressed = pressed,
                tint = skin.tint?.let { runCatching { Color.parseColor(it) }.getOrNull() },
                opacity = skin.opacity.coerceIn(0f, 1f),
                pressEffect = skin.pressEffect?.let { name ->
                    TouchControlPressEffect.entries.firstOrNull { it.name.equals(name, ignoreCase = true) }
                }
            )
        }.getOrNull()
    }

    private const val PRESSED_SUFFIX = "_pressed"
}

/**
 * Applies installed Store items through the existing preference/repository paths, and removes them.
 * No UI. Pro items are refused without Pro, like the built-in Pro theme.
 */
class StoreApplier(context: Context) {
    private val appContext = context.applicationContext
    private val preferences = AppPreferences(appContext)
    private val installs = StoreInstalls.getInstance(appContext)
    private val controlPreferences = ControlPreferences(appContext)

    suspend fun apply(item: StoreItem): StoreApplyResult = withContext(Dispatchers.IO) {
        try {
            val installed = installs.find(item.id)?.takeIf { it.kind == item.kind }
                ?: return@withContext StoreApplyResult.NOT_INSTALLED
            allows(item).takeIf { it != StoreApplyResult.APPLIED }?.let { return@withContext it }
            when (item.kind) {
                StoreKind.THEME -> applyTheme(item, installed)
                StoreKind.WALLPAPER -> applyWallpaper(installed)
                StoreKind.SOUNDS -> applySounds(item.displayName("en"), installed)
                StoreKind.CONTROLS -> applyControls(installed)
                StoreKind.FONT -> applyFont(installed)
                StoreKind.HANDLE -> applyHandle(installed)
                StoreKind.MOTION -> applyMotion(installed)
            }
        } catch (cancelled: CancellationException) {
            throw cancelled
        } catch (error: Exception) {
            StoreApplyResult.FAILED
        }
    }

    /** Whether this device may use [item]: APPLIED when it may, otherwise why not. Null = no longer in the catalog. */
    private fun allows(item: StoreItem?): StoreApplyResult = when {
        item == null -> StoreApplyResult.APPLIED
        item.minAppVersionCode > StoreClient.ENGINE_VERSION_CODE -> StoreApplyResult.UNSUPPORTED
        item.requiresPro && !preferences.proUnlocked -> StoreApplyResult.NEEDS_PRO
        else -> StoreApplyResult.APPLIED
    }

    /** Applies an installed item picked in its settings row; [name] is shown as the name of a sound. */
    suspend fun applyChoice(id: String, item: StoreItem?, name: String): StoreApplyResult = withContext(Dispatchers.IO) {
        try {
            val installed = installs.find(id) ?: return@withContext StoreApplyResult.NOT_INSTALLED
            allows(item).takeIf { it != StoreApplyResult.APPLIED }?.let { return@withContext it }
            when (installed.kind) {
                StoreKind.WALLPAPER -> applyWallpaper(installed)
                StoreKind.SOUNDS -> applySounds(name, installed)
                StoreKind.CONTROLS -> applyControls(installed)
                StoreKind.FONT -> applyFont(installed)
                StoreKind.HANDLE -> applyHandle(installed)
                StoreKind.MOTION -> applyMotion(installed)
                StoreKind.THEME -> StoreApplyResult.FAILED // the theme row has its own way
            }
        } catch (cancelled: CancellationException) {
            throw cancelled
        } catch (error: Exception) {
            StoreApplyResult.FAILED
        }
    }

    /** Deletes the installed files and resets anything that pointed at them (applied theme, controls skin). */
    suspend fun remove(id: String): Boolean {
        val installed = installs.find(id) ?: return false
        when (installed.kind) {
            StoreKind.THEME -> preferences.clearThemePackage(id)
            StoreKind.CONTROLS -> if (preferences.touchControlSkinPack.first() == id) preferences.setTouchControlSkinPack(null)
            StoreKind.HANDLE -> if (controlPreferences.gameMenuHandleSkinValue == id) controlPreferences.setGameMenuHandleSkin(null)
            // The applied animation is a saved copy, but removing its package should not leave it silently in use.
            StoreKind.MOTION -> if (GameMenuMotions.storeId(controlPreferences.gameMenuMotionChoiceValue) == id) {
                controlPreferences.setGameMenuMotionBuiltIn(GameMenuMotions.DEFAULT)
            }
            // The wallpaper, an applied font and an applied achievement sound are independent copies.
            StoreKind.SOUNDS, StoreKind.WALLPAPER, StoreKind.FONT -> Unit
        }
        return installs.remove(id)
    }

    private fun applyHandle(installed: InstalledStoreItem): StoreApplyResult {
        StoreHandleSkins.load(appContext, installed.id) ?: return StoreApplyResult.NOT_INSTALLED
        controlPreferences.setGameMenuHandleSkin(installed.id)
        return StoreApplyResult.APPLIED
    }

    private fun applyMotion(installed: InstalledStoreItem): StoreApplyResult {
        val spec = StoreMotions.load(appContext, installed.id) ?: return StoreApplyResult.NOT_INSTALLED
        controlPreferences.setGameMenuMotionFromStore(installed.id, spec)
        return StoreApplyResult.APPLIED
    }

    private fun applyTheme(item: StoreItem, installed: InstalledStoreItem): StoreApplyResult {
        val pack = ThemePackageRepository.getInstance(appContext).find(installed.id)
            ?: return StoreApplyResult.NOT_INSTALLED
        if (!pack.isSupported) return StoreApplyResult.UNSUPPORTED
        val requiresPro = item.requiresPro || pack.spec.requiresPro
        return if (preferences.applyThemePackage(pack.id, requiresPro)) StoreApplyResult.APPLIED else StoreApplyResult.NEEDS_PRO
    }

    /** Imports the wallpaper image as the Home background (this app has no separate dim setting). */
    private fun applyWallpaper(installed: InstalledStoreItem): StoreApplyResult {
        val image = StoreWallpapers.image(appContext, installed.id) ?: return StoreApplyResult.NOT_INSTALLED
        val imported = runCatching { CustomizationFileStore(appContext).importBackground(Uri.fromFile(image)) }
            .getOrElse { return StoreApplyResult.FAILED }
        CustomizationPreferences(appContext).use { it.setBackground(imported.path, imported.mimeType) }
        return StoreApplyResult.APPLIED
    }

    /**
     * This app has no UI click/menu/music sounds; the only part of a sound pack it can use is the achievement
     * (trophy) sound.
     */
    private fun applySounds(name: String, installed: InstalledStoreItem): StoreApplyResult {
        val source = StoreSoundPacks.file(appContext, installed.id, "achievement")
            ?: return StoreApplyResult.UNSUPPORTED
        // A private copy, so the choice survives removing the pack.
        val directory = File(appContext.filesDir, "achievements").apply { mkdirs() }
        val target = File(directory, "unlock_sound.${source.extension}")
        File(directory, "unlock_sound.wav").takeIf { it != target }?.delete()
        File(directory, "unlock_sound.ogg").takeIf { it != target }?.delete()
        source.copyTo(target, overwrite = true)
        return if (TrophySoundRepository(appContext).selectLocalFile(target, name)) {
            StoreApplyResult.APPLIED
        } else {
            StoreApplyResult.FAILED
        }
    }

    private fun applyFont(installed: InstalledStoreItem): StoreApplyResult {
        val font = StoreFontPacks.file(appContext, installed.id) ?: return StoreApplyResult.NOT_INSTALLED
        val path = CustomizationFileStore(appContext).importFont(Uri.fromFile(font))
        CustomizationPreferences(appContext).use { it.setAppFont(AppFont.CUSTOM, path) }
        preferences.setStoreFont(installed.id, path)
        return StoreApplyResult.APPLIED
    }

    private fun applyControls(installed: InstalledStoreItem): StoreApplyResult {
        val manifest = StoreInstalls.JSON.decodeFromString<ControlsManifest>(
            File(installed.directory, StoreInstalls.CONTROLS_JSON).readText()
        )
        // Only the skin art is used here; button layouts are specific to the sibling apps' overlays.
        if (manifest.skin?.images?.isNotEmpty() != true) return StoreApplyResult.UNSUPPORTED
        preferences.setTouchControlSkinPack(installed.id)
        return StoreApplyResult.APPLIED
    }
}
