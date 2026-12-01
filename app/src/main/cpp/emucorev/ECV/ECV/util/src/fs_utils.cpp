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

#include <util/fs.h>
#include <util/string_utils.h>

#ifdef __ANDROID__
#include <util/android_jni.h>

#include <android/asset_manager.h>
#endif

#include <fstream>

namespace fs_utils {

fs::path construct_file_name(const fs::path &base_path, const fs::path &folder_path, const fs::path &file_name, const fs::path &extension) {
    fs::path full_file_path{ base_path / folder_path / file_name };
    if (!extension.empty())
        full_file_path.replace_extension(extension);

    return full_file_path.generic_path();
}

std::string path_to_utf8(const fs::path &path) {
    if constexpr (sizeof(fs::path::value_type) == sizeof(wchar_t)) {
        return string_utils::wide_to_utf(path.wstring());
    } else {
        return path.string();
    }
}

fs::path utf8_to_path(const std::string &str) {
    if constexpr (sizeof(fs::path::value_type) == sizeof(wchar_t)) {
        return fs::path{ string_utils::utf_to_wide(str) };
    } else {
        return fs::path{ str };
    }
}

fs::path path_concat(const fs::path &path1, const fs::path &path2) {
    return fs::path{ path1.native() + path2.native() };
}

void dump_data(const fs::path &path, const void *data, const std::streamsize size) {
    fs::ofstream of{ path, fs::ofstream::binary };
    if (!of.fail()) {
        of.write(static_cast<const char *>(data), size);
        of.close();
    }
}
template <typename T>
static bool read_data(const fs::path &path, std::vector<T> &data) {
    data.clear();
    static_assert(sizeof(T) == 1);
    {
        fs::ifstream file(path, std::ios::binary | std::ios::ate);
        if (file) {
            const std::streamoff size = file.tellg();
            if (size <= 0)
                return false;
            data.resize(static_cast<size_t>(size));
            file.seekg(0);
            if (!file.read(reinterpret_cast<char *>(data.data()), size)) {
                data.clear();
                return false;
            }
            return true;
        }
    }
#ifdef __ANDROID__
    // Files bundled in the APK (shaders-builtin, icons) are addressed by their relative path.
    if (AAssetManager *assets = ecv::android_jni::asset_manager()) {
        std::string name = fs_utils::path_to_utf8(path);
        if (name.starts_with("./"))
            name.erase(0, 2);
        if (AAsset *asset = AAssetManager_open(assets, name.c_str(), AASSET_MODE_BUFFER)) {
            const off_t size = AAsset_getLength(asset);
            bool ok = size > 0;
            if (ok) {
                data.resize(static_cast<size_t>(size));
                ok = AAsset_read(asset, data.data(), static_cast<size_t>(size)) == size;
            }
            AAsset_close(asset);
            if (!ok)
                data.clear();
            return ok;
        }
    }
#endif
    return false;
}

bool read_data(const fs::path &path, std::vector<uint8_t> &data) { return read_data<uint8_t>(path, data); }
bool read_data(const fs::path &path, std::vector<int8_t> &data) { return read_data<int8_t>(path, data); }
bool read_data(const fs::path &path, std::vector<char> &data) { return read_data<char>(path, data); }

bool copy_directory_contents(const fs::path &src_path, const fs::path &dst_path, const fs::copy_options options) {
    try {
        if (!fs::is_directory(src_path))
            return false;

        fs::create_directories(dst_path);

        for (const auto &src : fs::recursive_directory_iterator(src_path)) {
            const auto relative_path = fs::relative(src.path(), src_path);
            const auto output_path = dst_path / relative_path;

            if (fs::is_directory(src)) {
                fs::create_directories(output_path);
            } else if (fs::is_regular_file(src)) {
                fs::create_directories(output_path.parent_path());
                fs::copy_file(src.path(), output_path, options);
            }
        }

        return true;
    } catch (const std::exception &) {
        return false;
    }
}

} // namespace fs_utils
