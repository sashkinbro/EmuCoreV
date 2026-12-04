package com.sbro.emucorev.core

object GpuMemoryMapping {
    const val DEFAULT = "page-table"

    val options = linkedMapOf(
        DEFAULT to "Page Table",
        "double-buffer" to "Double Buffer",
        "native-buffer" to "Native Buffer",
        "external-host" to "External Host",
        "auto" to "Auto",
        "disabled" to "Disabled"
    )

    fun normalize(value: String): String = value.takeIf(options::containsKey) ?: DEFAULT
}
