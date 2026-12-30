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

#include <io/device.h>
#include <io/functions.h>
#include <io/io.h>
#include <io/state.h>
#include <io/types.h>
#include <io/util.h>
#include <io/vfs.h>

#include <rtc/rtc.h>
#include <util/log.h>
#include <util/preprocessor.h>
#include <util/string_utils.h>

#if ECV_ORACLE && defined(__ANDROID__)
#include <android/log.h>
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#else
#include <unistd.h>
#endif
#include <fcntl.h>
#include <sys/stat.h>

#include <algorithm>
#include <cassert>
#include <iostream>
#include <iterator>
#include <string>
#include <utility>

#if defined(__aarch64__) && defined(__APPLE__)
#define stat64 stat
#endif

// ****************************
// * Utility functions *
// ****************************

// Lab builds have no log file: what happens to the files goes to logcat (tag ECVLAB)
#if ECV_ORACLE && defined(__ANDROID__)
#define LAB_IO(...) __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "io %s", fmt::format(__VA_ARGS__).c_str())
#else
#define LAB_IO(...) static_cast<void>(0)
#endif

static int io_error_impl(const int retval, const char *export_name, const char *func_name) {
    LAB_IO("{} ({}) returned {}", func_name, export_name, log_hex(retval));
    LOG_WARN("{} ({}) returned {}", func_name, export_name, log_hex(retval));
    return retval;
}

#define IO_ERROR(retval) io_error_impl(retval, export_name, __func__)
#define IO_ERROR_UNK() IO_ERROR(-1)

static int filesystem_error_result(const fs::filesystem_error &error) {
    const auto code = error.code();
    if (code == boost::system::errc::permission_denied || code == boost::system::errc::operation_not_permitted)
        return SCE_ERROR_ERRNO_EACCES;
    if (code == boost::system::errc::no_such_file_or_directory || code == boost::system::errc::not_a_directory)
        return SCE_ERROR_ERRNO_ENOENT;
    return -1;
}

// A path with the name of a device that does not exist, or without any
static int no_device_result(const char *path) {
    return path && std::string_view(path).find(':') != std::string_view::npos ? SCE_ERROR_ERRNO_ENODEV : SCE_ERROR_ERRNO_ENOENT;
}

// The drive a path of the game names. savedata1: is there only while a save is mounted (measured on the console, twin56).
static VitaIoDevice device_of(const IOState &io, const char *path) {
    const auto device = device::get_device(path);
    return device == VitaIoDevice::savedata1 && io.device_paths.savedata1.empty() ? VitaIoDevice::_INVALID : device;
}

// "savedata0:file" and "ux0:data/file": the drive itself or a folder right on it.
static bool lies_in_a_system_folder(const char *path) {
    std::string_view rest(path);
    rest.remove_prefix(std::min(rest.find(':') + 1, rest.size()));
    int folders = -1;
    while (!rest.empty()) {
        const size_t end = std::min(rest.find_first_of("/\\"), rest.size());
        const std::string_view part = rest.substr(0, end);
        folders += !part.empty() && part != ".";
        rest.remove_prefix(std::min(end + 1, rest.size()));
    }
    return folders <= 1;
}

constexpr bool log_file_op = true;
constexpr bool log_file_read = false;
constexpr bool log_file_seek = false;
constexpr bool log_file_stat = false;

namespace vfs {

bool read_file(const VitaIoDevice device, FileBuffer &buf, const fs::path &vita_fs_path, const fs::path &vfs_file_path) {
    const auto host_file_path = device::construct_emulated_path(device, vfs_file_path, vita_fs_path).generic_path();
    return fs_utils::read_data(host_file_path, buf);
}

bool read_app_file(FileBuffer &buf, const fs::path &vita_fs_path, const std::string &app_path, const fs::path &vfs_file_path) {
    return read_file(VitaIoDevice::ux0, buf, vita_fs_path, fs::path("app") / app_path / vfs_file_path);
}

SceSize get_directory_used_size(const VitaIoDevice device, const std::string &vfs_path, const fs::path &vita_fs_path) {
    const auto emuenv_path = device::construct_emulated_path(device, vfs_path, vita_fs_path);

    SceSize total_size = 0;
    boost::system::error_code error;
    for (fs::recursive_directory_iterator it(emuenv_path, error), end; !error && it != end; it.increment(error)) {
        boost::system::error_code unread;
        const auto size = fs::is_regular_file(it->path(), unread) ? fs::file_size(it->path(), unread) : 0;
        if (!unread)
            total_size += size;
    }

    return total_size;
}

} // namespace vfs

// ****************************
// * End utility functions *
// ****************************

static bool is_valid_output_path(const VitaIoDevice device) {
    return !(device == VitaIoDevice::savedata0 || device == VitaIoDevice::savedata1 || device == VitaIoDevice::app0
        || device == VitaIoDevice::_INVALID || device == VitaIoDevice::addcont0 || device == VitaIoDevice::tty0
        || device == VitaIoDevice::tty1 || device == VitaIoDevice::tty2 || device == VitaIoDevice::tty3
        || device == VitaIoDevice::music0 || device == VitaIoDevice::photo0 || device == VitaIoDevice::video0
        || device == VitaIoDevice::memory);
}

bool init(IOState &io, const fs::path &cache_path, const fs::path &log_path, const fs::path &vita_fs_path, bool redirect_stdio) {
    // Iterate through the entire list of devices and create the subdirectories if they do not exist
    boost::mp11::mp_for_each<boost::describe::describe_enumerators<VitaIoDevice>>([&vita_fs_path](auto i) {
        if (is_valid_output_path(i.value))
            fs::create_directories(vita_fs_path / i.name);
    });

    const fs::path ux0{ vita_fs_path / "ux0" };
    const fs::path uma0{ vita_fs_path / "uma0" };
    const fs::path vd0{ vita_fs_path / "vd0" };

    fs::create_directories(ux0 / "data");
    fs::remove_all(ux0 / "data/memory");
    fs::create_directories(ux0 / "data/memory");
    fs::create_directories(ux0 / "app");
    fs::create_directories(ux0 / "music");
    fs::create_directories(ux0 / "picture");
    fs::create_directories(ux0 / "theme");
    fs::create_directories(ux0 / "video");
    fs::create_directories(ux0 / "user");
    fs::create_directories(uma0 / "data");
    fs::create_directories(vd0 / "registry");
    fs::create_directories(vd0 / "network");

    fs::create_directories(cache_path / "shaders");
    fs::create_directory(log_path / "shaderlog");
    fs::create_directory(log_path / "texturelog");

    io.redirect_stdio = redirect_stdio;

#ifndef _WIN32
    io.case_isens_find_enabled = true;
#endif

    return true;
}

