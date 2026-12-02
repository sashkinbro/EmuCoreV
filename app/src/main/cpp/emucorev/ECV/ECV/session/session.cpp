// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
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

#include "session.h"

#include <app/functions.h>
#include <audio/state.h>
#include <compat/functions.h>
#include <compat/state.h>
#include <config/functions.h>
#include <config/settings.h>
#include <config/version.h>
#include <modules/module_parent.h>
#include <hostio/hostio.h>
#include <renderer/functions.h>
#include <util/log.h>
#if ECV_ORACLE
#include <ecv_lab.h> // oracle: lab launch hooks (debug builds only)
#endif


#include <cstdlib>
#include <filesystem>

namespace ecv {

Session &Session::get() {
    static Session instance;
    return instance;
}

bool Session::init(const fs::path &storage_path, const fs::path &vita_path) {
    if (emuenv_) {
        LOG_INFO("EmuCoreV core already initialised, skipping.");
        return true;
    }

    Root &root_paths = root_;
    std::unique_ptr<EmuEnvState> &emuenv = emuenv_;
    try {
        root_paths.set_static_assets_path({});
        root_paths.set_vita_fs_path(vita_path);
        root_paths.set_log_path(storage_path);
        root_paths.set_config_path(storage_path);
        root_paths.set_shared_path(storage_path);
        root_paths.set_cache_path(storage_path / "cache" / "");
        root_paths.set_patch_path(storage_path / "patch" / "");
        root_paths.set_cheat_path(storage_path / "cheats" / "");

        if (!fs::exists(root_paths.get_vita_fs_path()))
            fs::create_directories(root_paths.get_vita_fs_path());

        fs::create_directories(root_paths.get_config_path());
        fs::create_directories(root_paths.get_cache_path());
        fs::create_directories(root_paths.get_log_path() / "shaderlog");
        fs::create_directories(root_paths.get_log_path() / "texturelog");
        fs::create_directories(root_paths.get_patch_path());
        fs::create_directories(root_paths.get_cheat_path());
        fs::create_directories(root_paths.get_shared_path() / "textures");

        if (logging::init(root_paths, true) != Success)
            return false;

#ifdef NDEBUG
        logging::set_level(spdlog::level::off);
#endif

        LOG_INFO("{}", window_title);

        emuenv = std::make_unique<EmuEnvState>();

        Config cfg{};
        char arg0[] = "ECV";
        char *argv[] = { arg0, nullptr };
        if (config::init_config(cfg, 1, argv, root_paths, false) != Success) {
            LOG_ERROR("Failed to initialise config.");
            emuenv.reset();
            return false;
        }

        fs::create_directories(cfg.get_vita_fs_path());

#ifdef NDEBUG
        const char *build_kind = "release/optimized (NDEBUG)";
#else
        const char *build_kind = "debug/unoptimized";
#endif
        LOG_INFO("BUILD IDENTITY: {} | compiled {} {} (this TU)", build_kind, __DATE__, __TIME__);

#ifndef NDEBUG
        if (!cfg.tu_debug.empty()) {
            setenv("TU_DEBUG", cfg.tu_debug.c_str(), 1);
            LOG_INFO("TU_DEBUG set to '{}' for the Turnip driver", cfg.tu_debug);
        }
#endif

        if (!app::init(*emuenv, cfg, root_paths)) {
            LOG_ERROR("Failed to initialise emulated environment.");
            emuenv.reset();
            return false;
        }

        emuenv->vulkan_device_info = std::make_unique<renderer::VulkanDeviceInfo>(renderer::enumerate_vulkan_devices());

        if (emuenv->cfg.controller_binds.empty() || emuenv->cfg.controller_binds.size() != 15
            || emuenv->cfg.controller_axis_binds.empty() || emuenv->cfg.controller_axis_binds.size() != 6) {
            app::reset_controller_binding(*emuenv);
        }

        init_libraries(*emuenv);

        if (!app::init_apps_list(*emuenv))
            LOG_ERROR("Failed to initialise apps list.");

        app::load_users(*emuenv);
        if (!app::ensure_current_user(*emuenv)) {
            LOG_ERROR("Failed to initialize active user.");
            emuenv.reset();
            return false;
        }
        compat::load_from_disk(emuenv->compat, std::filesystem::path(emuenv->cache_path.string()));
        controller_ = std::make_unique<app::AppSessionController>(*emuenv);
        LOG_INFO("EmuCoreV core initialised.");
        return true;
    } catch (const std::exception &error) {
        LOG_ERROR("Failed to initialize Android storage path '{}': {}", storage_path, error.what());
        emuenv.reset();
        return false;
    }
}


bool Session::request_stop() {
    if (!controller_ || !controller_->has_active_session())
        return false;

    hostio::Event quit;
    quit.type = hostio::EventType::Quit;
    hostio::post(std::move(quit));
    return true;
}

void Session::set_background(bool background) {
    if (!emuenv_)
        return;
    // The adapter is dropped under this mutex when a launch ends.
    const std::lock_guard lock(emuenv_->audio.mutex);
    if (emuenv_->audio.adapter)
        emuenv_->audio.switch_state(background);
}

void Session::register_state_frame_readiness(renderer::State &state) {
    state.restore_presentation_callback = [this](uint64_t generation, bool ready) -> bool {
        SessionHost *host = active_host_;
        if (!host) {
            LOG_WARN("state frame {} generation {}: shell not reachable, will retry", ready ? "ready" : "pending", generation);
            return false;
        }
#if ECV_ORACLE
        if (ready)
            ecv::oracle::lab::game_shown();
#endif
        const bool delivered = host->on_state_frame(generation, ready);
        if (delivered)
            LOG_INFO("state frame {} delivered, generation {}", ready ? "ready" : "pending", generation);
        else
            LOG_WARN("state frame {} generation {}: callback method missing, will retry", ready ? "ready" : "pending", generation);
        return delivered;
    };
}

} // namespace ecv
