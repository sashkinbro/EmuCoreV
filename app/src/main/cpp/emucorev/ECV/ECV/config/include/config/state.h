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

#pragma once

#include <config/config.h>

#include <util/fs.h>

#include <optional>

// Configuration File options
struct Config {
    // Optional config settings
    std::optional<fs::path> content_path;
    std::optional<std::string> run_app_path;
    std::optional<std::string> recompile_shader_path;
    std::optional<std::string> decode_at9_path;
    std::optional<std::string> delete_title_id;
    std::optional<std::string> pkg_path;
    std::optional<std::string> pkg_zrif;
    std::optional<std::string> pup_path;
    std::optional<bool> system_music;

    // Setting not present in the YAML file
    fs::path config_path = {};
    std::string app_args;
    std::string self_path;
    bool overwrite_config = true;
    bool load_config = false;
    bool fullscreen = false;
    bool console = false;
    bool load_app_list = false;

    fs::path get_vita_fs_path() const {
        return fs_utils::utf8_to_path(vita_fs_path);
    }

    void set_vita_fs_path(const fs::path &new_vita_fs_path) {
        vita_fs_path = fs_utils::path_to_utf8(new_vita_fs_path);
    }

    /**
     * @brief Config struct for per-app configurable settings
     *
     * All the settings that appear in this struct can be adjusted using app-specific custom config files.
     */
    struct CurrentConfig {
        bool cpu_opt = true;
        std::vector<std::string> lle_modules = {};
        int audio_volume = 100;
        bool ngs_enable = true;
        bool pstv_mode = false;
        int gpu_idx = 0;
#ifdef __ANDROID__
        std::string custom_driver_name{};
#endif
        float resolution_multiplier = 1.0f;
        // the accurate renderer: shader interlock, sync objects signalled from GPU completion, exact copies of surfaces sampled as textures;
        // Off selects the faster synchronization path. Changing it requires a restart.
        bool high_accuracy = true;
        // where high_accuracy came from ("global", "title-default", "user-override"); runtime only, never stored
        const char *high_accuracy_source = "global";
        // 1 = single-sample, 2/4 = request Vulkan multisampling when the device and scene allow it.
        int msaa_samples_override = 1;
        std::string screen_filter = "Bilinear";
        std::string frame_generation = "off";
        // Memory mapping method a save state was recorded with (MappingMethod value), -1 = the renderer picks the method
        // from the GPU capabilities; runtime only, never read from or written to the config files
        int memory_mapping_override = -1;
        std::string memory_mapping = "page-table";
        bool v_sync = true;
        int anisotropic_filtering = 1;
        bool async_pipeline_compilation = false;
        bool show_compile_shaders = true;
        bool import_textures = false;
        bool export_textures = false;
        bool export_as_png = true;
        bool shader_cache = true;
        std::string aspect_ratio = "auto"; // a name of renderer/screen_area.h
        int file_loading_delay = 0;
        bool psn_signed_in = false;
        int sys_button = static_cast<int>(SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS);
        int sys_lang = static_cast<int>(SCE_SYSTEM_PARAM_LANG_ENGLISH_US);
        int sys_date_format = static_cast<int>(SCE_SYSTEM_PARAM_DATE_FORMAT_MMDDYYYY);
        int sys_time_format = static_cast<int>(SCE_SYSTEM_PARAM_TIME_FORMAT_12HOUR);
        std::vector<uint64_t> ime_langs = { 4 };
        bool log_active_shaders = false;
        bool validation_layer = false;
        bool tracy_primitive_impl = false;
        std::vector<std::string> tracy_advanced_profiling_modules;
    };

    /**
     * @brief Config struct for per-app configurable settings
     *
     * All the settings that appear in this struct can be adjusted using app-specific custom config files.
     *
     * If no app-specific config file is loaded, the values of these settings will be exactly
     * the same values as the ones set on an app-agnostic level (global emulator settings). If an app-specific config
     * file is loaded, the values of these settings will match those of the loaded app-specific config file.
     */
    CurrentConfig current_config;

    Config() = default;
    Config(const Config &rhs) = delete;
    Config(Config &&rhs) = delete;

    Config &operator=(Config &&rhs) noexcept;
    Config &operator=(const Config &rhs) noexcept;

    // Generate members in the preprocessor with default values
#define CREATE_MEMBERS(option_type, option_name, option_default, member_name) \
    option_type member_name = option_default;

    CONFIG_LIST(CREATE_MEMBERS)
#undef CREATE_MEMBERS
};