void io_deinit(IOState &io) {
    {
        const std::lock_guard<std::mutex> lock(io.file_mutex);
        io.std_files.clear();
        io.dir_entries.clear();
        io.tty_files.clear();
        io.next_fd = 0;
    }

    // fd numbers restart at the same values in the next guest process: a result the previous
    // game never collected would be handed to the next game's sceIoComplete on that fd (B151).
    if (const size_t parked = io.async_ops.clear())
        LOG_WARN("Session teardown: {} uncollected async I/O result(s) dropped", parked);
    io.priorities.clear();

    io.device_paths = {};
    io.overlay.reset();
    io.addcont.clear();
    io.content_id.clear();
    io.savedata.clear();
    io.title_id.clear();
    io.app_path.clear();

    io.cachemap.clear();
    io.indexed_roots.clear();

    {
        std::lock_guard<std::mutex> lock(io.overlay_mutex);
        io.overlays.clear();
        io.next_overlay_id = 1;
    }
}

void init_device_paths(IOState &io) {
    io.device_paths.savedata0 = "user/" + io.user_id + "/savedata/" + io.savedata;
    io.device_paths.app0 = "app/" + io.app_path;
    io.device_paths.addcont0 = "addcont/" + io.addcont;
}

bool mount_savedata(IOState &io, const fs::path &vita_fs_path, const std::string &title_id) {
    const std::string path = "user/" + io.user_id + "/savedata/" + title_id;
    boost::system::error_code error;
    if (title_id.empty() || path == io.device_paths.savedata0 || !fs::is_directory(vita_fs_path / "ux0" / path, error))
        return false;
    io.device_paths.savedata1 = path;
    return true;
}

bool unmount_savedata(IOState &io) {
    const bool mounted = !io.device_paths.savedata1.empty();
    io.device_paths.savedata1.clear();
    return mounted;
}

void init_game_overlay(IOState &io, const fs::path &vita_fs_path) {
    io.overlay = GameOverlay::find(vita_fs_path, io.app_path, io.addcont);
    if (io.overlay)
        LOG_INFO("{} files lie over those of the game {}", io.overlay->file_count(), io.app_path);
}

// The place of a game file that is only read, in the overlay if it is there.
static fs::path laid_over(const IOState &io, const fs::path &system_path) {
    return io.overlay ? io.overlay->instead_of(system_path) : fs::path{};
}

bool read_game_file(const IOState &io, std::vector<uint8_t> &buf, const fs::path &vita_fs_path, const fs::path &vfs_file_path) {
    const auto over = laid_over(io, device::construct_emulated_path(VitaIoDevice::ux0, fs::path("app") / io.app_path / vfs_file_path, vita_fs_path));
    if (!over.empty())
        return fs_utils::read_data(over, buf);
    return vfs::read_app_file(buf, vita_fs_path, io.app_path, vfs_file_path);
}

bool init_savedata_app_path(IOState &io, const fs::path &vita_fs_path) {
    const fs::path user_id_path{ vita_fs_path / "ux0" / "user" / io.user_id };
    const fs::path savedata_path{ user_id_path / "savedata" };
    const fs::path savedata_game_path{ savedata_path / io.savedata };

    fs::create_directories(user_id_path);
    fs::create_directories(savedata_path);
    fs::create_directories(savedata_game_path);

    return true;
}

bool find_case_isens_path(IOState &io, VitaIoDevice &device, const fs::path &translated_path, const fs::path &system_path) {
    const std::lock_guard<std::mutex> lock(io.cache_mutex);
    std::string final_path{};

    switch (device) {
    case VitaIoDevice::app0: {
        std::string app_id = translated_path.string().substr(0, 14);
        final_path = system_path.string().substr(0, system_path.string().find(app_id)) + app_id;
        break;
    }
    case VitaIoDevice::addcont0: {
        std::string addcont_id = translated_path.string().substr(0, 18);
        final_path = system_path.string().substr(0, system_path.string().find(addcont_id)) + addcont_id;
        break;
    }
    case VitaIoDevice::vs0: {
        // This only works if ALL the parent folders of the path are the correct case or are in a case insensitive fs
        // Only the file's name is searched for, not the parent folders
        final_path = system_path.string().substr(0, system_path.string().find_last_of('/'));
        break;
    }
    default: {
        return false;
    }
    }

    if (io.indexed_roots.contains(final_path))
        return true;

    if (!fs_utils::is_there(final_path))
        return false;

    boost::system::error_code error;
    for (fs::recursive_directory_iterator it(final_path, fs::directory_options::skip_permission_denied, error), end; !error && it != end; it.increment(error)) {
        io.cachemap.emplace(string_utils::tolower(it->path().string()), it->path().string());
    }
    io.indexed_roots.insert(final_path);

    return true;
}

fs::path find_in_cache(IOState &io, const std::string &system_path) {
    const std::lock_guard<std::mutex> lock(io.cache_mutex);
    const auto find_path = io.cachemap.find(system_path);

    if (find_path != io.cachemap.end()) {
        return fs::path{ find_path->second.c_str() };
    } else {
        return fs::path{};
    }
}

fs::path path_on_disk(const IOState &io, const fs::path &path) {
    boost::system::error_code error;
    if (!io.case_isens_find_enabled || fs::exists(path, error))
        return path;
    const std::string name = path.filename().string();
    if (!path.has_parent_path() || name.empty() || name == ".")
        return path;
    const fs::path parent = path_on_disk(io, path.parent_path());
    const std::string wanted = string_utils::tolower(name);
    for (fs::directory_iterator entry(parent, error), end; !error && entry != end; entry.increment(error)) {
        if (string_utils::tolower(entry->path().filename().string()) == wanted)
            return entry->path();
    }
    return parent / name;
}

