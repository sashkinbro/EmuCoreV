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

#include "interface.h"
#include "archive.h"

#include "module/load_module.h"

#include <cheat/functions.h>
#include <config/state.h>
#include <atomic>
#include <ctime>
#include <ctrl/state.h>
#include <dialog/state.h>
#include <display/functions.h>
#include <display/state.h>
#include <emuenv/state.h>
#include <io/functions.h>
#include <io/vfs.h>
#include <cpu/translate_ahead.h>
#include <kernel/state.h>
#include <mem/guest_layout.h>
#include <lang/state.h>
#include <packages/staged_install.h>
#include <packages/pkg.h>
#include <packages/sfo.h>
#include <packages/vci.h>
#include <renderer/state.h>
#include <renderer/texture_cache.h>

#include <miniz.h>
#include <pugixml.hpp>

#include <modules/module_parent.h>
#include <native_library_runtime.h>
#include <string>
#include <util/log.h>
#include <util/string_utils.h>
#include <util/vector_utils.h>
#include <util/vita_theme_utils.h>

#include <unordered_set>
#include <unordered_map>

#include <gdbstub/functions.h>
#include <stb_image_write.h>

#include "patch/patch.h"
#include "patch/title_fixes.h"
#include "patch/vitagrafix.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>
#include <cctype>
#include <chrono>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <regex>

typedef std::shared_ptr<mz_zip_archive> ZipPtr;

inline void delete_zip(mz_zip_archive *zip) {
    mz_zip_reader_end(zip);
    delete zip;
}

static size_t write_to_buffer(void *pOpaque, mz_uint64 file_ofs, const void *pBuf, size_t n) {
    vfs::FileBuffer *const buffer = static_cast<vfs::FileBuffer *>(pOpaque);
    assert(file_ofs == buffer->size());
    const uint8_t *const first = static_cast<const uint8_t *>(pBuf);
    const uint8_t *const last = &first[n];
    buffer->insert(buffer->end(), first, last);

    return n;
}

static const char *miniz_get_error(const ZipPtr &zip) {
    return mz_zip_get_error_string(mz_zip_get_last_error(zip.get()));
}

static std::string fallback_theme_root_name(const std::string &content_path) {
    std::string trimmed = content_path;
    while (!trimmed.empty() && ((trimmed.back() == '/') || (trimmed.back() == '\\')))
        trimmed.pop_back();

    if (trimmed.empty())
        return {};

    const auto separator = trimmed.find_last_of("/\\");
    return (separator == std::string::npos) ? trimmed : trimmed.substr(separator + 1);
}

static std::string normalize_archive_path(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    const bool rooted = !path.empty() && path.front() == '/';
    const bool trailing_separator = !path.empty() && path.back() == '/';
    std::vector<std::string> components;
    size_t start = 0;
    while (start <= path.size()) {
        const size_t separator = path.find('/', start);
        const size_t end = separator == std::string::npos ? path.size() : separator;
        const std::string component = path.substr(start, end - start);
        if (!component.empty() && component != ".")
            components.push_back(component);
        if (separator == std::string::npos)
            break;
        start = separator + 1;
    }

    std::string normalized = rooted ? "/" : "";
    for (const auto &component : components) {
        if (!normalized.empty() && normalized.back() != '/')
            normalized.push_back('/');
        normalized += component;
    }
    if (trailing_separator && !normalized.empty() && normalized.back() != '/')
        normalized.push_back('/');
    return normalized;
}

struct ArchiveContentPath {
    static constexpr mz_uint invalid_index = std::numeric_limits<mz_uint>::max();
    std::string path;
    mz_uint sfo_index = invalid_index;
    mz_uint theme_index = invalid_index;
};

static bool is_safe_archive_relative_path(const std::string &path) {
    if (path.empty())
        return true;

    const fs::path relative = fs_utils::utf8_to_path(path);
    if (relative.is_absolute() || relative.has_root_name() || relative.has_root_directory())
        return false;

    for (const auto &component : relative) {
        if (component == "..")
            return false;
    }
    return true;
}

static bool is_safe_install_component(const std::string &component) {
    return !component.empty() && component != "." && component != ".." &&
        component.find_first_of("/\\:") == std::string::npos && component.find('\0') == std::string::npos;
}

