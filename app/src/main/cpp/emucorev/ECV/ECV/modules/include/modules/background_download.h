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

// The system background downloader ("SceDownload" IPMI service of the shell): an application queues a
// package URL with its title and license, the system downloads it into ux0:bgdl/t/<id> and installs it
// on its own. On EmuCoreV the system's downloader is the host's (Android DownloadManager), which also
// runs the install when the download completes; this header is the hand-off to that platform layer.

#include <cstdint>
#include <functional>
#include <string>

struct EmuEnvState;

namespace bgdl {

// ipmi_download_param::type: the package kinds the queue accepts
enum Type : int32_t {
    TYPE_PSP = 0x00,
    TYPE_PSM = 0x06,
    TYPE_THEME = 0x0C,
    TYPE_GAME = 0x16,
    TYPE_ADDON = 0x17,
};

struct Task {
    int32_t id = 0;
    int32_t type = 0;
    std::string url;
    std::string title;
    std::string license_path; // host path of the license copy inside `directory`, "" without one
    std::string directory; // host path of ux0:bgdl/t/<id>
    // the package is content this system does not run (PSP/PSX/PSM): it is not downloaded, the platform
    // layer only records the refusal so the user sees why
    bool unsupported = false;
};

// PKG content types (header info record 2) of PS Vita content: application, add-on, theme. Everything else
// (PSX 0x06, PSP 0x07/0x0E/0x0F/0x10, PSM 0x18/0x1D) is refused before it is downloaded.
inline bool is_vita_content_type(uint32_t content_type) {
    return content_type == 0x15 || content_type == 0x16 || content_type == 0x1F;
}

// Registered by the platform layer; true when the host downloader accepted the task.
using Queue = std::function<bool(const Task &)>;
void set_queue(Queue queue);

// SceDownload IPMI methods: the commands of invokeSyncMethod
constexpr uint32_t CMD_REGISTER = 0x12340012; // in: ipmi_download_param (0xDC0); out: 0x2E0 block, task id
constexpr uint32_t CMD_NOTIFY = 0x12340007; // after a registration (no payload)

// Handles one invokeSyncMethod call on a SceDownload client. Returns the method's return value; `result`
// gets the service's result code.
int32_t invoke(EmuEnvState &emuenv, uint32_t method, uint32_t input_infos, uint32_t input_count, uint32_t result,
    uint32_t output_infos, uint32_t output_count);

} // namespace bgdl
