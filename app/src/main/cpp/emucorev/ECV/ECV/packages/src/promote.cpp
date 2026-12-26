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

#include <packages/promote.h>

#include <config/state.h>
#include <emuenv/state.h>
#include <packages/pkg.h>
#include <packages/sfo.h>
#include <packages/staged_install.h>
#include <util/fs.h>
#include <util/log.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <memory>
#include <mutex>

namespace promote {

namespace {

std::mutex g_observer_mutex;
Observer g_observer;

void notify(const Event &event) {
    Observer observer;
    {
        const std::lock_guard<std::mutex> lock(g_observer_mutex);
        observer = g_observer;
    }
    if (observer)
        observer(event);
}

// Moves a folder inside the same partition; falls back to copy + delete when a rename is refused.
bool move_folder(const fs::path &from, const fs::path &to) {
    boost::system::error_code ec;
    fs::rename(from, to, ec);
    if (!ec)
        return true;
    if (!fs_utils::copy_directory_contents(from, to))
        return false;
    fs::remove_all(from, ec);
    return true;
}

fs::path installed_app_license(const fs::path &vita_fs_path, const std::string &title_id, const std::string &content_id) {
    const fs::path dir = vita_fs_path / "ux0/license" / title_id;
    const fs::path exact = dir / (content_id + ".rif");
    if (fs::exists(exact))
        return exact;
    boost::system::error_code ec;
    if (fs::is_directory(dir, ec)) {
        for (const auto &entry : fs::directory_iterator(dir, ec)) {
            if (entry.path().extension() == ".rif")
                return entry.path();
        }
    }
    return {};
}

} // namespace

void set_observer(Observer observer) {
    const std::lock_guard<std::mutex> lock(g_observer_mutex);
    g_observer = std::move(observer);
}

Outcome promote_folder(const fs::path &vita_fs_path, const fs::path &cache_path, int sys_lang, const fs::path &folder) {
    Outcome outcome;
    const auto fail = [&](uint32_t error, const char *why) {
        LOG_ERROR("Promoter: {} not installed: {} (0x{:08X})", folder, why, error);
        outcome.error = error;
        notify({ Event::Failed, outcome.title_id, outcome.content_id, outcome.title, 0 });
        return outcome;
    };

    vfs::FileBuffer sfo_buffer;
    sfo::SfoAppInfo info;
    if (!fs_utils::read_data(folder / "sce_sys/param.sfo", sfo_buffer) || !sfo::get_param_info(info, sfo_buffer, sys_lang))
        return fail(ERROR_INVALID_PACKAGE, "no readable sce_sys/param.sfo");
    outcome.title_id = info.app_title_id;
    outcome.content_id = info.app_content_id;
    outcome.title = info.app_title;
    outcome.category = info.app_category;
    notify({ Event::Started, outcome.title_id, outcome.content_id, outcome.title, 0 });

    const fs::path work_bin = folder / "sce_sys/package/work.bin";
    const fs::path app_path = vita_fs_path / "ux0/app" / info.app_title_id;
    const Plan p = plan(info.app_category, info.app_title_id, info.app_content_id, fs::exists(work_bin), fs::is_directory(app_path) && !fs::is_empty(app_path));
    if (p.error != 0)
        return fail(p.error, "the package cannot be placed (category/license)");

    fs::path destination;
    switch (p.kind) {
    case Kind::Application: destination = app_path; break;
    case Kind::Patch: destination = vita_fs_path / "ux0/patch" / p.title_id; break;
    case Kind::AddOn: destination = vita_fs_path / "ux0/addcont" / p.title_id / p.addon_dir; break;
    }
    fs::path license = p.license_from_folder ? fs::path() : installed_app_license(vita_fs_path, p.title_id, info.app_content_id);
    if (!p.license_from_folder && license.empty())
        return fail(ERROR_LICENSE, "the application's license is missing");

    boost::system::error_code ec;
    fs::create_directories(destination.parent_path(), ec);
    const fs::path staging = destination.parent_path() / (destination.filename().string() + ".promote-" + fs::unique_path().string());
    if (!move_folder(folder, staging))
        return fail(ERROR_IO, "cannot move the package folder");
    // a moved folder keeps its old time, and what is old here is swept away as the rest of a stopped install
    fs::last_write_time(staging, std::time(nullptr), ec);
    if (p.license_from_folder)
        license = staging / "sce_sys/package/work.bin";

    // the installer core works on its own environment: the running application's state is not touched
    auto env = std::make_unique<EmuEnvState>();
    env->default_path = vita_fs_path;
    env->vita_fs_path = vita_fs_path;
    env->cache_path = cache_path;
    env->log_path = cache_path;
    env->cfg.set_vita_fs_path(vita_fs_path);
    env->cfg.sys_lang = sys_lang;
    env->app_info = info;

    auto last_report = std::chrono::steady_clock::now();
    int last_percent = -1;
    const auto progress = [&](float fraction) {
        const int percent = std::clamp(static_cast<int>(fraction * 100.f), 0, 99);
        const auto now = std::chrono::steady_clock::now();
        if (percent != last_percent && now - last_report >= std::chrono::milliseconds(250)) {
            last_percent = percent;
            last_report = now;
            notify({ Event::Progress, outcome.title_id, outcome.content_id, outcome.title, percent });
        }
    };
    if (!decrypt_install_nonpdrm(*env, license, staging, progress)) {
        fs::remove_all(staging, ec);
        return fail(ERROR_LICENSE, "PFS decryption with the license failed");
    }

    if (p.kind == Kind::Patch) {
        // the core runs a patch from the application folder it is merged into (as the app's installer does)
        const bool merged = staged_install::merge_patch(app_path, staging);
        fs::remove_all(staging, ec);
        if (!merged)
            return fail(ERROR_IO, "cannot merge the patch into the application");
    } else {
        if (!staged_install::commit(staging, destination)) {
            fs::remove_all(staging, ec);
            return fail(ERROR_IO, "cannot commit the installed folder");
        }
    }
    LOG_INFO("Promoter: {} [{}] installed from {}", outcome.title, outcome.title_id, folder);
    notify({ Event::Succeeded, outcome.title_id, outcome.content_id, outcome.title, 100 });
    return outcome;
}

} // namespace promote
