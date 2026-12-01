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

#include "app_actions.h"

#include "session.h"

#include <io/state.h>
#include <util/log.h>

#include <algorithm>
#include <exception>

std::optional<app::AppEntry> find_app_by_title_id(const std::string &title_id) {
    auto *emuenv = ecv::session().emuenv();
    if (!emuenv)
        return std::nullopt;

    const auto apps = app::get_apps(*emuenv);
    const auto it = std::find_if(apps.begin(), apps.end(), [&](const app::AppEntry &app) {
        return app.title_id == title_id;
    });
    if (it == apps.end())
        return std::nullopt;

    return *it;
}

bool remove_path_if_exists(const fs::path &path) {
    if (!fs::exists(path))
        return false;

    try {
        fs::remove_all(path);
        return true;
    } catch (const std::exception &error) {
        LOG_WARN("Failed to remove '{}': {}", path.string(), error.what());
        return false;
    }
}

uint32_t get_app_action_availability_mask(const std::string &title_id) {
    auto *emuenv = ecv::session().emuenv();
    auto *controller = ecv::session().controller();
    if (!emuenv)
        return 0;

    uint32_t mask = 0;
    const auto app = find_app_by_title_id(title_id);
    const bool has_app = app.has_value();

    if (has_app && (!controller || !controller->has_active_session()))
        mask |= ACTION_DELETE_APPLICATION;

    if (has_app && !app->savedata.empty() && fs::exists(emuenv->vita_fs_path / "ux0/user" / emuenv->io.user_id / "savedata" / app->savedata))
        mask |= ACTION_DELETE_SAVE_DATA;

    if (fs::exists(emuenv->vita_fs_path / "ux0/patch" / title_id)
        || fs::exists(emuenv->shared_path / "patch" / title_id))
        mask |= ACTION_DELETE_PATCH;

    if (has_app && !app->addcont.empty() && fs::exists(emuenv->vita_fs_path / "ux0/addcont" / app->addcont))
        mask |= ACTION_DELETE_DLC;

    if (fs::exists(emuenv->vita_fs_path / "ux0/license" / title_id))
        mask |= ACTION_DELETE_LICENSE;

    if (fs::exists(emuenv->cache_path / "shaders" / title_id))
        mask |= ACTION_DELETE_SHADER_CACHE;

    if (fs::exists(emuenv->cache_path / "shaderlog" / title_id)
        || fs::exists(emuenv->log_path / "shaderlog" / title_id))
        mask |= ACTION_DELETE_SHADER_LOG;

    if (fs::exists(emuenv->shared_path / "textures/export" / title_id))
        mask |= ACTION_DELETE_EXPORT_TEXTURES;

    if (fs::exists(emuenv->shared_path / "textures/import" / title_id))
        mask |= ACTION_DELETE_IMPORT_TEXTURES;

    if (has_app)
        mask |= ACTION_RESET_LAST_PLAYED;

    return mask;
}
