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

// The shell's "SceDownload" IPMI service (system background downloader). The request layout is the one
// homebrew queues packages with (PKGj bgdl.cpp, from the firmware's download_plugin interface):
//   ipmi_download_param (0xDC0): type[2] @0x000, url[0x800] @0x070, icon_path[0x100] @0x870,
//   title[0x33A] @0x970, license_path[0x100] @0xCAA;
// invokeSyncMethod(CMD_REGISTER, in = {param, 0xDC0}, out = { {block 0x2E0}, {task id, 4} }) answers the
// new task id; CMD_NOTIFY follows it. Tasks live in ux0:bgdl/t/<id as %08x>.

#include <modules/background_download.h>

#include <http/client.h>
#include <net/host_network.h>

#include <emuenv/state.h>
#include <io/functions.h>
#include <io/state.h>
#include <kernel/thread/thread_state.h>
#include <mem/ptr.h>
#include <mem/state.h>
#include <util/fs.h>
#include <util/log.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <optional>
#include <vector>

namespace bgdl {

namespace {

std::mutex g_mutex;
Queue g_queue;

// Result codes of the service (provisional: the download_plugin error table is not recovered).
constexpr int32_t ERROR_INVALID_REQUEST = static_cast<int32_t>(0x80550001u);
constexpr int32_t ERROR_QUEUE_REFUSED = static_cast<int32_t>(0x80550002u);
constexpr int32_t ERROR_UNSUPPORTED_CONTENT = static_cast<int32_t>(0x80550003u);

struct DataInfo {
    uint32_t ptr;
    uint32_t size;
};

struct BufferInfo {
    uint32_t ptr;
    uint32_t size;
    uint32_t written;
};

constexpr uint32_t PARAM_SIZE = 0xDC0;
constexpr uint32_t OFFSET_URL = 0x070;
constexpr uint32_t SIZE_URL = 0x800;
constexpr uint32_t OFFSET_TITLE = 0x970;
constexpr uint32_t SIZE_TITLE = 0x33A;
constexpr uint32_t OFFSET_LICENSE = 0xCAA;
constexpr uint32_t SIZE_LICENSE = 0x100;

template <typename T>
T *guest(EmuEnvState &emuenv, uint32_t address, uint32_t count = 1) {
    if (address == 0)
        return nullptr;
    const Ptr<T> ptr(address);
    if (!ptr.valid(emuenv.mem) || !Ptr<uint8_t>(address + count * sizeof(T) - 1).valid(emuenv.mem))
        return nullptr;
    return ptr.get(emuenv.mem);
}

std::string field(const uint8_t *param, uint32_t offset, uint32_t size) {
    const auto *begin = reinterpret_cast<const char *>(param + offset);
    return std::string(begin, std::find(begin, begin + size, '\0'));
}

void set_result(EmuEnvState &emuenv, uint32_t result, int32_t value) {
    if (auto *r = guest<int32_t>(emuenv, result))
        *r = value;
}

// The next free task id: one past the highest ux0:bgdl/t/<%08x> folder.
int32_t next_task_id(const fs::path &tasks) {
    int32_t highest = 0;
    boost::system::error_code ec;
    if (fs::is_directory(tasks, ec)) {
        for (const auto &entry : fs::directory_iterator(tasks, ec)) {
            const std::string name = entry.path().filename().string();
            if (name.size() != 8 || name.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
                continue;
            highest = std::max(highest, static_cast<int32_t>(std::stoul(name, nullptr, 16) & 0x7FFFFFFF));
        }
    }
    return highest + 1;
}

// The package's content type from its first bytes (a ranged GET of the header and the info records), or
// nullopt when the server cannot be asked (the downloader then fetches it and the installer decides).
std::optional<uint32_t> probe_content_type(const std::string &url_text) {
    const auto url = ecv::http::parse_url(url_text);
    if (!url || !host_network::snapshot().connected)
        return std::nullopt;
    guest_sched_release_for_block(); // up to 15 s of network
    ecv::http::RequestConfig config;
    config.method = "GET";
    config.url = *url;
    config.user_agent = "libhttp/3.74 (PS Vita)"; // provisional: the system downloader's agent is not recovered
    config.headers.emplace_back("Range", "bytes=0-4095");
    config.allow_hand_off = false;
    config.timeouts.recv_us = 15'000'000;
    ecv::http::Request request(config);
    ecv::http::Connection connection(*url, false);
    ecv::http::TlsError tls;
    if (request.send(connection, nullptr, 0, true, tls) != 0 || (request.head().status != 200 && request.head().status != 206))
        return std::nullopt;
    std::vector<uint8_t> head(4096);
    size_t got = 0;
    while (got < head.size()) {
        const int32_t n = request.read(connection, head.data() + got, static_cast<uint32_t>(head.size() - got));
        if (n <= 0)
            break;
        got += static_cast<size_t>(n);
    }
    request.abort(); // a 200 answer would carry the whole package
    if (got < 0x20 || ecv::http::read_be32(head.data()) != 0x7F504B47u)
        return std::nullopt;
    const uint32_t info_offset = ecv::http::read_be32(head.data() + 8);
    const uint32_t info_count = ecv::http::read_be32(head.data() + 12);
    uint64_t cursor = info_offset;
    for (uint32_t i = 0; i < info_count && i < 64 && cursor + 12 <= got; i++) {
        const uint32_t type = ecv::http::read_be32(head.data() + cursor);
        const uint32_t size = ecv::http::read_be32(head.data() + cursor + 4);
        if (type == 2 && size >= 4)
            return ecv::http::read_be32(head.data() + cursor + 8);
        cursor += 8ull + size;
    }
    return std::nullopt;
}

int32_t register_task(EmuEnvState &emuenv, uint32_t input_infos, uint32_t input_count, uint32_t output_infos, uint32_t output_count) {
    const auto *in = guest<DataInfo>(emuenv, input_infos, std::max<uint32_t>(input_count, 1));
    if (!in || input_count < 1 || in[0].size < PARAM_SIZE)
        return ERROR_INVALID_REQUEST;
    const auto *param = guest<uint8_t>(emuenv, in[0].ptr, PARAM_SIZE);
    if (!param)
        return ERROR_INVALID_REQUEST;

    Task task;
    std::memcpy(&task.type, param, sizeof(task.type));
    task.url = field(param, OFFSET_URL, SIZE_URL);
    task.title = field(param, OFFSET_TITLE, SIZE_TITLE);
    const std::string license = field(param, OFFSET_LICENSE, SIZE_LICENSE);
    if (task.url.empty())
        return ERROR_INVALID_REQUEST;

    const fs::path tasks = emuenv.vita_fs_path / "ux0/bgdl/t";
    boost::system::error_code ec;
    fs::create_directories(tasks, ec);
    task.id = next_task_id(tasks);
    const fs::path directory = tasks / fmt::format("{:08x}", task.id);
    fs::create_directories(directory, ec);
    if (ec)
        return ERROR_QUEUE_REFUSED;
    task.directory = fs_utils::path_to_utf8(directory);

    // the system keeps its own copy of the license with the task (the application's file is temporary)
    if (!license.empty()) {
        const fs::path source = expand_path(emuenv.io, license.c_str(), emuenv.vita_fs_path);
        const fs::path copy = directory / "license.rif"; // provisional name
        fs::copy_file(source, copy, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            LOG_ERROR("SceDownload: cannot copy the license {} of task {}: {}", license, task.id, ec.message());
            fs::remove_all(directory, ec);
            return ERROR_INVALID_REQUEST;
        }
        task.license_path = fs_utils::path_to_utf8(copy);
    }

    Queue queue;
    {
        const std::lock_guard<std::mutex> lock(g_mutex);
        queue = g_queue;
    }

    // Only PS Vita content runs here: PSP/PSM tasks and packages whose header says PSX/PSP/PSM are refused
    // before anything is downloaded; the user sees the refusal in the transfer list.
    std::optional<uint32_t> content_type;
    if (task.type == TYPE_GAME || task.type == TYPE_ADDON || task.type == TYPE_THEME)
        content_type = probe_content_type(task.url);
    task.unsupported = (task.type != TYPE_GAME && task.type != TYPE_ADDON && task.type != TYPE_THEME)
        || (content_type && !is_vita_content_type(*content_type));
    if (task.unsupported) {
        LOG_WARN("SceDownload: task type 0x{:X} (package content type 0x{:X}) is not PS Vita content, refused: {}", task.type,
            content_type.value_or(0), task.url);
        if (queue)
            queue(task);
        fs::remove_all(directory, ec);
        return ERROR_UNSUPPORTED_CONTENT;
    }

    if (!queue || !queue(task)) {
        LOG_ERROR("SceDownload: the host downloader refused task {} ({})", task.id, task.url);
        fs::remove_all(directory, ec);
        return ERROR_QUEUE_REFUSED;
    }
    LOG_WARN("SceDownload: task {} queued: type 0x{:X} \"{}\" {}", task.id, task.type, task.title, task.url);

    // out[1] carries the task id
    if (auto *out = guest<BufferInfo>(emuenv, output_infos, std::max<uint32_t>(output_count, 1)); out && output_count >= 2) {
        out[0].written = 0;
        if (auto *id = guest<int32_t>(emuenv, out[1].ptr); id && out[1].size >= sizeof(int32_t)) {
            *id = task.id;
            out[1].written = sizeof(int32_t);
        }
    }
    return 0;
}

} // namespace

void set_queue(Queue queue) {
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_queue = std::move(queue);
}

int32_t invoke(EmuEnvState &emuenv, uint32_t method, uint32_t input_infos, uint32_t input_count, uint32_t result,
    uint32_t output_infos, uint32_t output_count) {
    int32_t res = 0;
    switch (method) {
    case CMD_REGISTER:
        res = register_task(emuenv, input_infos, input_count, output_infos, output_count);
        break;
    case CMD_NOTIFY:
        break;
    default:
        LOG_WARN("SceDownload: method 0x{:08X} not handled", method);
        break;
    }
    set_result(emuenv, result, res);
    return 0;
}

} // namespace bgdl
