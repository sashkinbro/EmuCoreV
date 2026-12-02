// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// Built-in per-title defaults. Single source of truth: the Android app keeps a copy of the title list in
// TitleDefaults.kt, and TitleDefaultsTableTest parses this file and fails when the two lists differ.

#pragma once

#include <optional>
#include <string_view>

namespace config::title_defaults {

// Titles that need "High accuracy GPU" to render correctly, with every known region id (ids from the IGDB serial
// catalog in assets/catalog/vita_covers.json). Verified on device: Tearaway PCSA00144 (the camera-photo panels are
// missing without it); the other titles come from the removed compatibility database and are not re-verified.
inline constexpr std::string_view HIGH_ACCURACY_TITLES[] = {
    // Tearaway
    "PCSA00099", "PCSA00144", "PCSC00048", "PCSC00064", "PCSD00072", "PCSF00214", "PCSF00476",
    // Injustice: Gods Among Us
    "PCSB00356", "PCSE00271", "PCSG00353",
    // Borderlands 2
    "PCSE00383", "PCSF00570", "PCSF00576", "PCSG00400",
    // Ridge Racer
    "PCSB00048", "PCSE00001", "PCSG00001",
};

constexpr bool high_accuracy(std::string_view title_id) {
    for (const auto id : HIGH_ACCURACY_TITLES) {
        if (id == title_id)
            return true;
    }
    return false;
}

enum class Source { Global, TitleDefault, UserOverride };

struct Resolved {
    bool value = false;
    Source source = Source::Global;
};

constexpr const char *source_name(Source source) {
    switch (source) {
    case Source::TitleDefault: return "title-default";
    case Source::UserOverride: return "user-override";
    default: return "global";
    }
}

// The user's per-game override wins (on or off); otherwise the global option when it is on; otherwise the built-in
// title default; otherwise off.
constexpr Resolved resolve_high_accuracy(bool global, bool in_title_table, std::optional<bool> user_override) {
    if (user_override)
        return { *user_override, Source::UserOverride };
    if (global)
        return { true, Source::Global };
    if (in_title_table)
        return { true, Source::TitleDefault };
    return { false, Source::Global };
}

} // namespace config::title_defaults