std::string translate_path(const char *path, VitaIoDevice &device, const IOState::DevicePaths &device_paths) {
    auto relative_path = device::remove_duplicate_device(path, device);

    // replace invalid slashes with proper forward slash
    string_utils::replace(relative_path, "\\", "/");
    string_utils::replace(relative_path, "/./", "/");
    string_utils::replace(relative_path, "//", "/");
    // TODO: Handle dot-dot paths

    switch (device) {
    case VitaIoDevice::savedata1: { // Redirect savedata1: to the save another title left, see mount_savedata
        relative_path = device::remove_device_from_path(relative_path, device, device_paths.savedata1);
        device = VitaIoDevice::ux0;
        break;
    }
    case VitaIoDevice::savedata0: { // Redirect savedata0: to ux0:user/00/savedata/<title_id>
        relative_path = device::remove_device_from_path(relative_path, device, device_paths.savedata0);
        device = VitaIoDevice::ux0;
        break;
    }
    case VitaIoDevice::app0: { // Redirect app0: to ux0:app/<title_id>
        relative_path = device::remove_device_from_path(relative_path, device, device_paths.app0);
        if (device_paths.app0 == "app/__VITA_NATIVE_TROPHIES__") {
            string_utils::replace(relative_path, "app/__VITA_NATIVE_TROPHIES__", "app/NPXS10008");
            device = VitaIoDevice::vs0;
        } else device = VitaIoDevice::ux0;
        break;
    }
    case VitaIoDevice::addcont0: { // Redirect addcont0: to ux0:addcont/<title_id>
        relative_path = device::remove_device_from_path(relative_path, device, device_paths.addcont0);
        device = VitaIoDevice::ux0;
        break;
    }
    case VitaIoDevice::music0: { // Redirect music0: to ux0:music
        relative_path = device::remove_device_from_path(relative_path, device, "music");
        device = VitaIoDevice::ux0;
        break;
    }
    case VitaIoDevice::photo0: { // Redirect photo0: to ux0:picture
        relative_path = device::remove_device_from_path(relative_path, device, "picture");
        device = VitaIoDevice::ux0;
        break;
    }
    case VitaIoDevice::memory: { // Redirect memory: (RAM work directory) to ux0:data/memory
        relative_path = device::remove_device_from_path(relative_path, device, "data/memory");
        device = VitaIoDevice::ux0;
        break;
    }
    case VitaIoDevice::video0: { // Redirect video0: to ux0:video
        relative_path = device::remove_device_from_path(relative_path, device, "video");
        device = VitaIoDevice::ux0;
        break;
    }

    case VitaIoDevice::host0:
    case VitaIoDevice::gro0:
    case VitaIoDevice::grw0:
    case VitaIoDevice::imc0:
    case VitaIoDevice::os0:
    case VitaIoDevice::pd0:
    case VitaIoDevice::sa0:
    case VitaIoDevice::sd0:
    case VitaIoDevice::tm0:
    case VitaIoDevice::ud0:
    case VitaIoDevice::uma0:
    case VitaIoDevice::ur0:
    case VitaIoDevice::ux0:
    case VitaIoDevice::vd0:
    case VitaIoDevice::vs0:
    case VitaIoDevice::xmc0: {
        relative_path = device::remove_device_from_path(relative_path, device);
        break;
    }
    case VitaIoDevice::tty0:
    case VitaIoDevice::tty1:
    case VitaIoDevice::tty2:
    case VitaIoDevice::tty3: {
        return std::string{};
    }
    default: {
        LOG_CRITICAL_IF(relative_path.contains(':'), "Unknown device with path {} used. Report this to the developers!", relative_path);
        return std::string{};
    }
    }

    // If the path is empty, the request is the device itself
    if (relative_path.empty())
        return std::string{};

    if (relative_path.front() == '/' || relative_path.front() == '\\')
        relative_path.erase(0, 1);

    return relative_path;
}

fs::path expand_path(IOState &io, const char *path, const fs::path &vita_fs_path) {
    auto device = device_of(io, path);

    const auto translated_path = translate_path(path, device, io.device_paths);
    const auto system_path = device::construct_emulated_path(device, translated_path, vita_fs_path, io.redirect_stdio);
    const auto over = laid_over(io, system_path);
    return over.empty() ? system_path.string() : over.string();
}

template <typename Map, typename Value>
static SceUID insert_io_fd(IOState &io, Map &entries, Value &&value) {
    const std::lock_guard<std::mutex> lock(io.file_mutex);
    const SceUID fd = io.next_fd++;
    entries.emplace(fd, std::forward<Value>(value));
    return fd;
}

// What the calls for files answer to a descriptor that is none of a file. Not under the lock of the tables.
static int not_a_file_result(const IOState &io, const SceUID fd) {
    const std::lock_guard<std::mutex> lock(io.file_mutex);
    return io.dir_entries.contains(fd) ? SCE_ERROR_ERRNO_EISDIR : SCE_ERROR_ERRNO_EBADF;
}

// The open file behind a descriptor, null when there is none. Kept alive by the caller, not by the table.
static std::shared_ptr<FileStream> stream_of(const IOState &io, const SceUID fd) {
    const std::lock_guard<std::mutex> lock(io.file_mutex);
    const auto file = io.std_files.find(fd);
    return file == io.std_files.end() ? nullptr : file->second.get_stream();
}

SceUID open_file(IOState &io, const char *path, const int flags, const fs::path &vita_fs_path, const char *export_name, const bool make_folders) try {
    auto device = device_of(io, path);
    auto device_for_icase = device;
    if (device == VitaIoDevice::_INVALID) {
        LOG_ERROR("Cannot find device for path: {}", path);
        return IO_ERROR(no_device_result(path));
    }

    if ((device == VitaIoDevice::tty0) || (device == VitaIoDevice::tty1) || (device == VitaIoDevice::tty2) || (device == VitaIoDevice::tty3)) {
        assert(flags >= 0);

        auto tty_type = TTY_UNKNOWN;
        if (flags & SCE_O_RDONLY)
            tty_type |= TTY_IN;
        if (flags & SCE_O_WRONLY)
            tty_type |= TTY_OUT;

        const SceUID fd = insert_io_fd(io, io.tty_files, tty_type);

        LOG_TRACE_IF(log_file_op, "{}: Opening terminal {}:", export_name, device);
        return fd;
    }

    const bool of_the_game = device == VitaIoDevice::app0; // the translation names the drive it lies on
    const auto translated_path = translate_path(path, device, io.device_paths);
    if (translated_path.empty()) {
        LOG_ERROR("Cannot translate path: {}", path);
        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
    }

    auto system_path = device::construct_emulated_path(device, translated_path, vita_fs_path, io.redirect_stdio);
    if (const auto over = flags & SCE_O_WRONLY ? fs::path{} : laid_over(io, system_path); !over.empty())
        system_path = over;
    else if (!of_the_game) // its files are found by the index below
        system_path = path_on_disk(io, system_path);
    boost::system::error_code unread; // a file that may not be looked at is answered as one that is not there
    const auto status = fs::status(system_path, unread);
    if (fs::exists(status) && (flags & SCE_O_CREAT) && (flags & SCE_O_EXCL)) {
        return IO_ERROR(SCE_ERROR_ERRNO_EEXIST);
    }
    if (fs::is_directory(status)) {
        LOG_ERROR("Cannot open directory: {}", system_path);
        return IO_ERROR(SCE_ERROR_ERRNO_EISDIR);
    }

    // the game itself lies on a drive that is only read
    if (of_the_game && (flags & SCE_O_WRONLY))
        return IO_ERROR(SCE_ERROR_ERRNO_EACCES);

    // Do not allow any new files if they do not have a write flag.
    if (!fs::exists(status)) {
        if (!(flags & SCE_O_CREAT)) {
            if (io.case_isens_find_enabled) {
                // Attempt a case-insensitive file search.
                const auto original_system_path = system_path;
                const auto cached_path = find_in_cache(io, string_utils::tolower(system_path.string()));
                if (!cached_path.empty()) {
                    system_path = cached_path;
                    LOG_TRACE("Found cached filepath at {}", system_path);
                } else {
                    const bool path_found = find_case_isens_path(io, device_for_icase, translated_path, system_path);
                    system_path = find_in_cache(io, string_utils::tolower(system_path.string()));
                    if (!system_path.empty() && path_found) {
                        LOG_TRACE("Found file on case-sensitive filesystem at {}", system_path);
                    } else {
                        LOG_ERROR("Missing file at {} (target path: {})", original_system_path, path);
                        LAB_IO("open: no file {}", path);
                        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
                    }
                }
            } else {
                LOG_ERROR("Missing file at {} (target path: {})", system_path, path);
                LAB_IO("open: no file {}", path);
                return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
            }
        } else {
            if (!fs_utils::is_there(system_path.parent_path())) {
                // Only the folders a console has from the start are made for the game, the ones of its own it makes itself.
                if (!make_folders && !lies_in_a_system_folder(path))
                    return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
                fs::create_directories(system_path.parent_path(), unread);
            }
            fs::ofstream file(system_path);
        }
    }

    const auto normalized_path = device::construct_normalized_path(device, translated_path);

    FileStats f{ path, normalized_path, system_path, flags };
    if (!f.get_file_pointer()) {
        LOG_ERROR("Cannot open host file: {}", system_path);
        return IO_ERROR(SCE_ERROR_ERRNO_EACCES);
    }

    // fopen modes handle non-append O_TRUNC. Append+truncate needs a post-open
    // truncate so the stream retains append-on-write behavior.
    if ((flags & SCE_O_WRONLY) && (flags & SCE_O_APPEND) && (flags & SCE_O_TRUNC) && f.truncate(0) != 0) {
        LOG_ERROR("Cannot truncate host file: {}", system_path);
        return IO_ERROR_UNK();
    }

    const SceUID fd = insert_io_fd(io, io.std_files, std::move(f));

    LOG_TRACE_IF(log_file_op, "{}: Opening file {} ({}), fd: {}", export_name, path, normalized_path, log_hex(fd));
    return fd;
} catch (const fs::filesystem_error &error) {
    LOG_ERROR("Host filesystem error opening {}: {}", path, error.what());
    return io_error_impl(filesystem_error_result(error), export_name, "open_file");
}

