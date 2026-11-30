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

#pragma once

// The package promoter (ScePromoterUtil): turns an unpacked package folder - the layout a package
// downloader leaves after decrypting the PKG container (game files + sce_sys/package/{head,tail,stat}.bin and,
// for NoNpDrm content, the license as sce_sys/package/work.bin) - into an installed title, through the same
// installer core the app uses (PFS decryption with the license, license copy, app/patch/addcont placement).
// The plan (where a folder goes, which license decrypts it) is header-only for the host tests.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#ifndef ECV_PROMOTE_PLAN_ONLY
#include <util/fs.h>
#endif

namespace promote {

// Error codes of scePromoterUtility* answers. LICENSE matches what homebrew expects when the console cannot
// use the package's license (PKGj prints "check your NoNpDrm installation" for it); the others are
// provisional (the firmware's promoter error table is not recovered).
enum Error : uint32_t {
    ERROR_INVALID_PACKAGE = 0x80870001, // provisional: no/unreadable param.sfo, unsafe ids
    ERROR_NOT_INSTALLED = 0x80870002, // provisional: a patch or add-on whose application is missing
    ERROR_IO = 0x80870003, // provisional: moving/copying failed
    ERROR_LICENSE = 0x80870004,
    ERROR_BUSY = 0x80870005, // provisional: a promotion is already running
};

enum class Kind {
    Application, // ux0:app/<TITLE_ID>
    Patch, // merged into ux0:app/<TITLE_ID> (the core runs patches from the merged application folder)
    AddOn, // ux0:addcont/<TITLE_ID>/<content label>
};

struct Plan {
    uint32_t error = 0;
    Kind kind = Kind::Application;
    std::string title_id;
    std::string addon_dir; // AddOn: the content label (CONTENT_ID from character 20)
    bool license_from_folder = true; // sce_sys/package/work.bin, else the installed application's license
};

inline bool safe_component(std::string_view value) {
    return !value.empty() && value != "." && value != ".." && value.find_first_of("/\\:") == std::string_view::npos && value.find('\0') == std::string_view::npos;
}

// category / title_id / content_id from the folder's param.sfo.
inline Plan plan(std::string_view category, std::string_view title_id, std::string_view content_id, bool has_work_bin, bool app_installed) {
    Plan p;
    p.title_id = std::string(title_id);
    if (!safe_component(title_id)) {
        p.error = ERROR_INVALID_PACKAGE;
        return p;
    }
    if (category == "ac") {
        p.kind = Kind::AddOn;
        if (content_id.size() <= 20 || !safe_component(content_id.substr(20))) {
            p.error = ERROR_INVALID_PACKAGE;
            return p;
        }
        p.addon_dir = std::string(content_id.substr(20));
        if (!has_work_bin)
            p.error = ERROR_LICENSE;
        return p;
    }
    if (category.find("gp") != std::string_view::npos) {
        p.kind = Kind::Patch;
        if (!app_installed) {
            p.error = ERROR_NOT_INSTALLED;
            return p;
        }
        p.license_from_folder = has_work_bin;
        return p;
    }
    p.kind = Kind::Application;
    if (!has_work_bin)
        p.error = ERROR_LICENSE;
    return p;
}

#ifndef ECV_PROMOTE_PLAN_ONLY

struct Outcome {
    uint32_t error = 0;
    std::string title_id;
    std::string content_id;
    std::string title;
    std::string category;
};

// What the promoter reports while it works (the app shows it as an install in progress).
struct Event {
    enum Type { Started = 0, Progress = 1, Succeeded = 2, Failed = 3 } type;
    std::string title_id;
    std::string content_id;
    std::string title;
    int percent = 0;
};

using Observer = std::function<void(const Event &)>;

// Registered by the platform layer; called from the promoting thread.
void set_observer(Observer observer);

// Promotes `folder` (a host path under vita_fs_path, e.g. ux0:pkgj/<CONTENT_ID>). On success the folder is
// gone and the title is installed; on failure nothing is installed (the folder stays for a retry unless it
// was already moved, then it is removed with the partial output).
Outcome promote_folder(const fs::path &vita_fs_path, const fs::path &cache_path, int sys_lang, const fs::path &folder);

#endif

} // namespace promote
