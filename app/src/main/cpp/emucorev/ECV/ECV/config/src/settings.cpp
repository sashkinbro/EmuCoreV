// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#include <config/settings.h>

#include <config/profile_overrides.h>
#include <config/title_defaults.h>

#include <util/log.h>
#include <util/fs.h>

#include <pugixml.hpp>

namespace config {

namespace {

void copy_global_to_current(Config::CurrentConfig &current, const Config &cfg) {
    current.memory_mapping_override = -1;
    current.memory_mapping = cfg.memory_mapping;
    current.cpu_opt = cfg.cpu_opt;
    current.lle_modules = cfg.lle_modules;
    current.gpu_idx = cfg.gpu_idx;
#ifdef __ANDROID__
    current.custom_driver_name = cfg.custom_driver_name;
#endif
    current.resolution_multiplier = cfg.resolution_multiplier;
    current.msaa_samples_override = cfg.msaa_samples_override;
    current.high_accuracy = cfg.high_accuracy;
    current.screen_filter = cfg.screen_filter;
    current.frame_generation = cfg.frame_generation;
    current.v_sync = cfg.v_sync;
    current.anisotropic_filtering = cfg.anisotropic_filtering;
    current.async_pipeline_compilation = cfg.async_pipeline_compilation;
    current.show_compile_shaders = cfg.show_compile_shaders;
    current.import_textures = cfg.import_textures;
    current.export_textures = cfg.export_textures;
    current.export_as_png = cfg.export_as_png;
    current.shader_cache = cfg.shader_cache;
    current.audio_volume = cfg.audio_volume;
    current.ngs_enable = cfg.ngs_enable;
    current.pstv_mode = cfg.pstv_mode;
    current.aspect_ratio = cfg.aspect_ratio;
    current.file_loading_delay = cfg.file_loading_delay;
    current.psn_signed_in = cfg.psn_signed_in;
    current.sys_button = cfg.sys_button;
    current.sys_lang = cfg.sys_lang;
    current.sys_date_format = cfg.sys_date_format;
    current.sys_time_format = cfg.sys_time_format;
    current.ime_langs = cfg.ime_langs;
    current.log_active_shaders = cfg.log_active_shaders;
    current.validation_layer = cfg.validation_layer;
    current.tracy_primitive_impl = cfg.tracy_primitive_impl;
    current.tracy_advanced_profiling_modules = cfg.tracy_advanced_profiling_modules;
}

} // namespace

static fs::path get_custom_config_path(const fs::path &config_path, const std::string &app_path) {
    return config_path / "config" / fmt::format("config_{}.xml", app_path);
}

// high_accuracy_pinned (optional) reports whether the profile lists highAccuracy among its user overrides.
static bool load_custom_config(Config::CurrentConfig &out, const fs::path &config_path, const std::string &app_path, bool *high_accuracy_pinned) {
    if (app_path.empty())
        return false;

    const auto custom_cfg_path = get_custom_config_path(config_path, app_path);
    if (!fs::exists(custom_cfg_path))
        return false;

    pugi::xml_document doc;
    if (!doc.load_file(custom_cfg_path.c_str()) || doc.child("config").empty()) {
        LOG_ERROR("Custom config at {} is corrupted or invalid.", custom_cfg_path);
        fs::remove(custom_cfg_path);
        return false;
    }

    const auto config_child = doc.child("config");
    profile_overrides::apply(out, config_child);
    if (high_accuracy_pinned)
        *high_accuracy_pinned = profile_overrides::pinned_names(config_child).contains("highAccuracy");
#ifdef __ANDROID__
    // The app resolves the driver for every launch and projects it here, profile or not.
    if (const auto driver = config_child.child("gpu").attribute("custom-driver-name"))
        out.custom_driver_name = driver.as_string();
#endif

    return true;
}

bool has_custom_config(const fs::path &config_path, const std::string &app_path) {
    if (app_path.empty())
        return false;
    return fs::exists(get_custom_config_path(config_path, app_path));
}

void set_current_config(Config &cfg, const fs::path &config_path, const std::string &app_path) {
    auto &current = cfg.current_config;
    copy_global_to_current(current, cfg);
    // global -> built-in title default -> the user's per-game override
    const bool in_title_table = title_defaults::high_accuracy(app_path);
    current.high_accuracy = title_defaults::resolve_high_accuracy(cfg.high_accuracy, in_title_table, std::nullopt).value;
    bool pinned = false;
    if (!app_path.empty())
        load_custom_config(current, config_path, app_path, &pinned);
    const auto resolved = title_defaults::resolve_high_accuracy(
        cfg.high_accuracy, in_title_table, pinned ? std::optional<bool>(current.high_accuracy) : std::nullopt);
    current.high_accuracy = resolved.value;
    current.high_accuracy_source = title_defaults::source_name(resolved.source);
}

} // namespace config