int read_file_at(void *data, IOState &io, const SceUID fd, const SceSize size, const SceOff offset, const char *export_name) {
    // B046: the buffer is guest input; never assert on it (a debug build aborted LittleBigPlanet PCSA00549).
    // Provisional: the firmware's code for an unusable buffer is not recovered; EINVAL matches sceIoReadAsync.
    if (!data && size)
        return IO_ERROR(SCE_ERROR_ERRNO_EINVAL);
    if (fd < 0)
        return IO_ERROR(SCE_ERROR_ERRNO_EBADF);

    const auto stream = stream_of(io, fd);
    if (!stream)
        return IO_ERROR(not_a_file_result(io, fd));
    if (!stream->can_read())
        return IO_ERROR(SCE_ERROR_ERRNO_EACCES);
    if (offset < 0)
        return IO_ERROR(SCE_ERROR_ERRNO_EINVAL);

    const std::lock_guard<std::mutex> lock(stream->use);
    const auto read = stream->read_at(data, size, offset);
    if (read < 0)
        return IO_ERROR(stream->get() ? SCE_ERROR_ERRNO_EINVAL : SCE_ERROR_ERRNO_EBADF);
    return static_cast<int>(read);
}

int write_file_at(const SceUID fd, const void *data, const SceSize size, const SceOff offset, IOState &io, const char *export_name) {
    // B046: the buffer is guest input; never assert on it (a debug build aborted LittleBigPlanet PCSA00549).
    // Provisional: the firmware's code for an unusable buffer is not recovered; EINVAL matches sceIoReadAsync.
    if (!data && size)
        return IO_ERROR(SCE_ERROR_ERRNO_EINVAL);
    if (fd < 0)
        return IO_ERROR(SCE_ERROR_ERRNO_EBADF);

    const auto stream = stream_of(io, fd);
    if (!stream)
        return IO_ERROR(not_a_file_result(io, fd));
    if (!stream->can_write())
        return IO_ERROR(SCE_ERROR_ERRNO_EACCES);

    const std::lock_guard<std::mutex> lock(stream->use);
    const SceOff previous = stream->tell();
    if (previous < 0)
        return static_cast<int>(previous);
    if (!stream->seek(offset, SCE_SEEK_SET))
        return IO_ERROR(SCE_ERROR_ERRNO_EINVAL);

    const auto written = stream->write_here(data, size);
    stream->seek(previous, SCE_SEEK_SET);
    return static_cast<int>(written);
}

int read_file(void *data, IOState &io, const SceUID fd, const SceSize size, const char *export_name) {
    // B046: the buffer is guest input; never assert on it (a debug build aborted LittleBigPlanet PCSA00549).
    // Provisional: the firmware's code for an unusable buffer is not recovered; EINVAL matches sceIoReadAsync.
    if (!data && size)
        return IO_ERROR(SCE_ERROR_ERRNO_EINVAL);

    if (const auto stream = stream_of(io, fd)) {
        if (!stream->can_read())
            return IO_ERROR(SCE_ERROR_ERRNO_EACCES);
        const std::lock_guard<std::mutex> lock(stream->use);
        const auto read = stream->read(data, 1, size);
        if (read < 0)
            return IO_ERROR(stream->get() ? SCE_ERROR_ERRNO_EINVAL : SCE_ERROR_ERRNO_EBADF);
        LOG_TRACE_IF(log_file_op && log_file_read, "{}: Reading {} bytes of fd {}", export_name, read, log_hex(fd));
        return static_cast<int>(read);
    }

    std::unique_lock<std::mutex> lock(io.file_mutex);
    const auto tty_file = io.tty_files.find(fd);
    if (tty_file != io.tty_files.end()) {
        const auto tty_type = tty_file->second;
        lock.unlock();
        if (tty_type == TTY_IN) {
            std::cin.read(static_cast<char *>(data), size);
            LOG_TRACE_IF(log_file_op && log_file_read, "{}: Reading terminal fd: {}, size: {}", export_name, log_hex(fd), size);
            return size;
        }
        return IO_ERROR_UNK();
    }
    lock.unlock();

    return IO_ERROR(not_a_file_result(io, fd));
}

int write_file(SceUID fd, const void *data, const SceSize size, const IOState &io, const char *export_name) {
    // B046: the buffer is guest input; never assert on it (a debug build aborted LittleBigPlanet PCSA00549).
    // Provisional: the firmware's code for an unusable buffer is not recovered; EINVAL matches sceIoReadAsync.
    if (!data && size)
        return IO_ERROR(SCE_ERROR_ERRNO_EINVAL);

    if (fd < 0) {
        LOG_WARN("Error writing fd: {}, size: {}", log_hex(fd), size);
        return IO_ERROR(SCE_ERROR_ERRNO_EBADF);
    }

    std::unique_lock<std::mutex> lock(io.file_mutex);
    const auto tty_file = io.tty_files.find(fd);
    if (tty_file != io.tty_files.end()) {
        const auto tty_type = tty_file->second;
        lock.unlock();
        if (tty_type & TTY_OUT) {
            std::string s(static_cast<char const *>(data), size);

            // trim newline
            if (io.redirect_stdio) {
                std::cout << s;
            } else {
                if (!s.empty() && s.back() == '\n')
                    s.pop_back();
                // Always log it. This is the guest telling us what went wrong in its own words
                if (!s.empty()) {
                    LOG_INFO("*** TTY: {}", s);
                    LAB_IO("says: {}", s);
                }
            }

            return size;
        }
        return IO_ERROR_UNK();
    }

    const auto file = io.std_files.find(fd);
    if (file == io.std_files.end())
        return IO_ERROR(io.dir_entries.contains(fd) ? SCE_ERROR_ERRNO_EISDIR : SCE_ERROR_ERRNO_EBADF);

    const auto stream = file->second.get_stream();
    lock.unlock();

    if (stream->can_write()) {
        const std::lock_guard<std::mutex> use(stream->use);
        const auto written = stream->write(data, 1, size);
        LOG_TRACE_IF(log_file_op, "{}: Writing to fd: {}, size: {}", export_name, log_hex(fd), size);
        return static_cast<int>(written);
    }

    return IO_ERROR(SCE_ERROR_ERRNO_EACCES);
}

