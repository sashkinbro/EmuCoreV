// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import android.annotation.SuppressLint
import android.os.Build

/**
 * The name a device is sold under, as "OnePlus 15" or "Samsung Galaxy S24 Ultra", rather than the code that
 * [Build.MODEL] often is. The name the owner gave the device is private and is never read.
 */
object DeviceMarketName {
    val current: String by lazy {
        name(Build.MANUFACTURER.orEmpty(), Build.BRAND.orEmpty(), Build.MODEL.orEmpty(), systemNames())
    }

    /** [sold] are the names found in the system, best first. */
    internal fun name(manufacturer: String, brand: String, model: String, sold: List<String> = emptyList()): String {
        val code = model.clean()
        val maker = maker(manufacturer).ifEmpty { maker(brand) }
        val found = sold.map { it.clean() }.firstOrNull { it.length > 1 && it.isPlain() && !it.equals(code, ignoreCase = true) }
            ?: samsung(code)
            ?: code
        return when {
            found.isEmpty() -> maker
            maker.isEmpty() || startsWithMaker(found, maker) -> tidy(found)
            else -> "$maker ${tidy(found)}"
        }.ifBlank { "Android device" }.take(120)
    }

    /** A name that was written down before, "samsung SM-S928B" or "LENOVO TB710FU", the way it is written now. */
    fun corrected(written: String): String {
        val text = written.clean()
        val maker = MAKERS.keys.filter { text.startsWith("$it ", ignoreCase = true) }.maxByOrNull { it.length } ?: return text
        return name(maker, "", text.substring(maker.length + 1))
    }

    private fun startsWithMaker(name: String, maker: String): Boolean =
        name.startsWith(maker, ignoreCase = true) || SERIES.any { name.startsWith(it, ignoreCase = true) }

    /** "motorola edge 50" and "LENOVO Legion" begin like the other names do. */
    private fun tidy(name: String): String {
        val maker = MAKERS.keys.filter { name.startsWith("$it ", ignoreCase = true) }.maxByOrNull { it.length } ?: return name
        return MAKERS.getValue(maker) + name.substring(maker.length)
    }

    private fun maker(raw: String): String {
        val name = raw.clean()
        if (name.lowercase() in NOT_MAKERS) return ""
        return MAKERS[name.lowercase()] ?: name.replaceFirstChar { it.uppercaseChar() }
    }

    private fun String.clean(): String = replace(Regex("\\p{Cntrl}"), "").replace(Regex("\\s+"), " ").trim()

    /** Everybody sees the name, so one in Chinese characters gives way to a Latin one. */
    private fun String.isPlain(): Boolean = all { it.code < 0x250 || it == '™' || it == '’' }

    @SuppressLint("PrivateApi")
    private fun systemNames(): List<String> = runCatching {
        val getter = Class.forName("android.os.SystemProperties").getMethod("get", String::class.java)
        PROPERTIES.mapNotNull { key -> runCatching { getter.invoke(null, key) as? String }.getOrNull()?.takeIf(String::isNotBlank) }
    }.getOrDefault(emptyList())

    private fun samsung(code: String): String? {
        val match = SAMSUNG_CODE.find(code) ?: return null
        return SAMSUNG[match.groupValues[1].uppercase()]?.let { "Galaxy $it" }
    }

    private val PROPERTIES = listOf(
        "ro.vendor.oplus.market.enname", "ro.vendor.oplus.market.name", "ro.oppo.market.name",
        "ro.product.marketname", "ro.product.odm.marketname", "ro.product.vendor.marketname",
        "ro.vivo.market.name", "ro.config.marketing_name",
        "ro.vendor.config.lgsi.en.market_name", "ro.config.lgsi.en.market_name",
        "ro.vendor.asus.product.mkt_name", "ro.asus.product.mkt_name"
    )

    private val MAKERS = mapOf(
        "samsung" to "Samsung", "xiaomi" to "Xiaomi", "redmi" to "Redmi", "poco" to "POCO", "google" to "Google",
        "oneplus" to "OnePlus", "oppo" to "OPPO", "realme" to "realme", "vivo" to "vivo", "iqoo" to "iQOO",
        "huawei" to "HUAWEI", "honor" to "HONOR", "motorola" to "Motorola", "lenovo" to "Lenovo", "asus" to "ASUS",
        "sony" to "Sony", "nothing" to "Nothing", "nubia" to "nubia", "zte" to "ZTE", "meizu" to "Meizu",
        "tecno" to "TECNO", "infinix" to "Infinix", "itel" to "itel", "blackview" to "Blackview", "doogee" to "DOOGEE",
        "tcl" to "TCL", "lge" to "LG", "lg" to "LG", "hmd global" to "HMD", "nokia" to "Nokia", "sharp" to "Sharp",
        "anbernic" to "Anbernic", "ayn" to "AYN", "ayaneo" to "AYANEO", "retroid" to "Retroid", "moorechip" to "Retroid",
        "mangmi" to "MANGMI", "gpd" to "GPD", "nvidia" to "NVIDIA", "amazon" to "Amazon"
    )