static std::optional<std::string> archive_content_root(const std::string &archive_entry, const std::string &metadata_path) {
    const std::string normalized_entry = normalize_archive_path(archive_entry);
    std::string folded_entry = normalized_entry;
    std::string folded_metadata = metadata_path;
    std::transform(folded_entry.begin(), folded_entry.end(), folded_entry.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(folded_metadata.begin(), folded_metadata.end(), folded_metadata.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (folded_entry == folded_metadata)
        return std::string{};

    const std::string suffix = "/" + folded_metadata;
    if (!folded_entry.ends_with(suffix))
        return std::nullopt;

    return normalized_entry.substr(0, normalized_entry.size() - metadata_path.size());
}

static std::string archive_path_identity(std::string path) {
    while (!path.empty() && path.back() == '/')
        path.pop_back();
    std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return path;
}

static bool is_vitamin_marker_path(const std::string &path) {
    const std::string normalized = archive_path_identity(normalize_archive_path(path));
    const std::string marker = "sce_module/steroid.suprx";
    if (normalized == marker)
        return true;
    return normalized.size() > marker.size() &&
        normalized.compare(normalized.size() - marker.size(), marker.size(), marker) == 0 &&
        normalized[normalized.size() - marker.size() - 1] == '/';
}

static bool is_nonpdrm(EmuEnvState &emuenv, const fs::path &output_path) {
    const auto app_license_path{ emuenv.vita_fs_path / "ux0/license" / emuenv.app_info.app_title_id / fmt::format("{}.rif", emuenv.app_info.app_content_id) };
    const auto is_patch_found_app_license = (emuenv.app_info.app_category == "gp") && fs::exists(app_license_path);
    if (fs::exists(output_path / "sce_sys/package/work.bin") || is_patch_found_app_license) {
        fs::path licpath = is_patch_found_app_license ? app_license_path : output_path / "sce_sys/package/work.bin";
        LOG_INFO("Decrypt layer: {}", output_path);
        if (!decrypt_install_nonpdrm(emuenv, licpath, output_path)) {
            LOG_ERROR("NoNpDrm installation failed, deleting data!");
            fs::remove_all(output_path);
            return false;
        }
        return true;
    }

    return false;
}

static bool set_content_path(EmuEnvState &emuenv, const bool is_theme, fs::path &dest_path) {
    if (!is_safe_install_component(emuenv.app_info.app_title_id)) {
        LOG_ERROR("param.sfo has an unsafe title ID '{}', not installing it", emuenv.app_info.app_title_id);
        return false;
    }

    const auto app_path = dest_path / "app" / emuenv.app_info.app_title_id;

    if (emuenv.app_info.app_category == "ac") {
        if (is_theme) {
            if (!is_safe_install_component(emuenv.app_info.app_content_id)) {
                LOG_ERROR("Content has an unsafe theme ID '{}', not installing it", emuenv.app_info.app_content_id);
                return false;
            }
            dest_path /= fs::path("theme") / emuenv.app_info.app_content_id;
            emuenv.app_info.app_title += " (Theme)";
        } else {
            if (emuenv.app_info.app_content_id.size() <= 20) {
                LOG_ERROR("DLC content ID is too short to contain a content folder");
                return false;
            }
            emuenv.app_info.app_content_id = emuenv.app_info.app_content_id.substr(20);
            if (!is_safe_install_component(emuenv.app_info.app_content_id)) {
                LOG_ERROR("Content has an unsafe DLC ID '{}', not installing it", emuenv.app_info.app_content_id);
                return false;
            }
            dest_path /= fs::path("addcont") / emuenv.app_info.app_title_id / emuenv.app_info.app_content_id;
            emuenv.app_info.app_title += " (DLC)";
        }
    } else if (emuenv.app_info.app_category.contains("gp")) {
        if (!fs::exists(app_path) || fs::is_empty(app_path)) {
            LOG_ERROR("Install app before patch");
            return false;
        }
        dest_path /= fs::path("patch") / emuenv.app_info.app_title_id;
        emuenv.app_info.app_title += " (Patch)";
    } else {
        dest_path = app_path;
        emuenv.app_info.app_title += " (App)";
    }

    return true;
}

static void set_theme_name(EmuEnvState &emuenv, const vfs::FileBuffer &buffer, const std::string &fallback_id_hint = {}) {
    std::string content_id;
    std::string title;

    pugi::xml_document doc;
    if (doc.load_buffer(buffer.data(), buffer.size())) {
        const auto info = doc.child("theme").child("InfomationProperty");
        content_id = info.child("m_contentId").text().as_string();
        title = info.child("m_title").child("m_default").text().as_string();
    } else {
        LOG_WARN("Unable to parse theme.xml metadata during install, falling back to folder/title-derived theme identity");
    }

    const std::string resolved_id = vita_theme_utils::resolve_theme_id(
        content_id,
        fallback_id_hint,
        title,
        buffer.empty() ? nullptr : buffer.data(),
        buffer.size());
    emuenv.app_info.app_content_id = resolved_id;
    emuenv.app_info.app_title_id = resolved_id;

    if (!title.empty()) {
        emuenv.app_info.app_title = title;
    } else if (emuenv.app_info.app_title.empty()) {
        emuenv.app_info.app_title = resolved_id;
    }
}

static bool install_archive_content(
    EmuEnvState &emuenv,
    const ZipPtr &zip,
    const ArchiveContentPath &content,
    const std::vector<ArchiveContentPath> &all_content_paths,
    const std::function<void(ArchiveContents)> &progress_callback,
    const ReinstallCallback &reinstall_callback) {
    // Each entry must supply its own identity, even in a multi-content archive.
    emuenv.app_info = {};
    std::string sfo_path = "sce_sys/param.sfo";
    std::string theme_path = "theme.xml";
    const std::string &normalized_content_path = content.path;
    if (!is_safe_archive_relative_path(normalized_content_path)) {
        LOG_ERROR("Rejecting unsafe archive content prefix '{}'", normalized_content_path);
        return false;
    }
    vfs::FileBuffer buffer, theme;

    LOG_INFO("Installing archive content '{}'", normalized_content_path.empty() ? "<archive root>" : normalized_content_path);

    const auto is_theme = content.theme_index != ArchiveContentPath::invalid_index &&
        mz_zip_reader_extract_to_callback(zip.get(), content.theme_index, &write_to_buffer, &theme, 0);
    const std::string theme_root_name = fallback_theme_root_name(normalized_content_path);

    LOG_INFO("Reading {}{} from archive...", normalized_content_path, sfo_path);
    auto output_path{ emuenv.vita_fs_path / "ux0" };
    if (content.sfo_index != ArchiveContentPath::invalid_index &&
        mz_zip_reader_extract_to_callback(zip.get(), content.sfo_index, &write_to_buffer, &buffer, 0)) {
        LOG_INFO("param.sfo read ({} bytes)", buffer.size());
        if (!sfo::get_param_info(emuenv.app_info, buffer, emuenv.cfg.sys_lang)) {
            LOG_ERROR("Rejecting content '{}': param.sfo failed to parse ({} bytes)", normalized_content_path, buffer.size());
            return false;
        }
        if (!set_content_path(emuenv, is_theme, output_path))
            return false;
    } else if (is_theme) {
        set_theme_name(emuenv, theme, theme_root_name);
        if (!is_safe_install_component(emuenv.app_info.app_title_id) ||
            !is_safe_install_component(emuenv.app_info.app_content_id)) {
            LOG_ERROR("Theme metadata has an unsafe install ID");
            return false;
        }
        output_path /= fs::path("theme") / emuenv.app_info.app_content_id;
    } else {
        LOG_CRITICAL("miniz error: {} extracting file: {}{}", miniz_get_error(zip), normalized_content_path, sfo_path);
        return false;
    }

    const auto created = fs::create_directories(output_path.parent_path());
    if (!created && !fs::is_directory(output_path.parent_path())) {
        LOG_ERROR("Unable to create install parent directory {}", output_path.parent_path());
        return false;
    }

    if (fs::exists(output_path) && reinstall_callback) {
        if (!reinstall_callback(emuenv.app_info.app_title, emuenv.app_info.app_title_id)) {
            LOG_INFO("{} already installed, skipping", emuenv.app_info.app_title_id);
            return true;
        }
    }

    std::vector<std::string> normalized_content_paths;
    normalized_content_paths.reserve(all_content_paths.size());
    std::transform(all_content_paths.begin(), all_content_paths.end(), std::back_inserter(normalized_content_paths), [](const auto &entry) { return entry.path; });

    const fs::path staging_path = output_path.parent_path() /
        (output_path.filename().string() + ".install-" + fs::unique_path().string());
    if (!fs::create_directory(staging_path)) {
        LOG_ERROR("Unable to create temporary install directory {}", staging_path);
        return false;
    }
    staged_install::Cleanup staging_cleanup{ staging_path };
    staged_install::Cleanup decrypt_staging_cleanup{ fs_utils::path_concat(staging_path, "_dec") };

    float file_progress = 0;
    float decrypt_progress = 0;

    const auto update_progress = [&]() {
        if (progress_callback)
            progress_callback({ {}, {}, { file_progress * 0.7f + decrypt_progress * 0.3f } });
    };

    mz_uint num_files = mz_zip_reader_get_num_files(zip.get());
    LOG_INFO("Extracting {} archive file(s) to {}...", num_files, output_path);
    for (mz_uint i = 0; i < num_files; i++) {
        mz_zip_archive_file_stat file_stat;
        if (!mz_zip_reader_file_stat(zip.get(), i, &file_stat)) {
            continue;
        }
        const std::string m_filename = normalize_archive_path(file_stat.m_filename);
        if (m_filename.starts_with(normalized_content_path)) {
            const bool belongs_to_nested_content = std::any_of(
                normalized_content_paths.begin(), normalized_content_paths.end(), [&](const std::string &other_content_path) {
                    return other_content_path != normalized_content_path &&
                        other_content_path.starts_with(normalized_content_path) &&
                        m_filename.starts_with(other_content_path);
                });
            if (belongs_to_nested_content)
                continue;

            file_progress = static_cast<float>(i) / num_files * 100.0f;
            update_progress();

            std::string replace_filename = m_filename.substr(normalized_content_path.size());
            if (replace_filename.empty())
                continue;
            if (!is_safe_archive_relative_path(replace_filename)) {
                LOG_ERROR("Rejecting unsafe archive entry '{}'", m_filename);
                return false;
            }
            if (i == content.sfo_index)
                replace_filename = "sce_sys/param.sfo";
            else if (i == content.theme_index)
                replace_filename = "theme.xml";

            if (is_vitamin_marker_path(replace_filename)) {
                // The loader accepts decrypted SELF/ELF modules. Preserve the
                // dump's runtime just like every other module; stripping it
                // breaks executables that depend on it.
                LOG_INFO("Installing Vitamin runtime module: {}", m_filename);
            }
            const fs::path file_output = (staging_path / fs_utils::utf8_to_path(replace_filename)).generic_path();
            if (mz_zip_reader_is_file_a_directory(zip.get(), i)) {
                fs::create_directories(file_output);
                if (!fs::is_directory(file_output)) {
                    LOG_ERROR("Unable to create archive directory {}", file_output);
                    return false;
                }
            } else {
                fs::create_directories(file_output.parent_path());
                LOG_INFO("Extracting {}", file_output);
                if (!mz_zip_reader_extract_to_file(zip.get(), i, fs_utils::path_to_utf8(file_output).c_str(), 0)) {
                    LOG_ERROR("miniz error extracting {}: {}", m_filename, miniz_get_error(zip));
                    return false;
                }
            }
        }
    }

    if (fs::exists(staging_path / "sce_sys/package/") && emuenv.app_info.app_title_id.starts_with("PCS")) {
        update_progress();
        if (is_nonpdrm(emuenv, staging_path))
            decrypt_progress = 100.f;
        else
            return false;
    }

    if (emuenv.app_info.app_category.contains("gp")) {
        if (!staged_install::merge_patch(emuenv.vita_fs_path / "ux0/app" / emuenv.app_info.app_title_id, staging_path))
            return false;
    } else {
        if (!staged_install::commit(staging_path, output_path))
            return false;
        staging_cleanup.release();
    }

    update_progress();

    LOG_INFO("{} [{}] installed successfully!", emuenv.app_info.app_title, emuenv.app_info.app_title_id);

    return true;
}

static bool is_identical_vitamin_duplicate(const ZipPtr &zip, mz_uint first_index, mz_uint second_index) {
    mz_zip_archive_file_stat first{}, second{};
    if (!mz_zip_reader_file_stat(zip.get(), first_index, &first)
        || !mz_zip_reader_file_stat(zip.get(), second_index, &second)
        || mz_zip_reader_is_file_a_directory(zip.get(), first_index)
        || mz_zip_reader_is_file_a_directory(zip.get(), second_index))
        return false;
    const std::string first_name = normalize_archive_path(first.m_filename);
    if (first_name != normalize_archive_path(second.m_filename) || !is_vitamin_marker_path(first_name))
        return false;
    // Known legacy VPKs repeat their ~100 KiB Vitamin runtime verbatim. Keep
    // all other duplicate rejection, and bound memory before comparing bytes.
    constexpr size_t max_runtime_size = 4 * 1024 * 1024;
    if (!first.m_uncomp_size || first.m_uncomp_size > max_runtime_size
        || first.m_uncomp_size != second.m_uncomp_size || first.m_crc32 != second.m_crc32)
        return false;
    std::vector<uint8_t> original(static_cast<size_t>(first.m_uncomp_size));
    std::vector<uint8_t> repeated(original.size());
    return mz_zip_reader_extract_to_mem(zip.get(), first_index, original.data(), original.size(), 0)
        && mz_zip_reader_extract_to_mem(zip.get(), second_index, repeated.data(), repeated.size(), 0)
        && original == repeated;
}

static std::vector<ArchiveContentPath> get_archive_contents_path(const ZipPtr &zip, bool &valid) {
    mz_uint num_files = mz_zip_reader_get_num_files(zip.get());
    std::vector<ArchiveContentPath> content_paths;
    valid = true;
    const std::string sfo_path = "sce_sys/param.sfo";
    const std::string theme_path = "theme.xml";
    std::unordered_map<std::string, mz_uint> archive_path_identities;
    bool relative_root_directory_seen = false;

    for (mz_uint i = 0; i < num_files; i++) {
        mz_zip_archive_file_stat file_stat;
        if (!mz_zip_reader_file_stat(zip.get(), i, &file_stat)) {
            valid = false;
            return {};
        }

        const std::string m_filename = normalize_archive_path(file_stat.m_filename);
        if (!is_safe_archive_relative_path(m_filename)) {
            LOG_ERROR("Rejecting unsafe archive entry '{}'", file_stat.m_filename);
            valid = false;
            return {};
        }
        const bool is_directory = mz_zip_reader_is_file_a_directory(zip.get(), i);
        if (m_filename.empty()) {
            if (file_stat.m_filename[0] == '\0' || !is_directory || relative_root_directory_seen) {
                LOG_ERROR("Rejecting empty or duplicate relative-root archive entry");
                valid = false;
                return {};
            }
            relative_root_directory_seen = true;
            continue;
        }
        const std::string identity = archive_path_identity(m_filename);
        const auto [identity_entry, inserted] = archive_path_identities.emplace(identity, i);
        if (!inserted && is_identical_vitamin_duplicate(zip, identity_entry->second, i))
            continue;
        if (identity.empty() || !inserted) {
            LOG_ERROR("Rejecting duplicate or empty archive entry '{}'", file_stat.m_filename);
            valid = false;
            return {};
        }
        if (is_vitamin_marker_path(m_filename)) {
            LOG_WARN("Archive contains a Vitamin runtime module: {}", m_filename);
        }

        if (is_directory)
            continue;

        auto root = archive_content_root(m_filename, sfo_path);
        const bool is_sfo = root.has_value();
        if (!root)
            root = archive_content_root(m_filename, theme_path);
        if (!root)
            continue;

        auto existing = std::find_if(content_paths.begin(), content_paths.end(), [&](const auto &entry) { return entry.path == *root; });
        if (existing == content_paths.end()) {
            content_paths.push_back({ *root });
            existing = std::prev(content_paths.end());
        }
        if (is_sfo)
            existing->sfo_index = i;
        else
            existing->theme_index = i;
    }

    return content_paths;
}

std::vector<ContentInfo> install_archive(EmuEnvState &emuenv, const fs::path &archive_path, const std::function<void(ArchiveContents)> &progress_callback, const ReinstallCallback &reinstall_callback) {
    if (string_utils::tolower(archive_path.extension().string()) == ".vci") {
        const auto vci_progress = [&](float pct) {
            if (progress_callback)
                progress_callback({ 1.f, 1.f, pct });
        };
        const bool state = install_vci(archive_path, emuenv, vci_progress);
        std::vector<ContentInfo> content_installed{};
        content_installed.push_back({ emuenv.app_info.app_title, emuenv.app_info.app_title_id, emuenv.app_info.app_category, emuenv.app_info.app_content_id, archive_path.string(), state });
        return content_installed;
    }

    FILE *vpk_fp = FOPEN(archive_path.c_str(), "rb");
    if (!vpk_fp) {
        LOG_CRITICAL("Failed to load archive file in path: {}", fs_utils::path_to_utf8(archive_path));
        return {};
    }

    const ZipPtr zip(new mz_zip_archive, delete_zip);
    std::memset(zip.get(), 0, sizeof(*zip));

    if (!mz_zip_reader_init_cfile(zip.get(), vpk_fp, 0, 0)) {
        LOG_CRITICAL("miniz error reading archive: {}", miniz_get_error(zip));
        fclose(vpk_fp);
        return {};
    }

    const mz_uint archive_num_files = mz_zip_reader_get_num_files(zip.get());
    bool valid_archive = false;
    const auto content_path = get_archive_contents_path(zip, valid_archive);
    if (!valid_archive) {
        LOG_ERROR("Rejecting archive with unsafe or ambiguous entry names");
        fclose(vpk_fp);
        return {};
    }
    LOG_INFO("Archive {}: {} file(s), {} content(s) found", fs_utils::path_to_utf8(archive_path.filename()), archive_num_files, content_path.size());
    if (content_path.empty()) {
        for (mz_uint i = 0; i < std::min<mz_uint>(archive_num_files, 8); i++) {
            mz_zip_archive_file_stat file_stat;
            if (mz_zip_reader_file_stat(zip.get(), i, &file_stat))
                LOG_ERROR("No installable content found; archive entry {}: '{}'", i, file_stat.m_filename);
        }
        fclose(vpk_fp);
        return {};
    }

    const auto count = static_cast<float>(content_path.size());
    float current = 0.f;
    const auto update_progress = [&]() {
        if (progress_callback)
            progress_callback({ count, current, {} });
    };
    update_progress();

    std::vector<ContentInfo> content_installed{};
    for (const auto &path : content_path) {
        current++;
        update_progress();
        bool state = install_archive_content(emuenv, zip, path, content_path, progress_callback, reinstall_callback);
        // Can't use emplace_back due to Clang 15 for macos
        content_installed.push_back({ emuenv.app_info.app_title, emuenv.app_info.app_title_id, emuenv.app_info.app_category, emuenv.app_info.app_content_id, path.path, state });
    }

    fclose(vpk_fp);
    return content_installed;
}

static std::vector<fs::path> get_contents_path(const fs::path &path) {
    std::vector<fs::path> contents_path;

    for (const auto &p : fs::recursive_directory_iterator(path)) {
        auto filename = p.path().filename();
        const auto is_content = (filename == "param.sfo") || (filename == "theme.xml");
        if (is_content) {
            auto parent_path = p.path().parent_path();
            const auto content_path = (filename == "param.sfo") ? parent_path.parent_path() : parent_path;
            vector_utils::push_if_not_exists(contents_path, content_path);
        }
    }

    return contents_path;
}

static bool install_content(EmuEnvState &emuenv, const fs::path &content_path) {
    emuenv.app_info = {};
    const auto sfo_path{ content_path / "sce_sys/param.sfo" };
    const auto theme_path{ content_path / "theme.xml" };
    vfs::FileBuffer buffer;

    const auto is_theme = fs::exists(theme_path);
    auto dst_path{ emuenv.vita_fs_path / "ux0" };
    if (fs_utils::read_data(sfo_path, buffer)) {
        if (!sfo::get_param_info(emuenv.app_info, buffer, emuenv.cfg.sys_lang)) {
            LOG_ERROR("Rejecting content '{}': param.sfo failed to parse ({} bytes)", content_path, buffer.size());
            return false;
        }
        if (!set_content_path(emuenv, is_theme, dst_path))
            return false;

    } else if (fs_utils::read_data(theme_path, buffer)) {
        set_theme_name(emuenv, buffer, fs_utils::path_to_utf8(content_path.filename()));
        dst_path /= fs::path("theme") / emuenv.app_info.app_title_id;
    } else {
        LOG_ERROR("Param.sfo file is missing in path", sfo_path);
        return false;
    }

    // beside it first: what is installed now stays until the new copy is whole
    fs::create_directories(dst_path.parent_path());
    const fs::path staging_path = dst_path.parent_path() / (dst_path.filename().string() + ".install-" + fs::unique_path().string());
    staged_install::Cleanup staging_cleanup{ staging_path };
    staged_install::Cleanup decrypt_staging_cleanup{ fs_utils::path_concat(staging_path, "_dec") };
    if (!fs_utils::copy_directory_contents(content_path, staging_path)) {
        LOG_ERROR("Failed to copy directory to: {}", staging_path);
        return false;
    }

    if (fs::exists(staging_path / "sce_sys/package/") && !is_nonpdrm(emuenv, staging_path))
        return false;

    if (emuenv.app_info.app_category.contains("gp")) {
        if (!staged_install::merge_patch(emuenv.vita_fs_path / "ux0/app" / emuenv.app_info.app_title_id, staging_path))
            return false;
    } else {
        if (!staged_install::commit(staging_path, dst_path))
            return false;
        staging_cleanup.release();
    }

    LOG_INFO("{} [{}] installed successfully!", emuenv.app_info.app_title, emuenv.app_info.app_title_id);

    return true;
}

uint32_t install_contents(EmuEnvState &emuenv, const fs::path &path) {
    const auto src_path = get_contents_path(path);

    LOG_WARN_IF(src_path.empty(), "No found any content compatible on this path: {}", path);

    uint32_t installed = 0;
    for (const auto &src : src_path) {
        if (install_content(emuenv, src))
            ++installed;
    }

    if (installed) {
        LOG_INFO("Successfully installed {} content!", installed);
    }

    return installed;
}

static void do_patches(MemState &mem, const Patches &patches, const SceKernelModuleInfo &sceKernelModuleInfo) {
    for (const auto &patch : patches) {
        if (patch.seg < MODULE_INFO_NUM_SEGMENTS) {
            auto &seg = sceKernelModuleInfo.segments[patch.seg];
            auto seg_ptr = seg.vaddr.cast<uint8_t>();
            if (seg_ptr) {
                LOG_INFO("Patching segment {} at offset 0x{:X} with {} values", patch.seg, patch.offset, patch.values.size());
                if (patch.offset + patch.values.size() <= seg.memsz) {
                    memcpy(seg_ptr.get(mem) + patch.offset, patch.values.data(), patch.values.size());
                } else {
                    LOG_ERROR("Patch out of bounds for segment {} at offset 0x{:X}", patch.seg, patch.offset);
                }
            }
        }
    }
}

// Registers the modules a `$B2` code can pick from along with the cheat file of the title.
namespace {
std::string read_text_file(const fs::path &path) {
    std::ifstream file(fs_utils::path_to_utf8(path), std::ios::binary);
    if (!file)
        return {};
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

void write_text_file(const fs::path &path, const std::string &text) {
    try {
        fs::create_directories(path.parent_path());
    } catch (...) {
    }
    std::ofstream file(fs_utils::path_to_utf8(path), std::ios::binary | std::ios::trunc);
    if (file)
        file << text;
}
} // namespace

// Per-game frame-rate mode, chosen in the app: patch/fps/<TITLEID>.txt holds "60" or "30" (no file = the game's own
// rate) and is read at boot; while the game runs, set_frame_rate_mode() switches it live. A VitaGrafix @FPS patch from
// patch/fps/patchlist.txt is used when one exists for this exact executable; otherwise 60 falls back to the
// vblank-wait hack and 30 to a presentation cap. The outcome goes to patch/fps/<TITLEID>.status ("patch", "hack",
// "limit", then the executable and its module NID) for the app to show.
namespace {
struct FrameRateSession {
    std::mutex mutex;
    bool game = false; // a game executable (not the shell or trophies) is loaded
    SceKernelModuleInfo module_info{};
    uint32_t module_nid = 0;
    std::string self_name;
    // Bytes the current patch overwrote, so switching modes in game can put the executable back as it was.
    std::vector<std::pair<Address, std::vector<uint8_t>>> originals;
    // Every place a patch of either mode can write, as the executable was loaded: the memory of a quick save can hold either.
    struct Place {
        Address address;
        std::vector<uint8_t> loaded, patched;
    };
    std::vector<Place> places;
    int target = 0;
};

FrameRateSession &frame_rate_session() {
    static FrameRateSession session;
    return session;
}

void restore_frame_rate_patch(EmuEnvState &emuenv, FrameRateSession &session) {
    for (auto it = session.originals.rbegin(); it != session.originals.rend(); ++it) {
        std::memcpy(Ptr<uint8_t>(it->first).get(emuenv.mem), it->second.data(), it->second.size());
        emuenv.kernel.invalidate_jit_cache(it->first, it->second.size());
    }
    session.originals.clear();
}

size_t write_frame_rate_patch(EmuEnvState &emuenv, FrameRateSession &session, const std::vector<Patch> &patches) {
    size_t written = 0;
    for (const auto &patch : patches) {
        if (patch.seg >= MODULE_INFO_NUM_SEGMENTS)
            continue;
        const auto &seg = session.module_info.segments[patch.seg];
        if (!seg.vaddr || patch.offset + patch.values.size() > seg.memsz) {
            LOG_ERROR("Frame-rate patch out of bounds for segment {} at offset 0x{:X}", patch.seg, patch.offset);
            continue;
        }
        const Address address = seg.vaddr.address() + patch.offset;
        uint8_t *target = Ptr<uint8_t>(address).get(emuenv.mem);
        session.originals.emplace_back(address, std::vector<uint8_t>(target, target + patch.values.size()));
        std::memcpy(target, patch.values.data(), patch.values.size());
        emuenv.kernel.invalidate_jit_cache(address, patch.values.size());
        ++written;
    }
    return written;
}

void note_frame_rate_places(EmuEnvState &emuenv, FrameRateSession &session) {
    session.places.clear();
    const std::string patchlist = read_text_file(emuenv.patch_path / "fps" / "patchlist.txt");
    if (patchlist.empty())
        return;
    for (const int mode : { 1, 2 }) {
        vitagrafix::FpsPatchSet set;
        std::string error;
        if (vitagrafix::find_fps_patches(patchlist, emuenv.io.title_id, session.self_name, session.module_nid, mode, set, &error) != vitagrafix::LookupResult::Found)
            continue;
        for (const auto &patch : set.patches) {
            if (patch.seg >= MODULE_INFO_NUM_SEGMENTS)
                continue;
            const auto &seg = session.module_info.segments[patch.seg];
            if (!seg.vaddr || patch.offset + patch.values.size() > seg.memsz)
                continue;
            const Address address = seg.vaddr.address() + patch.offset;
            const uint8_t *now = Ptr<uint8_t>(address).get(emuenv.mem);
            session.places.push_back({ address, { now, now + patch.values.size() }, { patch.values.begin(), patch.values.end() } });
        }
    }
}

int apply_frame_rate_target(EmuEnvState &emuenv, FrameRateSession &session, int target) {
    session.target = target;
    restore_frame_rate_patch(emuenv, session);
    emuenv.display.setbuf_wait_vblanks = 0;
    emuenv.display.fps_hack = false;
    emuenv.ctrl.read_as_peek = false;
    renderer::mode_frame_limit().store(0, std::memory_order_relaxed);

    const fs::path dir = emuenv.patch_path / "fps";
    const fs::path status_path = dir / (emuenv.io.title_id + ".status");
    try {
        fs::remove(status_path);
    } catch (...) {
    }

    int outcome = 0;
    if (target == 60 || target == 30) {
        const std::string patchlist = read_text_file(dir / "patchlist.txt");
        vitagrafix::FpsPatchSet set;
        std::string error;
        const auto result = patchlist.empty() ? vitagrafix::LookupResult::NoPatch
                                              : vitagrafix::find_fps_patches(patchlist, emuenv.io.title_id, session.self_name, session.module_nid, target == 60 ? 1 : 2, set, &error);
        if (result == vitagrafix::LookupResult::Unsupported)
            LOG_WARN("Frame-rate patch for {} not applied: {}", emuenv.io.title_id, error);
        std::string status;
        if (result == vitagrafix::LookupResult::Found) {
            const size_t written = write_frame_rate_patch(emuenv, session, set.patches);
            emuenv.display.setbuf_wait_vblanks = set.setbuf_wait_vblanks;
            emuenv.ctrl.read_as_peek = set.ctrl_read_as_peek;
            status = "patch";
            outcome = 1;
            LOG_INFO("Frame-rate patch for {} (NID {}): {} FPS, {} writes", emuenv.io.title_id, log_hex(session.module_nid), target, written);
        } else if (target == 60) {
            emuenv.display.fps_hack = true;
            status = "hack";
            outcome = 2;
        } else {
            renderer::mode_frame_limit().store(30, std::memory_order_relaxed);
            status = "limit";
            outcome = 3;
        }
        // Second line: which executable was checked, so a missing patch can be told apart from a wrong game version.
        write_text_file(status_path, status + "\n" + session.self_name + " " + log_hex(session.module_nid) + "\n");
    }
    if (emuenv.renderer)
        emuenv.renderer->frame_limit.store(renderer::combined_frame_limit(), std::memory_order_relaxed);
    return outcome;
}
} // namespace

static void apply_frame_rate_mode(EmuEnvState &emuenv, const SceKernelModuleInfo &module_info, SceUID module_id, bool is_game) {
    auto &session = frame_rate_session();
    std::lock_guard lock(session.mutex);
    // A fresh executable: whatever an earlier boot patched is gone with its memory.
    session.originals.clear();
    session.places.clear();
    session.game = is_game;
    session.module_info = module_info;
    session.module_nid = 0;
    for (const auto &[nid, uid] : emuenv.kernel.module_uid_by_nid) {
        if (uid == static_cast<uint32_t>(module_id)) {
            session.module_nid = nid;
            break;
        }
    }
    session.self_name = fs_utils::path_to_utf8(fs::path(emuenv.self_path).filename());

    if (!is_game) {
        emuenv.display.setbuf_wait_vblanks = 0;
        emuenv.ctrl.read_as_peek = false;
        renderer::mode_frame_limit().store(0, std::memory_order_relaxed);
        if (emuenv.renderer)
            emuenv.renderer->frame_limit.store(renderer::combined_frame_limit(), std::memory_order_relaxed);
        return;
    }

    note_frame_rate_places(emuenv, session);
    std::string mode_text = read_text_file(emuenv.patch_path / "fps" / (emuenv.io.title_id + ".txt"));
    mode_text.erase(std::remove_if(mode_text.begin(), mode_text.end(), [](unsigned char c) { return std::isspace(c); }), mode_text.end());
    apply_frame_rate_target(emuenv, session, mode_text == "60" ? 60 : mode_text == "30" ? 30 : 0);
}

void frame_rate_after_load(EmuEnvState &emuenv) {
    auto &session = frame_rate_session();
    std::lock_guard lock(session.mutex);
    if (!session.game)
        return;
    // the memory is that of the save, with the patches of its mode: first the executable as it was, then the mode chosen now
    session.originals.clear();
    for (const auto &place : session.places) {
        uint8_t *now = Ptr<uint8_t>(place.address).get(emuenv.mem);
        if (std::equal(place.patched.begin(), place.patched.end(), now) && place.patched != place.loaded) {
            std::memcpy(now, place.loaded.data(), place.loaded.size());
            emuenv.kernel.invalidate_jit_cache(place.address, place.loaded.size());
        }
    }
    apply_frame_rate_target(emuenv, session, session.target);
}

int set_frame_rate_mode(EmuEnvState &emuenv, int target) {
    auto &session = frame_rate_session();
    std::lock_guard lock(session.mutex);
    if (!session.game)
        return -1;
    return apply_frame_rate_target(emuenv, session, target);
}

static void load_cheats(EmuEnvState &emuenv, const SceKernelModuleInfo &module_info) {
    cheat::unload(emuenv.cheat);

    const cheat::JitInvalidate invalidate_jit = [&emuenv](uint32_t address, size_t size) {
        emuenv.kernel.invalidate_jit_cache(address, size);
    };
    cheat::set_enabled(emuenv.cheat, emuenv.cfg.enable_cheats, emuenv.mem, invalidate_jit);

    // A `$B2` code with module index 0 refers to the main executable, the next ones to the modules in the order they were
    // loaded; those that come later follow from load_module.
    register_cheat_modules(emuenv, module_info);

    if (cheat::load(emuenv.cheat, emuenv.cheat_path, emuenv.io.title_id)) {
        LOG_INFO("{} cheats are turned on for {}", cheat::enabled_cheat_count(emuenv.cheat), emuenv.io.title_id);
    }
}

static SceInt32 first_thread_stack_size(EmuEnvState &emuenv) {
    SceInt32 size = SCE_KERNEL_STACK_SIZE_USER_MAIN;
    if (const auto *const process_param = emuenv.kernel.process_param.get(emuenv.mem)) {
        if (const auto wanted = Ptr<SceInt32>(process_param->main_thread_stacksize))
            size = *wanted.get(emuenv.mem);
    }
    return align(size, KiB(4));
}

static ExitCode load_app_impl(SceUID &main_module_id, EmuEnvState &emuenv, const AppLaunchRequest &launch_request) {
    const auto call_import = [&emuenv](CPUState &cpu, uint32_t nid, SceUID thread_id) {
        ::call_import(emuenv, cpu, nid, thread_id);
    };
    bool imports_in_jit = true;
#if ECV_ORACLE
    // lab: measures the same scene with every import going through the run loop
    imports_in_jit = !fs::exists(emuenv.log_path / "lab-no-leaf");
#endif
    init_import_code(emuenv, imports_in_jit);
    emuenv.kernel.process_exit_callback = [&emuenv](int res, std::optional<AppLaunchRequest> relaunch) {
        emuenv.post_app_launch_request(relaunch.value_or(AppLaunchRequest{ .reason = AppLaunchReason::ProcessExit }));
    };
    LOG_INFO("CONFIG (applied): high_accuracy={} (source: {}) res_multiplier={}", emuenv.cfg.current_config.high_accuracy,
        emuenv.cfg.current_config.high_accuracy_source, emuenv.cfg.current_config.resolution_multiplier);

    if (!emuenv.kernel.init(emuenv.mem, call_import, emuenv.cfg.current_config.cpu_opt)) {
        LOG_WARN("Failed to init kernel!");
        return KernelInitFailed;
    }
    start_translating_ahead(emuenv.mem, emuenv.cfg.current_config.cpu_opt, emuenv.cache_path / "guest-code" / (emuenv.io.title_id + ".bin"));

#ifndef NDEBUG
    if (emuenv.cfg.archive_log) {
        const fs::path log_directory{ emuenv.log_path / "logs" };
        fs::create_directory(log_directory);
        const auto log_path{ log_directory / fs_utils::utf8_to_path(emuenv.io.title_id + " - [" + string_utils::remove_special_chars(emuenv.current_app_title) + "].log") };
        if (logging::add_sink(log_path) != Success)
            return InitConfigFailed;
        logging::set_level(static_cast<spdlog::level::level_enum>(emuenv.cfg.log_level));
    }
#endif

    LOG_INFO("CPU Optimisation state: {}", emuenv.cfg.current_config.cpu_opt);
    LOG_INFO("ngs state: {}", emuenv.cfg.current_config.ngs_enable);
    LOG_INFO("Resolution multiplier: {}", emuenv.cfg.resolution_multiplier);

    if (emuenv.ctrl.controllers_num) {
        LOG_INFO("{} Controllers Connected", emuenv.ctrl.controllers_num);
        for (auto controller_it = emuenv.ctrl.controllers.begin(); controller_it != emuenv.ctrl.controllers.end(); ++controller_it) {
            LOG_INFO("Controller {}: {}", controller_it->second.port, controller_it->second.name);
        }
        if (emuenv.ctrl.has_motion_support)
            LOG_INFO("Controller has motion support");
    }
    if (!emuenv.cfg.current_config.lle_modules.empty()) {
        std::string modules;
        for (const auto &mod : emuenv.cfg.current_config.lle_modules) {
            modules += mod + ",";
        }
        modules.pop_back();
        LOG_INFO("lle-modules: {}", modules);
    }

    LOG_INFO("Title: {}", emuenv.current_app_title);
    LOG_INFO("Serial: {}", emuenv.io.title_id);
    LOG_INFO("Version: {}", emuenv.app_info.app_version);
    LOG_INFO("Category: {}", emuenv.app_info.app_category);

    init_device_paths(emuenv.io);
    if (!is_native_library(launch_request) && !is_native_trophies(launch_request)) {
#if ECV_ORACLE && defined(__ANDROID__)
        // Lab: what a game wrote for itself can be read in <files>/lab-saves, and with dbg-fresh-user it starts as on its first day.
        boost::system::error_code lab_error;
        if (fs::exists(emuenv.log_path / "dbg-saves-out", lab_error))
            fs::copy(emuenv.vita_fs_path / "ux0/user" / emuenv.io.user_id / "savedata" / emuenv.io.savedata, emuenv.log_path / "lab-saves" / emuenv.io.savedata,
                fs::copy_options::recursive | fs::copy_options::overwrite_existing, lab_error);
        if (fs::exists(emuenv.log_path / "dbg-fresh-user", lab_error))
            emuenv.io.user_id = "lab";
#endif
        init_savedata_app_path(emuenv.io, emuenv.vita_fs_path);
        init_game_overlay(emuenv.io, emuenv.vita_fs_path);
    }

    // Load param.sfo
    vfs::FileBuffer param_sfo;
    const bool has_param = is_native_trophies(launch_request)
        ? vfs::read_file(VitaIoDevice::vs0, param_sfo, emuenv.vita_fs_path, "app/NPXS10008/sce_sys/param.sfo")
        : vfs::read_app_file(param_sfo, emuenv.vita_fs_path, emuenv.io.app_path, "sce_sys/param.sfo");
    if (has_param)
        sfo::load(emuenv.sfo_handle, param_sfo);

    init_exported_vars(emuenv);

    // Load main executable
    if (!launch_request.self_path.empty()) {
        emuenv.self_path = launch_request.self_path;
    } else {
        emuenv.self_path = !emuenv.cfg.self_path.empty() ? emuenv.cfg.self_path : EBOOT_PATH;
    }

    if (is_native_library(launch_request)) {
        emuenv.self_path = "vsh/shell/shell.self";
        main_module_id = load_module(emuenv, "vs0:" + emuenv.self_path);
    } else if (is_native_trophies(launch_request)) {
        emuenv.self_path = "app/NPXS10008/eboot.bin";
        main_module_id = load_module(emuenv, "vs0:" + emuenv.self_path);
    } else
        main_module_id = load_module(emuenv, "app0:" + emuenv.self_path);

    if (main_module_id >= 0) {
        const auto module = emuenv.kernel.loaded_modules[main_module_id];
        LOG_INFO("Main executable {} ({}) loaded", module->info.module_name, emuenv.self_path);
        if (emuenv.self_path == EBOOT_PATH) {
            const auto &code = module->info.segments[0];
            if (const auto start = code.vaddr.cast<uint8_t>()) {
                if (const size_t places = title_fixes::apply(emuenv.io.title_id, { start.get(emuenv.mem), code.memsz }))
                    LOG_INFO("A mistake of the game itself is corrected in {} places", places);
            }
        }
        const Patches patches = get_patches(emuenv.patch_path, emuenv.io.title_id, "app0:" + emuenv.self_path);
        if (!patches.empty())
            do_patches(emuenv.mem, patches, module->info);
        apply_frame_rate_mode(emuenv, module->info, main_module_id,
            !is_native_library(launch_request) && !is_native_trophies(launch_request));
        load_cheats(emuenv, module->info);
    } else
        return FileNotFound;
    // The console makes the first thread before it loads the libraries. Ours is made in run_app: its place is kept for it until then.
    {
        KernelState &kernel = emuenv.kernel;
        Block guard, stack;
        ThreadState::take_stack(emuenv.mem, first_thread_stack_size(emuenv), "Place of the first thread", guard, stack);
        kernel.first_thread_room.clear();
        kernel.first_thread_room.push_back(std::move(guard));
        kernel.first_thread_room.push_back(std::move(stack));
        kernel.first_thread_room.emplace_back(alloc_program(emuenv.mem, ThreadState::KERNEL_TLS_SIZE + kernel.tls_msize, "Place of the first thread"), [&mem = emuenv.mem](Address address) { if (address) free(mem, address); });
    }
    // Set self name from self path, can contain folder, get file name only
    emuenv.self_name = fs_utils::path_to_utf8(fs::path(emuenv.self_path).filename());

    // get list of preload modules
    SceUInt32 process_preload_disabled = 0;
    auto process_param = emuenv.kernel.process_param.get(emuenv.mem);
    if (process_param) {
        auto preload_disabled_ptr = Ptr<SceUInt32>(process_param->process_preload_disabled);
        if (preload_disabled_ptr) {
            process_preload_disabled = *preload_disabled_ptr.get(emuenv.mem);
        }
    }
    const auto module_app_path{ emuenv.vita_fs_path / "ux0/app" / emuenv.io.app_path / "sce_module" };

    std::vector<std::string> lib_load_list = {};
    if (is_native_library(launch_request) || is_native_trophies(launch_request))
        lib_load_list.emplace_back("vs0:sys/external/libnet.suprx");
    // todo: check if module is imported
    auto add_preload_module = [&](uint32_t code, SceSysmoduleModuleId module_id, const std::string &name, bool load_from_app) {
        if ((process_preload_disabled & code) == 0) {
            if (is_lle_module(name, emuenv)) {
                const auto module_name_file = fmt::format("{}.suprx", name);
                if (load_from_app && (fs::exists(module_app_path / module_name_file) || (emuenv.io.overlay && !emuenv.io.overlay->instead_of(module_app_path / module_name_file).empty())))
                    lib_load_list.emplace_back(fmt::format("app0:sce_module/{}", module_name_file));
                else if (fs::exists(emuenv.vita_fs_path / "vs0/sys/external" / module_name_file))
                    lib_load_list.emplace_back(fmt::format("vs0:sys/external/{}", module_name_file));
            }

            if (module_id != SCE_SYSMODULE_INVALID)
                emuenv.kernel.loaded_sysmodules[module_id] = {};
        }
    };
    lib_load_list.emplace_back("os0:kd/bootimage.skprx");
    lib_load_list.emplace_back("os0:kd/sysmodule.skprx");
    add_preload_module(0x00010000, SCE_SYSMODULE_INVALID, "libc", true);
    add_preload_module(0x00020000, SCE_SYSMODULE_DBG, "libdbg", false);
    add_preload_module(0x00080000, SCE_SYSMODULE_INVALID, "libshellsvc", false);
    add_preload_module(0x00100000, SCE_SYSMODULE_INVALID, "libcdlg", false);
    add_preload_module(0x00200000, SCE_SYSMODULE_FIOS2, "libfios2", true);
    add_preload_module(0x00400000, SCE_SYSMODULE_APPUTIL, "apputil", false);
    add_preload_module(0x00800000, SCE_SYSMODULE_INVALID, "libSceFt2", false);
    add_preload_module(0x01000000, SCE_SYSMODULE_INVALID, "libpvf", false);
    add_preload_module(0x02000000, SCE_SYSMODULE_PERF, "libperf", false); // if DEVELOPMENT_MODE dipsw is set

    for (const auto &module_path : lib_load_list) {
        auto res = load_module(emuenv, module_path);
        LOG_ERROR_IF(res < 0, "Failed to load preloaded module: {}. Ignoring this error.", module_path);
    }

    if ((process_preload_disabled & 0x00400000) == 0 && !is_lle_module("apputil", emuenv))
        take_room_of_module(emuenv, SCE_SYSMODULE_APPUTIL);
    // What the system takes in every program before the libraries start (measured, programs twin48 and twin49)
    {
        const Address scratch = alloc_program(emuenv.mem, guest_layout::start_scratch, "system");
        alloc_program(emuenv.mem, guest_layout::start_block, "system");
        if (scratch)
            free(emuenv.mem, scratch);
        alloc_program(emuenv.mem, guest_layout::start_last_block, "system", 0, true);
    }

    // Load taiHEN plugins configured for this title
    load_taihen_plugins_for_title(emuenv, emuenv.io.title_id);

    return Success;
}

void toggle_texture_replacement(EmuEnvState &emuenv) {
    emuenv.cfg.current_config.import_textures = !emuenv.cfg.current_config.import_textures;
    emuenv.renderer->get_texture_cache()->set_replacement_state(emuenv.cfg.current_config.import_textures, emuenv.cfg.current_config.export_textures, emuenv.cfg.current_config.export_as_png);
}

static std::vector<uint32_t> get_current_app_frame(EmuEnvState &emuenv, uint32_t &width, uint32_t &height) {
    // Dump the current frame from the emulator display
    // on the thread that draws: the pictures and the queue belong to it
    std::vector<uint32_t> frame;
    if (!emuenv.renderer || !emuenv.renderer->run_on_render_thread([&] {
            frame = emuenv.renderer->dump_frame(emuenv.display, width, height);
            return !frame.empty();
        },
            std::chrono::seconds(2)))
        return {};
    if (frame.empty() || (frame.size() != (width * height))) {
        return {};
    }

    // Force alpha channel to 255 (fully opaque) for every pixel
    for (uint32_t &pixel : frame) {
        pixel |= 0xFF000000;
    }

    return frame;
}

void take_screenshot(EmuEnvState &emuenv) {
    fs::path saved_file;
    take_screenshot(emuenv, saved_file);
}

bool take_screenshot(EmuEnvState &emuenv, fs::path &saved_file, const std::function<void()> &taken) {
    saved_file.clear();
    if (emuenv.cfg.screenshot_format == None)
        return false;

    if (emuenv.io.title_id.empty()) {
        LOG_ERROR("Trying to take a screenshot while not ingame");
        return false;
    }

    uint32_t width, height;
    auto frame = get_current_app_frame(emuenv, width, height);
    if (frame.empty()) {
        LOG_ERROR("Failed to take screenshot");
        return false;
    }

    const std::string title = string_utils::remove_special_chars(emuenv.current_app_title);
    const bool as_jpeg = emuenv.cfg.screenshot_format == JPEG;
    const fs::path save_folder = emuenv.shared_path / "screenshots" / title;
    if (taken)
        taken();
    fs::create_directories(save_folder);

    // Millisecond timestamp plus a process-wide counter: two captures in the same second
    // (or the same millisecond) must never overwrite each other.
    static std::atomic<uint32_t> screenshot_counter{ 0 };
    const auto now = std::chrono::system_clock::now();
    const auto t = std::chrono::system_clock::to_time_t(now);
    const auto millis = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000);
    struct tm localtime;
#ifdef _WIN32
    localtime_s(&localtime, &t);
#else
    localtime_r(&t, &localtime);
#endif

    const auto img_format = as_jpeg ? ".jpg" : ".png";
    const fs::path save_file = save_folder / fmt::format("{}_{:%Y-%m-%d-%H%M%S}-{:03}-{}{}", title, localtime, millis, screenshot_counter.fetch_add(1), img_format);
    constexpr int quality = 85; // google recommended value
    int written;
    if (as_jpeg)
        written = stbi_write_jpg(fs_utils::path_to_utf8(save_file).c_str(), width, height, 4, frame.data(), quality);
    else
        written = stbi_write_png(fs_utils::path_to_utf8(save_file).c_str(), width, height, 4, frame.data(), width * 4);
    if (written != 1) {
        LOG_INFO("Failed to save screenshot");
        return false;
    }
    LOG_INFO("Successfully saved screenshot to {}", save_file);
    saved_file = save_file;
    return true;
}

ExitCode load_app(int32_t &main_module_id, EmuEnvState &emuenv) {
    return load_app(main_module_id, emuenv, AppLaunchRequest{
                                                .app_path = emuenv.io.app_path,
                                            });
}

ExitCode load_app(int32_t &main_module_id, EmuEnvState &emuenv, const AppLaunchRequest &launch_request) {
    if (load_app_impl(main_module_id, emuenv, launch_request) != Success) {
        std::string message = fmt::format(fmt::runtime(lang::get(lang::str::load_app_failed_msg)), emuenv.vita_fs_path / "ux0/app" / emuenv.io.app_path / emuenv.self_path);
        LOG_ERROR(message);
        return ModuleLoadFailed;
    }

#ifndef NDEBUG
    if (emuenv.cfg.gdbstub) {
        emuenv.kernel.debugger.wait_for_debugger = true;
        server_open(emuenv);
    }
#endif

    return Success;
}

static std::vector<std::string> split(const std::string &input, const std::string &regex) {
    std::regex re(regex);
    std::sregex_token_iterator
        first{ input.begin(), input.end(), re, -1 },
        last;
    return { first, last };
}

ExitCode run_app(EmuEnvState &emuenv, int32_t main_module_id) {
    return run_app(emuenv, main_module_id, AppLaunchRequest{
                                               .app_path = emuenv.io.app_path,
                                           });
}

ExitCode run_app(EmuEnvState &emuenv, int32_t main_module_id, const AppLaunchRequest &launch_request) {
    auto entry_point = emuenv.kernel.loaded_modules[main_module_id]->info.start_entry;
    auto process_param = emuenv.kernel.process_param.get(emuenv.mem);

    SceInt32 priority = SCE_KERNEL_DEFAULT_PRIORITY_USER;
    const SceInt32 stack_size = first_thread_stack_size(emuenv);
    SceInt32 affinity = SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT;
    if (process_param) {
        auto priority_ptr = Ptr<int32_t>(process_param->main_thread_priority);
        if (priority_ptr) {
            priority = *priority_ptr.get(emuenv.mem);
        }

        auto affinity_ptr = Ptr<SceInt32>(process_param->main_thread_cpu_affinity_mask);
        if (affinity_ptr) {
            affinity = *affinity_ptr.get(emuenv.mem);
        }
    }
    if (affinity == SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT)
        affinity = static_cast<SceInt32>(emuenv.kernel.process_cpu_affinity_mask()); // the first thread is told all its cores by name (measured, program twin31)
    emuenv.kernel.first_thread_room.clear(); // the thread takes it now
    const ThreadStatePtr main_thread = emuenv.kernel.create_thread(emuenv.mem, emuenv.io.title_id.c_str(), entry_point, priority, affinity, stack_size, nullptr);
    if (!main_thread) {
        LOG_ERROR("Failed to init main thread.");
        return InitThreadFailed;
    }
    emuenv.main_thread_id = main_thread->id;

    // Run `module_start` export (entry point) of loaded libraries
    for (auto &[_, module] : emuenv.kernel.loaded_modules) {
        if (module->info.modid != main_module_id)
            start_module(emuenv, module->info);
    }

    SceKernelThreadOptParam param{ 0, 0 };
    std::vector<std::string> cfg_args;
    const auto *args = &launch_request.argv;
    if (args->empty() && !emuenv.cfg.app_args.empty()) {
        cfg_args = split(emuenv.cfg.app_args, ",\\s+");
        args = &cfg_args;
    }
    if (!args->empty()) {
        // why is this flipped
        std::vector<uint8_t> buf;
        for (const auto &arg : *args)
            buf.insert(buf.end(), arg.c_str(), arg.c_str() + arg.size() + 1);
        auto arr = Ptr<uint8_t>(alloc(emuenv.mem, static_cast<uint32_t>(buf.size()), "arg"));
        memcpy(arr.get(emuenv.mem), buf.data(), buf.size());
        param.size = static_cast<SceSize>(buf.size());
        param.attr = arr.address();
    }
    if (main_thread->start(param.size, Ptr<void>(param.attr), true) < 0) {
        LOG_ERROR("Failed to run main thread.");
        return RunThreadFailed;
    }

    start_sync_thread(emuenv);

    return Success;
}