int truncate_file(const SceUID fd, unsigned long long length, const IOState &io, const char *export_name) {
    if (fd < 0)
        return IO_ERROR(SCE_ERROR_ERRNO_EBADF);

    const auto stream = stream_of(io, fd);
    if (!stream)
        return IO_ERROR(SCE_ERROR_ERRNO_EBADF);
    const std::lock_guard<std::mutex> lock(stream->use);
    auto trunc = stream->truncate(length);
    LOG_TRACE_IF(log_file_op, "{}: Truncating fd: {}, to size: {}", export_name, log_hex(fd), length);
    return trunc;
}

SceOff seek_file(const SceUID fd, const SceOff offset, const SceIoSeekMode whence, IOState &io, const char *export_name) {
    if (!(whence == SCE_SEEK_SET || whence == SCE_SEEK_CUR || whence == SCE_SEEK_END))
        return IO_ERROR(SCE_ERROR_ERRNO_EINVAL);

    if (fd < 0)
        return IO_ERROR(SCE_ERROR_ERRNO_EBADF);

    const auto stream = stream_of(io, fd);
    if (!stream)
        return IO_ERROR(SCE_ERROR_ERRNO_EBADF);
    const std::lock_guard<std::mutex> lock(stream->use);
    if (!stream->seek(offset, whence))
        return IO_ERROR(SCE_ERROR_ERRNO_EINVAL);

    const auto log_mode = [](const SceIoSeekMode whence) -> const char * {
        switch (whence) {
            STR_CASE(SCE_SEEK_SET);
            STR_CASE(SCE_SEEK_CUR);
            STR_CASE(SCE_SEEK_END);
        default:
            return "INVALID";
        }
    };

    LOG_TRACE_IF(log_file_op && log_file_seek, "{}: Seeking fd: {}, offset: {}, whence: {}", export_name, log_hex(fd), log_hex(offset), log_mode(whence));
    return stream->tell();
}

SceOff tell_file(IOState &io, const SceUID fd, const char *export_name) {
    if (fd < 0)
        return IO_ERROR(SCE_ERROR_ERRNO_EBADF);

    const auto stream = stream_of(io, fd);
    if (!stream)
        return IO_ERROR(SCE_ERROR_ERRNO_EBADF);

    const std::lock_guard<std::mutex> lock(stream->use);
    return stream->tell();
}

// Where the file of a path, or of a descriptor when there is one, lies on the host
static int find_host_file(IOState &io, const char *file, const SceUID fd, const fs::path &vita_fs_path, const char *export_name, fs::path &file_path, unsigned int *file_mode) {
    if (fd == invalid_fd) {
        auto device = device_of(io, file);
        auto device_for_icase = device;
        if (device == VitaIoDevice::_INVALID) {
            LOG_ERROR("Cannot find device for path: {}", file);
            return IO_ERROR(no_device_result(file));
        }

        const auto translated_path = translate_path(file, device, io.device_paths);
        file_path = device::construct_emulated_path(device, translated_path, vita_fs_path, io.redirect_stdio);
        if (const auto over = laid_over(io, file_path); !over.empty())
            file_path = over;
        else if (device_for_icase != VitaIoDevice::app0)
            file_path = path_on_disk(io, file_path);

        if (!fs_utils::is_there(file_path)) {
            if (io.case_isens_find_enabled) {
                // Attempt a case-insensitive file search.
                const auto original_file_path = file_path;
                const auto cached_path = find_in_cache(io, string_utils::tolower(file_path.string()));
                if (!cached_path.empty()) {
                    file_path = cached_path;
                    LOG_TRACE("Found cached filepath at {}", file_path);
                } else {
                    const bool path_found = find_case_isens_path(io, device_for_icase, translated_path, file_path);
                    file_path = find_in_cache(io, string_utils::tolower(file_path.string()));
                    if (!file_path.empty() && path_found) {
                        LOG_TRACE("Found file on case-sensitive filesystem at {}", file_path);
                    } else {
                        LOG_ERROR("Missing file at {} (target path: {})", original_file_path, file);
                        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
                    }
                }
            } else {
                LOG_ERROR("Missing file at {} (target path: {})", file_path, file);
                return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
            }
        }
        LOG_TRACE_IF(log_file_op && log_file_stat, "{}: Statting file: {} ({})", export_name, file, device::construct_normalized_path(device, translated_path));
    } else { // We have previously opened and defined the location
        {
            const std::lock_guard<std::mutex> lock(io.file_mutex);
            const auto fd_file = io.std_files.find(fd);
            if (fd_file == io.std_files.end())
                return IO_ERROR(SCE_ERROR_ERRNO_EBADF);

            file_path = fd_file->second.get_system_location();
            if (file_mode)
                *file_mode = fd_file->second.get_file_mode();
        }
        LOG_TRACE_IF(log_file_op && log_file_stat, "{}: Statting fd: {}", export_name, log_hex(fd));
    }
    return 0;
}