    /** Makers of the chip or of the system's sources, left there by those who built the device. */
    private val NOT_MAKERS = setOf("", "unknown", "qualcomm", "qti", "unisoc", "sprd", "spreadtrum", "mediatek", "rockchip", "allwinner", "alps", "android")

    /** Known by these names, with no maker before them. */
    private val SERIES = listOf("Redmi", "POCO", "iQOO", "HONOR", "nubia", "RedMagic", "REDMAGIC", "Black Shark", "Retroid", "Pocket", "Odin", "ROG")

    /** The country and the operator are the letter after the digits, and mean nothing here. */
    private val SAMSUNG_CODE = Regex("^(?:SM-|SAMSUNG-SM-)([A-Z]\\d{3})", RegexOption.IGNORE_CASE)

    private val SAMSUNG = mapOf(
        "G960" to "S9", "G965" to "S9+", "G970" to "S10e", "G973" to "S10", "G975" to "S10+", "G977" to "S10 5G", "G770" to "S10 Lite",
        "G980" to "S20", "G981" to "S20 5G", "G985" to "S20+", "G986" to "S20+ 5G", "G988" to "S20 Ultra 5G",
        "G780" to "S20 FE", "G781" to "S20 FE 5G",
        "G991" to "S21 5G", "G996" to "S21+ 5G", "G998" to "S21 Ultra 5G", "G990" to "S21 FE 5G",
        "S901" to "S22", "S906" to "S22+", "S908" to "S22 Ultra",
        "S911" to "S23", "S916" to "S23+", "S918" to "S23 Ultra", "S711" to "S23 FE",
        "S921" to "S24", "S926" to "S24+", "S928" to "S24 Ultra", "S721" to "S24 FE",
        "S931" to "S25", "S936" to "S25+", "S938" to "S25 Ultra", "S937" to "S25 Edge", "S731" to "S25 FE",
        "N960" to "Note9", "N970" to "Note10", "N971" to "Note10 5G", "N975" to "Note10+", "N976" to "Note10+ 5G", "N770" to "Note10 Lite",
        "N980" to "Note20", "N981" to "Note20 5G", "N985" to "Note20 Ultra", "N986" to "Note20 Ultra 5G",
        "F700" to "Z Flip", "F707" to "Z Flip 5G", "F711" to "Z Flip3", "F721" to "Z Flip4", "F731" to "Z Flip5", "F741" to "Z Flip6", "F766" to "Z Flip7",
        "F900" to "Fold", "F916" to "Z Fold2", "F926" to "Z Fold3", "F936" to "Z Fold4", "F946" to "Z Fold5", "F956" to "Z Fold6", "F966" to "Z Fold7",
        "A515" to "A51", "A516" to "A51 5G", "A525" to "A52", "A526" to "A52 5G", "A528" to "A52s 5G", "A536" to "A53 5G", "A546" to "A54 5G", "A556" to "A55 5G", "A566" to "A56 5G",
        "A505" to "A50", "A705" to "A70", "A715" to "A71", "A716" to "A71 5G", "A725" to "A72", "A736" to "A73 5G",
        "A325" to "A32", "A326" to "A32 5G", "A336" to "A33 5G", "A346" to "A34 5G", "A356" to "A35 5G", "A366" to "A36 5G",
        "A225" to "A22", "A235" to "A23", "A245" to "A24", "A256" to "A25 5G", "A266" to "A26 5G",
        "A125" to "A12", "A127" to "A12", "A135" to "A13", "A137" to "A13", "A145" to "A14", "A146" to "A14 5G", "A155" to "A15", "A156" to "A15 5G", "A165" to "A16", "A166" to "A16 5G",
        "A315" to "A31", "A415" to "A41", "A217" to "A21s", "A205" to "A20", "A307" to "A30s", "A305" to "A30",
        "T970" to "Tab S7+", "T976" to "Tab S7+ 5G", "T870" to "Tab S7", "T875" to "Tab S7", "T730" to "Tab S7 FE", "T733" to "Tab S7 FE", "T736" to "Tab S7 FE 5G",
        "X700" to "Tab S8", "X706" to "Tab S8 5G", "X800" to "Tab S8+", "X806" to "Tab S8+ 5G", "X900" to "Tab S8 Ultra", "X906" to "Tab S8 Ultra 5G",
        "X710" to "Tab S9", "X716" to "Tab S9 5G", "X810" to "Tab S9+", "X816" to "Tab S9+ 5G", "X910" to "Tab S9 Ultra", "X916" to "Tab S9 Ultra 5G", "X510" to "Tab S9 FE", "X610" to "Tab S9 FE+",
        "X820" to "Tab S10+", "X826" to "Tab S10+ 5G", "X920" to "Tab S10 Ultra", "X926" to "Tab S10 Ultra 5G",
        "P610" to "Tab S6 Lite", "P613" to "Tab S6 Lite", "P615" to "Tab S6 Lite", "P619" to "Tab S6 Lite", "T860" to "Tab S6", "T865" to "Tab S6",
        "X200" to "Tab A8", "X205" to "Tab A8", "X210" to "Tab A9+", "X216" to "Tab A9+ 5G", "T500" to "Tab A7", "T505" to "Tab A7"
    )
}
