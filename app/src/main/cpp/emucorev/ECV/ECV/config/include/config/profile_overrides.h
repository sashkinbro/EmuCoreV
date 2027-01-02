#pragma once

// Per-game profile (config/config_<ID>.xml) field table, shared with the Android app.
//
// A profile stores the full effective config plus <emucorev user-overrides="name,..."/>: the names of the
// fields the user changed for this game. Only those fields are applied over the global settings; every other
// field keeps following the global settings. The names are the Kotlin VitaCoreConfig property names
// (ConfigOverrides in GameProfileOverrides.kt); GameProfileFieldTableTest parses this file and checks that
// every shared name exists in VitaCoreConfig and that the app writes it under the same section/attribute.
//
// A legacy profile (no user-overrides attribute, written before overrides existed) pins only the fields in
// legacy_pinned plus the driver; the app additionally keeps its own input-mapping fields.
// The GPU driver (gpu/custom-driver-name) is always taken from the profile: the app resolves it per launch.

#include <pugixml.hpp>

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace config::profile_overrides {

inline constexpr const char *ATTRIBUTE = "user-overrides";
inline constexpr const char *OWN_SECTION = "emucorev";

// Names shared with VitaCoreConfig. One call per line: name, XML section, XML attribute, member(s).
template <typename Fn, typename... Outs>
void visit_shared_fields(Fn &&fn, Outs &...outs) {
    fn("resolutionMultiplier", "gpu", "resolution-multiplier", outs.resolution_multiplier...);
    fn("msaaSamples", "gpu", "msaa-samples", outs.msaa_samples_override...);
    fn("highAccuracy", "gpu", "high-accuracy", outs.high_accuracy...);
    fn("memoryMapping", "gpu", "memory-mapping", outs.memory_mapping...);
    fn("screenFilter", "gpu", "screen-filter", outs.screen_filter...);
    fn("frameGeneration", "gpu", "frame-generation", outs.frame_generation...);
    fn("vSync", "gpu", "v-sync", outs.v_sync...);
    fn("anisotropicFiltering", "gpu", "anisotropic-filtering", outs.anisotropic_filtering...);
    fn("asyncPipelineCompilation", "gpu", "async-pipeline-compilation", outs.async_pipeline_compilation...);
    fn("showCompileShaders", "gpu", "show-compile-shaders", outs.show_compile_shaders...);
    fn("importTextures", "gpu", "import-textures", outs.import_textures...);
    fn("exportTextures", "gpu", "export-textures", outs.export_textures...);
    fn("exportAsPng", "gpu", "export-as-png", outs.export_as_png...);
    fn("shaderCache", "gpu", "shader-cache", outs.shader_cache...);
    fn("audioVolume", "audio", "audio-volume", outs.audio_volume...);
    fn("ngsEnable", "audio", "enable-ngs", outs.ngs_enable...);
    fn("pstvMode", "system", "pstv-mode", outs.pstv_mode...);
    fn("sysButton", "system", "sys-button", outs.sys_button...);
    fn("sysLang", "system", "sys-lang", outs.sys_lang...);
    fn("fileLoadingDelay", "emulator", "file-loading-delay", outs.file_loading_delay...);
    fn("aspectRatio", "emulator", "aspect-ratio", outs.aspect_ratio...);
    fn("logActiveShaders", "debug", "log-active-shaders", outs.log_active_shaders...);
    fn("validationLayer", "debug", "validation-layer", outs.validation_layer...);
    fn("psnSignedIn", "network", "psn-signed-in", outs.psn_signed_in...);
}

// Fields only the native settings UI edits (the app never lists them; it always writes gpu-idx="0").
template <typename Fn, typename... Outs>
void visit_native_fields(Fn &&fn, Outs &...outs) {
    fn("cpuOpt", "cpu", "cpu-opt", outs.cpu_opt...);
    fn("gpuIdx", "gpu", "gpu-idx", outs.gpu_idx...);
    fn("sysDateFormat", "system", "sys-date-format", outs.sys_date_format...);
    fn("sysTimeFormat", "system", "sys-time-format", outs.sys_time_format...);
}

// List-valued native fields, stored as child elements.
inline constexpr const char *LLE_MODULES = "lleModules"; // core/lle-modules/module
inline constexpr const char *IME_LANGS = "imeLangs"; // system/ime-langs/lang

// What a profile without the user-overrides attribute still pins (besides the driver).
inline constexpr std::string_view legacy_pinned[] = { "gpuIdx" };

inline std::set<std::string> decode(std::string_view raw) {
    std::set<std::string> names;
    while (!raw.empty()) {
        const auto comma = raw.find(',');
        auto item = raw.substr(0, comma);
        raw = comma == std::string_view::npos ? std::string_view{} : raw.substr(comma + 1);
        const auto start = item.find_first_not_of(" \t\r\n");
        if (start == std::string_view::npos)
            continue;
        item = item.substr(start, item.find_last_not_of(" \t\r\n") - start + 1);
        names.emplace(item);
    }
    return names;
}

// The names a profile document pins: its user-overrides list, or legacy_pinned for a legacy profile.
inline std::set<std::string> pinned_names(pugi::xml_node config_root) {
    const auto attribute = config_root.child(OWN_SECTION).attribute(ATTRIBUTE);
    if (!attribute)
        return { std::begin(legacy_pinned), std::end(legacy_pinned) };
    return decode(attribute.value());
}

namespace detail {
inline void read(pugi::xml_attribute a, bool &v) { v = a.as_bool(v); }
inline void read(pugi::xml_attribute a, int &v) { v = a.as_int(v); }
inline void read(pugi::xml_attribute a, float &v) { v = a.as_float(v); }
inline void read(pugi::xml_attribute a, std::string &v) { v = a.as_string(v.c_str()); }
} // namespace detail

// Applies the pinned fields of a profile document over out (which holds the global settings).
template <typename Out>
void apply(Out &out, pugi::xml_node config_root) {
    const auto names = pinned_names(config_root);
    const auto pinned = [&](const char *name) { return names.contains(name); };
    const auto apply_field = [&](const char *name, const char *section, const char *attr, auto &member) {
        if (!pinned(name))
            return;
        if (const auto a = config_root.child(section).attribute(attr))
            detail::read(a, member);
    };
    visit_shared_fields(apply_field, out);
    visit_native_fields(apply_field, out);
    // a profile written before the proportions had names knows only "stretched or not"
    if (pinned("stretchDisplayArea") && !pinned("aspectRatio"))
        out.aspect_ratio = config_root.child("emulator").attribute("stretch-the-display-area").as_bool() ? "stretch" : "auto";

    if (pinned(LLE_MODULES)) {
        out.lle_modules.clear();
        for (const auto &m : config_root.child("core").child("lle-modules"))
            out.lle_modules.emplace_back(m.text().as_string());
    }
    if (pinned(IME_LANGS)) {
        std::vector<uint64_t> langs;
        for (const auto &lang : config_root.child("system").child("ime-langs"))
            langs.push_back(lang.text().as_ullong());
        if (!langs.empty())
            out.ime_langs = std::move(langs);
    }
}

} // namespace config::profile_overrides