int stat_file(IOState &io, const char *file, SceIoStat *statp, const fs::path &vita_fs_path, const char *export_name, const SceUID fd) try {
    assert(statp != nullptr);

    memset(statp, '\0', sizeof(SceIoStat));

    fs::path file_path;
    if (const int error = find_host_file(io, file, fd, vita_fs_path, export_name, file_path, nullptr); error < 0)
        return error;

    std::uint64_t last_access_time_ticks;
    std::uint64_t creation_time_ticks;
    std::uint64_t last_modification_time_ticks;

#ifdef _WIN32
    struct _stati64 sb;
    if (_wstati64(file_path.generic_path().wstring().c_str(), &sb) < 0)
        return IO_ERROR_UNK();
#else
    struct stat64 sb;
    if (stat64(file_path.generic_path().string().c_str(), &sb) < 0)
        return IO_ERROR_UNK();
#endif

    last_access_time_ticks = RTC_OFFSET + (uint64_t)sb.st_atime * VITA_CLOCKS_PER_SEC;
    creation_time_ticks = RTC_OFFSET + (uint64_t)sb.st_ctime * VITA_CLOCKS_PER_SEC;
    last_modification_time_ticks = RTC_OFFSET + (uint64_t)sb.st_mtime * VITA_CLOCKS_PER_SEC;

#ifndef _WIN32
#undef st_atime
#undef st_mtime
#undef st_ctime
#endif

    // Measured on the console: 2186 for a file and 1186 for a folder, without the writing 2104 for what belongs to the game.
    // The attributes stay zero.
    std::string opened;
    if (fd != invalid_fd) {
        const std::lock_guard<std::mutex> lock(io.file_mutex);
        if (const auto it = io.std_files.find(fd); it != io.std_files.end())
            opened = it->second.get_vita_loc();
    }
    const bool of_the_game = device::get_device(fd == invalid_fd ? file : opened.c_str()) == VitaIoDevice::app0;
    statp->st_mode = SCE_S_IRUSR | SCE_S_IROTH;
    if (!of_the_game)
        statp->st_mode |= SCE_S_IWUSR | SCE_S_IWOTH;

    if ((sb.st_mode & S_IFMT) == S_IFREG) {
        statp->st_size = sb.st_size;
        statp->st_mode |= SCE_S_IFREG;
    }
    if ((sb.st_mode & S_IFMT) == S_IFDIR)
        statp->st_mode |= SCE_S_IFDIR;

    __RtcTicksToPspTime(&statp->st_atime, last_access_time_ticks);
    __RtcTicksToPspTime(&statp->st_mtime, last_modification_time_ticks);
    __RtcTicksToPspTime(&statp->st_ctime, creation_time_ticks);

    return 0;
} catch (const fs::filesystem_error &error) {
    LOG_ERROR("Host filesystem error stating {}: {}", file ? file : "<file descriptor>", error.what());
    return io_error_impl(filesystem_error_result(error), export_name, "stat_file");
}

int stat_file_by_fd(IOState &io, const SceUID fd, SceIoStat *statp, const fs::path &vita_fs_path, const char *export_name) {
    assert(statp != nullptr);
    memset(statp, '\0', sizeof(SceIoStat));
    if (fd < 0)
        return IO_ERROR(SCE_ERROR_ERRNO_EBADF);
    return stat_file(io, nullptr, statp, vita_fs_path, export_name, fd);
}

int change_stat(IOState &io, const char *file, const SceIoStat *stat, const uint32_t what, const fs::path &vita_fs_path, const char *export_name, const SceUID fd) try {
    if (!stat || (fd == invalid_fd && !file))
        return IO_ERROR(SCE_ERROR_ERRNO_EINVAL);
    // the game itself lies on a read-only drive
    if (file && device::get_device(file) == VitaIoDevice::app0)
        return IO_ERROR(SCE_ERROR_ERRNO_EROFS);

    fs::path file_path;
    if (const int error = find_host_file(io, file, fd, vita_fs_path, export_name, file_path, nullptr); error < 0)
        return error;

    if ((what & SCE_CST_SIZE) && fs_utils::is_file(file_path)) {
        boost::system::error_code refused;
        fs::resize_file(file_path, static_cast<uint64_t>(std::max<SceOff>(stat->st_size, 0)), refused);
        if (refused)
            return IO_ERROR(SCE_ERROR_ERRNO_EACCES);
    }

    // the time of creation cannot be set on the host
    if (what & (SCE_CST_AT | SCE_CST_MT)) {
        const auto seconds = [](const SceDateTime &time) {
            return (static_cast<int64_t>(__RtcPspTimeToTicks(&time)) - static_cast<int64_t>(RTC_OFFSET)) / static_cast<int64_t>(VITA_CLOCKS_PER_SEC);
        };
#ifdef _WIN32
        if (what & SCE_CST_MT)
            fs::last_write_time(file_path, static_cast<std::time_t>(seconds(stat->st_mtime)));
#else
        timespec times[2]{ { .tv_sec = 0, .tv_nsec = UTIME_OMIT }, { .tv_sec = 0, .tv_nsec = UTIME_OMIT } };
        if (what & SCE_CST_AT)
            times[0] = { .tv_sec = static_cast<time_t>(seconds(stat->st_atime)), .tv_nsec = 0 };
        if (what & SCE_CST_MT)
            times[1] = { .tv_sec = static_cast<time_t>(seconds(stat->st_mtime)), .tv_nsec = 0 };
        // storage that keeps no times is no reason to fail the game
        if (utimensat(AT_FDCWD, file_path.c_str(), times, 0) != 0)
            LOG_WARN("Cannot set the times of {}", file_path);
#endif
    }
    return 0;
} catch (const fs::filesystem_error &error) {
    LOG_ERROR("Host filesystem error changing {}: {}", file ? file : "<file descriptor>", error.what());
    return io_error_impl(filesystem_error_result(error), export_name, "change_stat");
}

int sync_device(IOState &io, const char *device, const char *export_name) {
    if (!device || device::get_device(device) == VitaIoDevice::_INVALID)
        return IO_ERROR(no_device_result(device));
    std::vector<std::shared_ptr<FileStream>> streams;
    {
        const std::lock_guard<std::mutex> lock(io.file_mutex);
        for (const auto &[fd, file] : io.std_files) {
            if (file.can_write_file())
                streams.push_back(file.get_stream());
        }
    }
    bool stored = true;
    for (const auto &stream : streams)
        stored &= stream->store();
    return stored ? 0 : IO_ERROR(SCE_ERROR_ERRNO_ENOSPC);
}

int close_file(IOState &io, const SceUID fd, const char *export_name) {
    if (fd < 0)
        return IO_ERROR(SCE_ERROR_ERRNO_EBADF);

    LOG_TRACE_IF(log_file_op, "{}: Closing file fd: {}", export_name, log_hex(fd));

    bool found = false;
    // the last bytes go to the storage when the stream closes, which is not for the table's lock either
    std::shared_ptr<FileStream> stream;
    {
        const std::lock_guard<std::mutex> lock(io.file_mutex);
        found = io.tty_files.erase(fd) != 0;
        if (const auto file = io.std_files.find(fd); file != io.std_files.end()) {
            found = true;
            stream = file->second.get_stream();
            io.std_files.erase(file);
        }
    }
    if (!found)
        return IO_ERROR(not_a_file_result(io, fd));
    // what was written may still wait in memory: a full storage shows only now, and the game has to hear of it
    if (stream && stream->can_write() && !stream->store()) {
        LOG_ERROR("{}: the storage did not take the last bytes of fd {}", export_name, log_hex(fd));
        return IO_ERROR(SCE_ERROR_ERRNO_ENOSPC);
    }

    return 0;
}

int remove_file(IOState &io, const char *file, const fs::path &vita_fs_path, const char *export_name) {
    auto device = device_of(io, file);
    if (device == VitaIoDevice::_INVALID) {
        LOG_ERROR("Cannot find device for path: {}", file);
        return IO_ERROR(no_device_result(file));
    }

    const auto translated_path = translate_path(file, device, io.device_paths);
    if (translated_path.empty()) {
        LOG_ERROR("Cannot translate path: {}", translated_path);
        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
    }

    const auto emulated_path = path_on_disk(io, device::construct_emulated_path(device, translated_path, vita_fs_path, io.redirect_stdio));
    if (fs_utils::is_folder(emulated_path)) // sceIoRmdir is for these
        return IO_ERROR(SCE_ERROR_ERRNO_EISDIR);
    if (!fs_utils::is_there(emulated_path)) {
        LOG_ERROR("File does not exist at path: {} (target path: {})", emulated_path, file);
    }

    LOG_TRACE_IF(log_file_op, "{}: Removing file {} ({})", export_name, file, device::construct_normalized_path(device, translated_path));

    boost::system::error_code error_code{};
    auto res = fs::detail::remove(emulated_path, &error_code);

    if (!(res && !(error_code.value()))) {
        LOG_ERROR("Cannot remove file: {} ({})", file, device::construct_normalized_path(device, translated_path));
        LOG_ERROR("Error code: {} ({})", error_code.value(), error_code.message());
        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
    }

    return 0;
}

int rename(IOState &io, const char *old_name, const char *new_name, const fs::path &vita_fs_path, const char *export_name) {
    auto device = device_of(io, old_name);
    if (device == VitaIoDevice::_INVALID) {
        LOG_ERROR("Cannot find device for path: {}", old_name);
        return IO_ERROR(no_device_result(old_name));
    }

    const auto translated_old_path = translate_path(old_name, device, io.device_paths);
    if (translated_old_path.empty()) {
        LOG_ERROR("Cannot translate path: {}", translated_old_path);
        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
    }

    // the new name has its own device: `device` is already where the old one leads ("savedata0:" to "ux0:")
    auto new_device = device_of(io, new_name);
    if (new_device == VitaIoDevice::_INVALID) {
        LOG_ERROR("Cannot find device for path: {}", new_name);
        return IO_ERROR(no_device_result(new_name));
    }
    const auto translated_new_path = translate_path(new_name, new_device, io.device_paths);
    if (translated_new_path.empty()) {
        LOG_ERROR("Cannot translate path: {}", translated_new_path);
        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
    }

    const auto emulated_old_path = path_on_disk(io, device::construct_emulated_path(device, translated_old_path, vita_fs_path, io.redirect_stdio));
    if (!fs_utils::is_there(emulated_old_path)) {
        LOG_ERROR("File does not exist at path: {} (target path: {})", emulated_old_path, old_name);
        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
    }

    auto emulated_new_path = device::construct_emulated_path(new_device, translated_new_path, vita_fs_path, io.redirect_stdio);

    // the console does not write over what is there; only the letters of the name may change
    boost::system::error_code same_error{};
    if (const auto there = path_on_disk(io, emulated_new_path); there != emulated_old_path)
        emulated_new_path = there;
    if (fs_utils::is_there(emulated_new_path) && !fs::equivalent(emulated_old_path, emulated_new_path, same_error))
        return IO_ERROR(SCE_ERROR_ERRNO_EEXIST);

    LOG_TRACE_IF(log_file_op, "{}: Renaming file {} to {} ({} to {})", export_name, old_name, new_name, emulated_old_path, emulated_new_path);

    boost::system::error_code error_code{};
    fs::rename(emulated_old_path, emulated_new_path, error_code);

    if (error_code.value()) {
        LOG_ERROR("Cannot rename file: {} to {} ({} to {})", old_name, new_name, emulated_old_path, emulated_new_path);
        LOG_ERROR("Error code: {} ({})", error_code.value(), error_code.message());
        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
    }

    return 0;
}

SceUID open_dir(IOState &io, const char *path, const fs::path &vita_fs_path, const char *export_name) {
    auto device = device_of(io, path);
    auto device_for_icase = device;
    if (device == VitaIoDevice::_INVALID)
        return IO_ERROR(no_device_result(path));
    const auto translated_path = translate_path(path, device, io.device_paths);

    auto named_path = device::construct_emulated_path(device, translated_path, vita_fs_path, io.redirect_stdio);
    // a folder of the game goes on with what the overlay adds to it, one only the overlay has is opened there
    auto added = io.overlay ? io.overlay->added_to(named_path) : nullptr;
    if (const auto over = laid_over(io, named_path); !over.empty())
        named_path = over;
    else if (device_for_icase != VitaIoDevice::app0)
        named_path = path_on_disk(io, named_path);
    if (fs_utils::is_file(named_path))
        return IO_ERROR(SCE_ERROR_ERRNO_ENOTDIR);
    auto dir_path = named_path / "";
    if (!fs_utils::is_there(dir_path)) {
        if (io.case_isens_find_enabled) {
            // Attempt a case-insensitive file search.
            const auto original_dir_path = dir_path;
            const auto cached_path = find_in_cache(io, string_utils::tolower(dir_path.string()));
            if (!cached_path.empty()) {
                dir_path = cached_path;
                LOG_TRACE("Found cached directory path at {}", dir_path);
            } else {
                const bool path_found = find_case_isens_path(io, device_for_icase, translated_path, dir_path);
                dir_path = find_in_cache(io, string_utils::tolower(dir_path.string().substr(0, dir_path.string().size() - 1)));
                if (!dir_path.empty() && path_found) {
                    LOG_TRACE("Found directory on case-sensitive filesystem at {}", dir_path);
                } else {
                    LOG_ERROR("Directory does not exist at {} (target path: {})", original_dir_path, path);
                    return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
                }
            }
        } else {
            LOG_ERROR("Directory does not exist at: {} (target path: {})", dir_path, path);
            return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
        }
    }

    const DirPtr opened = create_shared_dir(dir_path);
    if (!opened) {
        LOG_ERROR("Failed to open directory at: {} (target path: {})", dir_path, path);
        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
    }

    if (added) {
        std::unordered_set<std::string> own;
        boost::system::error_code error;
        for (fs::directory_iterator entry(dir_path, error), end; !error && entry != end; entry.increment(error))
            own.insert(string_utils::tolower(entry->path().filename().string()));
        auto names = std::make_shared<std::vector<std::string>>(*added);
        std::erase_if(*names, [&](const std::string &name) { return own.contains(string_utils::tolower(name)); });
        added = std::move(names);
    }

    const auto normalized = device::construct_normalized_path(device, translated_path);
    const DirStats d{ path, normalized, dir_path, opened, std::move(added) };
    const SceUID fd = insert_io_fd(io, io.dir_entries, d);

    LOG_TRACE_IF(log_file_op, "{}: Opening dir {} ({}), fd: {}", export_name, path, normalized, log_hex(fd));

    return fd;
}

SceUID read_dir(IOState &io, const SceUID fd, SceIoDirent *dent, const fs::path &vita_fs_path, const char *export_name) {
    assert(dent != nullptr);

    memset(dent->d_name, '\0', sizeof(dent->d_name));

    std::unique_lock<std::mutex> lock(io.file_mutex);
    const auto dir = io.dir_entries.find(fd);

    if (dir != io.dir_entries.end()) {
        // Refuse any fd that is not explicitly a directory
        if (!dir->second.is_directory())
            return IO_ERROR(SCE_ERROR_ERRNO_EBADF);

        const DirStats entry = dir->second;
        lock.unlock();

        const auto name = entry.next_name();
        if (!name)
            return 0;

        const std::string &d_name_utf8 = *name;
        strncpy(dent->d_name, d_name_utf8.c_str(), sizeof(dent->d_name));

        const auto cur_path = entry.get_system_location() / d_name_utf8;
        if (!(cur_path.filename_is_dot() || cur_path.filename_is_dot_dot())) {
            const auto file_path = std::string(entry.get_vita_loc()) + '/' + d_name_utf8;

            LOG_TRACE_IF(log_file_op, "{}: Reading entry {} of fd: {}", export_name, file_path, log_hex(fd));
            if (stat_file(io, file_path.c_str(), &dent->d_stat, vita_fs_path, export_name) < 0)
                return IO_ERROR(SCE_ERROR_ERRNO_EBADF);
            else
                return 1; // move to the next file
        }
        return read_dir(io, fd, dent, vita_fs_path, export_name);
    }

    return IO_ERROR(SCE_ERROR_ERRNO_EBADF);
}

int create_dir(IOState &io, const char *dir, int mode, const fs::path &vita_fs_path, const char *export_name, const bool recursive) {
    auto device = device_of(io, dir);
    if (device == VitaIoDevice::_INVALID)
        return IO_ERROR(no_device_result(dir));
    const auto translated_path = translate_path(dir, device, io.device_paths);
    if (translated_path.empty()) {
        LOG_ERROR("Failed to translate path: {}", dir);
        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
    }

    const auto emulated_path = path_on_disk(io, device::construct_emulated_path(device, translated_path, vita_fs_path, io.redirect_stdio));
    boost::system::error_code refused;
    if (recursive)
        return fs::create_directories(emulated_path, refused);
    if (fs_utils::is_there(emulated_path))
        return IO_ERROR(SCE_ERROR_ERRNO_EEXIST);

    const auto parent_path = fs::path(emulated_path).remove_trailing_separator().parent_path();
    if (!fs_utils::is_there(parent_path)) // Vita cannot recursively create directories
        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);

    LOG_TRACE_IF(log_file_op, "{}: Creating new dir {} ({})", export_name, dir, device::construct_normalized_path(device, translated_path));

    if (!fs::create_directory(emulated_path, refused)) {
        LOG_ERROR("Failed to create directory at {} (target path: {})", emulated_path, dir);
        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
    }

    return 0;
}

int close_dir(IOState &io, const SceUID fd, const char *export_name) {
    if (fd < 0)
        return IO_ERROR(SCE_ERROR_ERRNO_EBADF);

    const std::lock_guard<std::mutex> lock(io.file_mutex);
    const auto erased_entries = io.dir_entries.erase(fd);

    LOG_TRACE_IF(log_file_op, "{}: Closing dir fd: {}", export_name, log_hex(fd));

    if (erased_entries == 0)
        return IO_ERROR(SCE_ERROR_ERRNO_EBADF);

    return 0;
}

int remove_dir(IOState &io, const char *dir, const fs::path &vita_fs_path, const char *export_name, const bool with_contents) {
    auto device = device_of(io, dir);
    if (device == VitaIoDevice::_INVALID) {
        LOG_ERROR("Cannot find device for path: {}", dir);
        return IO_ERROR(no_device_result(dir));
    }

    const auto translated_path = translate_path(dir, device, io.device_paths);
    if (translated_path.empty()) {
        LOG_ERROR("Cannot translate path: {}", dir);
        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
    }

    LOG_TRACE_IF(log_file_op, "{}: Removing dir {} ({})", export_name, dir, device::construct_normalized_path(device, translated_path));

    const auto emulated_path = path_on_disk(io, device::construct_emulated_path(device, translated_path, vita_fs_path, io.redirect_stdio));
    if (!with_contents) {
        if (fs_utils::is_there(emulated_path) && !fs_utils::is_folder(emulated_path))
            return IO_ERROR(SCE_ERROR_ERRNO_ENOTDIR);
        boost::system::error_code error_code{};
        if (fs_utils::is_folder(emulated_path) && !fs::is_empty(emulated_path, error_code) && !error_code)
            return IO_ERROR(SCE_ERROR_ERRNO_ENOTEMPTY);
    }

    boost::system::error_code refused;
    if (const auto removed = fs::remove_all(emulated_path, refused); refused || removed == 0) {
        LOG_ERROR("Cannot remove dir: {} ({})", dir, device::construct_normalized_path(device, translated_path));
        return IO_ERROR(SCE_ERROR_ERRNO_ENOENT);
    }

    return 0;
}

static std::string standardize_path(std::string_view path) {
    // replace app0:... by app0:/...
    bool start_with_app0 = path.starts_with("app0:");
    if (start_with_app0 && path.size() >= 6 && path[5] != '/')
        return "app0:/" + std::string(path.substr(5));
    else
        return std::string(path);
}

// "app0:/data" holds "app0:/data/x", not "app0:/data2"
static bool covers(const std::string &folder, const std::string &path) {
    return !folder.empty() && path.starts_with(folder)
        && (path.size() == folder.size() || folder.back() == '/' || folder.back() == ':' || path[folder.size()] == '/');
}

SceUID create_overlay(IOState &io, SceFiosProcessOverlay *fios_overlay) {
    std::lock_guard<std::mutex> lock(io.overlay_mutex);

    FiosOverlay overlay{
        .id = io.next_overlay_id++,
        .type = fios_overlay->type,
        .order = fios_overlay->order,
        .process_id = fios_overlay->process_id,
        .dst = standardize_path(fios_overlay->dst),
        .src = standardize_path(fios_overlay->src)
    };

    // find location where to put it
    size_t overlay_index = 0;
    // lower order first and in case of equality, last one inserted first
    while (overlay_index < io.overlays.size() && io.overlays[overlay_index].order < overlay.order)
        overlay_index++;
    auto res = overlay.id;
    LAB_IO("overlay {}: order {} type {} '{}' -> '{}'", res, overlay.order, fmt::underlying(overlay.type), overlay.dst, overlay.src);
    io.overlays.insert(io.overlays.begin() + overlay_index, std::move(overlay));

    return res;
}

std::string resolve_path(IOState &io, const char *input, const SceUInt32 min_order, const SceUInt32 max_order) {
    std::lock_guard<std::mutex> lock(io.overlay_mutex);

    std::string curr_path = input;

    size_t overlay_idx = 0;
    while (overlay_idx < io.overlays.size() && io.overlays[overlay_idx].order < min_order)
        overlay_idx++;

    while (overlay_idx < io.overlays.size()) {
        const FiosOverlay &overlay = io.overlays[overlay_idx];
        overlay_idx++;

        if (overlay.order > max_order)
            break;

        if (!covers(overlay.dst, curr_path))
            continue;

        // replace dst with src
        curr_path = overlay.src + curr_path.substr(overlay.dst.size());
    }

    return curr_path;
}
