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

#include "SceAppUtil.h"
#include "app_util_helpers.h"
#include "save_data_file.h"
#include "save_data_write.h"

#include <app/state.h>
#include <emuenv/app_util.h>

#include <io/device.h>
#include <io/functions.h>
#include <io/io.h>
#include <io/vfs.h>

#include <packages/license.h>
#include <packages/sfo.h>

#include <util/safe_time.h>
#include <util/tracy.h>

#ifdef _WIN32
#include <winsock.h>
#else
#include <unistd.h>
#endif

#include <algorithm>
#include <cstring>

TRACY_MODULE_NAME(SceAppUtil);

template <>
std::string to_debug_str<SceSystemParamId>(const MemState &mem, SceSystemParamId type) {
    switch (type) {
    case SCE_SYSTEM_PARAM_ID_LANG:
        return "SCE_SYSTEM_PARAM_ID_LANG";
    case SCE_SYSTEM_PARAM_ID_ENTER_BUTTON:
        return "SCE_SYSTEM_PARAM_ID_ENTER_BUTTON";
    case SCE_SYSTEM_PARAM_ID_USER_NAME:
        return "SCE_SYSTEM_PARAM_ID_USER_NAME";
    case SCE_SYSTEM_PARAM_ID_DATE_FORMAT:
        return "SCE_SYSTEM_PARAM_ID_DATE_FORMAT";
    case SCE_SYSTEM_PARAM_ID_TIME_FORMAT:
        return "SCE_SYSTEM_PARAM_ID_TIME_FORMAT";
    case SCE_SYSTEM_PARAM_ID_TIME_ZONE:
        return "SCE_SYSTEM_PARAM_ID_TIME_ZONE";
    case SCE_SYSTEM_PARAM_ID_SUMMERTIME:
        return "SCE_SYSTEM_PARAM_ID_SUMMERTIME";
    case SCE_SYSTEM_PARAM_ID_MAX_VALUE:
        return "SCE_SYSTEM_PARAM_ID_MAX_VALUE";
    }
    return std::to_string(type);
}

EXPORT(int, sceAppUtilAddCookieWebBrowser) {
    TRACY_FUNC(sceAppUtilAddCookieWebBrowser);
    return UNIMPLEMENTED();
}

static bool is_addcont_exist(EmuEnvState &emuenv, const SceChar8 *path);

// Not in the vitasdk headers: the argument order mirrors sceAppUtilDrmOpen (dirName, mountPoint)
// and the mount point string is provisional. The content is reachable through the existing
// addcont0: device, which maps to ux0:addcont/<title id>.
EXPORT(int, sceAppUtilAddcontMount, const SceAppUtilDrmAddcontId *dirName, SceAppUtilMountPoint *mountPoint) {
    TRACY_FUNC(sceAppUtilAddcontMount, dirName, mountPoint);
    if (!dirName || !mountPoint)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);

    if (!app_util::addcont_dir_name_valid(reinterpret_cast<const char *>(dirName->data), sizeof(dirName->data)) || !is_addcont_exist(emuenv, dirName->data))
        return RET_ERROR(SCE_ERROR_ERRNO_ENOENT);

    std::memset(mountPoint->data, 0, sizeof(mountPoint->data));
    std::strncpy(reinterpret_cast<char *>(mountPoint->data), "addcont0:", sizeof(mountPoint->data) - 1);
    return 0;
}

EXPORT(int, sceAppUtilAddcontUmount, const SceAppUtilMountPoint *mountPoint) {
    TRACY_FUNC(sceAppUtilAddcontUmount, mountPoint);
    if (!mountPoint)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    // Provisional: the addcont0: device is always reachable, only mount points handed out by
    // sceAppUtilAddcontMount are accepted.
    if (std::strncmp(reinterpret_cast<const char *>(mountPoint->data), "addcont0:", sizeof(mountPoint->data)) != 0)
        return RET_ERROR(SCE_APPUTIL_ERROR_NOT_MOUNTED);
    return 0;
}

EXPORT(int, sceAppUtilAppEventParseGameCustomData) {
    TRACY_FUNC(sceAppUtilAppEventParseGameCustomData);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilAppEventParseIncomingDialog) {
    TRACY_FUNC(sceAppUtilAppEventParseIncomingDialog);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilAppEventParseLiveArea) {
    TRACY_FUNC(sceAppUtilAppEventParseLiveArea);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilAppEventParseNearGift) {
    TRACY_FUNC(sceAppUtilAppEventParseNearGift);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilAppEventParseNpActivity) {
    TRACY_FUNC(sceAppUtilAppEventParseNpActivity);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilAppEventParseNpAppDataMessage) {
    TRACY_FUNC(sceAppUtilAppEventParseNpAppDataMessage);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilAppEventParseNpBasicJoinablePresence) {
    TRACY_FUNC(sceAppUtilAppEventParseNpBasicJoinablePresence);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilAppEventParseNpInviteMessage) {
    TRACY_FUNC(sceAppUtilAppEventParseNpInviteMessage);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilAppEventParseScreenShotNotification) {
    TRACY_FUNC(sceAppUtilAppEventParseScreenShotNotification);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilAppEventParseSessionInvitation) {
    TRACY_FUNC(sceAppUtilAppEventParseSessionInvitation);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilAppEventParseTeleport) {
    TRACY_FUNC(sceAppUtilAppEventParseTeleport);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilAppEventParseTriggerUtil) {
    TRACY_FUNC(sceAppUtilAppEventParseTriggerUtil);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilAppEventParseWebBrowser) {
    TRACY_FUNC(sceAppUtilAppEventParseWebBrowser);
    return UNIMPLEMENTED();
}

EXPORT(SceInt32, sceAppUtilAppParamGetInt, SceAppUtilAppParamId paramId, SceInt32 *value) {
    TRACY_FUNC(sceAppUtilAppParamGetInt, paramId, value);
    if (paramId != SCE_APPUTIL_APPPARAM_ID_SKU_FLAG)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);

    if (!value)
        return RET_ERROR(SCE_APPUTIL_ERROR_NOT_INITIALIZED);

    *value = emuenv.license.rif[emuenv.io.title_id].sku_flag;

    return 0;
}

struct SceAppUtilBgdlStatus {
    SceUInt32 type;
    SceUInt32 addcontNumReady;
    SceUInt32 addcontNumNotReady;
    SceUInt32 licenseReady;
    SceChar8 reserved[28];
};
static_assert(sizeof(SceAppUtilBgdlStatus) == 44, "SceAppUtilBgdlStatus is an invalid size");

EXPORT(int, sceAppUtilBgdlGetStatus, SceAppUtilBgdlStatus *stat) {
    TRACY_FUNC(sceAppUtilBgdlGetStatus, stat);
    if (!stat)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    *stat = {}; // nothing is being downloaded for the application
    return 0;
}

// Measured on the console: the second mount and the second unmount fail.
static int mount_storage(app::ServiceState &services, bool &mounted, const char *export_name) {
    const std::lock_guard<std::mutex> lock(services.mutex);
    if (mounted)
        return RET_ERROR(SCE_APPUTIL_ERROR_BUSY);
    mounted = true;
    return 0;
}

static int unmount_storage(app::ServiceState &services, bool &mounted, const char *export_name) {
    const std::lock_guard<std::mutex> lock(services.mutex);
    if (!mounted)
        return RET_ERROR(SCE_APPUTIL_ERROR_NOT_MOUNTED);
    mounted = false;
    return 0;
}

static bool is_addcont_exist(EmuEnvState &emuenv, const SceChar8 *path) {
    const auto drm_content_id_path{ emuenv.vita_fs_path / "ux0" / emuenv.io.device_paths.addcont0 / reinterpret_cast<const char *>(path) };
    return fs_utils::is_there(drm_content_id_path) && !fs_utils::is_empty(drm_content_id_path);
}

EXPORT(SceInt32, sceAppUtilDrmClose, const SceAppUtilDrmAddcontId *dirName, const SceAppUtilMountPoint *mountPoint) {
    TRACY_FUNC(sceAppUtilDrmClose, dirName, mountPoint);
    if (!dirName)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);

    if (!is_addcont_exist(emuenv, dirName->data))
        return RET_ERROR(SCE_APPUTIL_ERROR_NOT_MOUNTED);

    return 0;
}

EXPORT(SceInt32, sceAppUtilDrmOpen, const SceAppUtilDrmAddcontId *dirName, const SceAppUtilMountPoint *mountPoint) {
    TRACY_FUNC(sceAppUtilDrmOpen, dirName, mountPoint);
    if (!dirName)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);

    if (!is_addcont_exist(emuenv, dirName->data))
        return SCE_ERROR_ERRNO_ENOENT;

    return 0;
}

// Mirrors SceAppUtilInitParam / SceAppUtilBootParam of the SDK (0x40 / 0x28 bytes).
struct SceAppUtilInitParam {
    SceSize workBufSize;
    uint8_t reserved[60];
};
static_assert(sizeof(SceAppUtilInitParam) == 0x40, "SceAppUtilInitParam is an invalid size");

struct SceAppUtilBootParam {
    SceAppUtilBootAttribute attr;
    SceUInt32 appVersion;
    uint8_t reserved[32];
};
static_assert(sizeof(SceAppUtilBootParam) == 0x28, "SceAppUtilBootParam is an invalid size");

EXPORT(int, sceAppUtilInit, const SceAppUtilInitParam *initParam, SceAppUtilBootParam *bootParam) {
    TRACY_FUNC(sceAppUtilInit, initParam, bootParam);
    if (!initParam || !bootParam)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);

    const std::lock_guard<std::mutex> lock(emuenv.app.services.mutex);
    // Measured on the console: a second call succeeds too, and one shutdown ends them all. Unity calls it twice and
    // stops itself when the second one fails.
    emuenv.app.services.apputil_inited = true;

    // The emulator always starts the title normally (attr 0): LiveArea launch attributes are never set,
    // and the app version is derived from APP_VER (provisional encoding, see boot_param_app_version).
    *bootParam = {};
    bootParam->attr = 0;
    bootParam->appVersion = app_util::boot_param_app_version(emuenv.app_info.app_version);
    return 0;
}

EXPORT(int, sceAppUtilLaunchWebBrowser) {
    TRACY_FUNC(sceAppUtilLaunchWebBrowser);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilMusicMount) {
    TRACY_FUNC(sceAppUtilMusicMount);
    return mount_storage(emuenv.app.services, emuenv.app.services.music_mounted, export_name);
}

EXPORT(int, sceAppUtilMusicUmount) {
    TRACY_FUNC(sceAppUtilMusicUmount);
    return unmount_storage(emuenv.app.services, emuenv.app.services.music_mounted, export_name);
}

EXPORT(int, sceAppUtilPhotoMount) {
    TRACY_FUNC(sceAppUtilPhotoMount);
    return mount_storage(emuenv.app.services, emuenv.app.services.photo_mounted, export_name);
}

EXPORT(int, sceAppUtilPhotoUmount) {
    TRACY_FUNC(sceAppUtilPhotoUmount);
    return unmount_storage(emuenv.app.services, emuenv.app.services.photo_mounted, export_name);
}

EXPORT(int, sceAppUtilPspSaveDataGetDirNameList) {
    TRACY_FUNC(sceAppUtilPspSaveDataGetDirNameList);
    return UNIMPLEMENTED();
}

EXPORT(int, sceAppUtilPspSaveDataLoad) {
    TRACY_FUNC(sceAppUtilPspSaveDataLoad);
    return UNIMPLEMENTED();
}

// The emulator does not generate app events (LiveArea launches, invitations, ...): report "no
// event" with the whole 0x404-byte structure cleared. Event type 0 is the "nothing" type.
struct SceAppUtilAppEventParam {
    SceAppUtilAppEventType type;
    uint8_t dat[1024];
};
static_assert(sizeof(SceAppUtilAppEventParam) == 0x404, "SceAppUtilAppEventParam is an invalid size");

// the answer of the application manager, handed on by the library as it is
constexpr uint32_t SCE_APPMGR_ERROR_NO_EVENT = 0x80802015;

EXPORT(int, sceAppUtilReceiveAppEvent, SceAppUtilAppEventParam *eventParam) {
    TRACY_FUNC(sceAppUtilReceiveAppEvent, eventParam);
    if (!eventParam)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    std::memset(eventParam, 0, sizeof(*eventParam));

    // Measured on the console: the first event is the start of the game itself, then there are none, which is an error. Games ask until they
    // get one.
    const std::lock_guard<std::mutex> lock(emuenv.app.services.mutex);
    if (!emuenv.app.services.start_event_waiting)
        return static_cast<int>(SCE_APPMGR_ERROR_NO_EVENT);
    emuenv.app.services.start_event_waiting = false;
    const std::string start = "psgm:play?titleid=" + emuenv.io.title_id;
    std::memcpy(eventParam->dat, start.data(), std::min(start.size(), sizeof(eventParam->dat) - 1));
    return 0;
}

EXPORT(int, sceAppUtilResetCookieWebBrowser) {
    TRACY_FUNC(sceAppUtilResetCookieWebBrowser);
    return UNIMPLEMENTED();
}

std::string construct_savedata0_path(const std::string &data, const char *ext) {
    return device::construct_normalized_path(VitaIoDevice::savedata0, data, ext);
}

std::string construct_slotparam_path(const unsigned int data) {
    return construct_savedata0_path("SlotParam_" + std::to_string(data), "bin");
}

static std::string slotparam_path(const VitaIoDevice device, const unsigned int id) {
    return device::construct_normalized_path(device, "SlotParam_" + std::to_string(id), "bin");
}

// Slots are looked at in the game's own save (no mount point or "savedata0:") and in the mounted one of another title ("savedata1:").
static int slot_device(const EmuEnvState &emuenv, const SceAppUtilMountPoint *mount_point, VitaIoDevice &device) {
    device = VitaIoDevice::savedata0;
    if (!mount_point)
        return 0;
    const auto *text = reinterpret_cast<const char *>(mount_point->data);
    const std::string_view name(text, strnlen(text, sizeof(mount_point->data)));
    if (name == "savedata1:")
        device = VitaIoDevice::savedata1;
    else if (name != "savedata0:")
        return SCE_APPUTIL_ERROR_PARAMETER;
    return device == VitaIoDevice::savedata1 && emuenv.io.device_paths.savedata1.empty() ? SCE_APPUTIL_ERROR_NOT_MOUNTED : 0;
}

// Everything below was measured on the console with programs twin25 and twin26.
static bool read_slot(EmuEnvState &emuenv, const char *export_name, const unsigned int id, SceAppUtilSaveDataSlotParam &param, const VitaIoDevice device = VitaIoDevice::savedata0) {
    const SceUID fd = open_file(emuenv.io, slotparam_path(device, id).c_str(), SCE_O_RDONLY, emuenv.vita_fs_path, export_name);
    if (fd < 0)
        return false;
    param = {};
    if (read_file(&param, emuenv.io, fd, sizeof(param), export_name) != static_cast<int>(sizeof(param)))
        param = {}; // a file cut short is a slot without a description
    close_file(emuenv.io, fd, export_name);
    return true;
}

// The time of a slot is always the time of the last change, whatever the game gives.
static bool write_slot(EmuEnvState &emuenv, const char *export_name, const unsigned int id, SceAppUtilSaveDataSlotParam param) {
    const std::time_t time = std::time(nullptr);
    tm local = {};
    SAFE_LOCALTIME(&time, &local);
    SceDateTime modified = {};
    modified.year = local.tm_year + 1900;
    modified.month = local.tm_mon + 1;
    modified.day = local.tm_mday;
    modified.hour = local.tm_hour;
    modified.minute = local.tm_min;
    modified.second = local.tm_sec;
    param.modifiedTime = modified;

    const SceUID fd = open_file(emuenv.io, construct_slotparam_path(id).c_str(), SCE_O_WRONLY | SCE_O_CREAT, emuenv.vita_fs_path, export_name, true);
    if (fd < 0)
        return false;
    const int written = write_file(fd, &param, sizeof(param), emuenv.io, export_name);
    return close_file(emuenv.io, fd, export_name) >= 0 && written == static_cast<int>(sizeof(param));
}

// Every text of a description has to end inside its field.
static bool slot_texts_end(const SceAppUtilSaveDataSlotParam &param) {
    const auto ends = [](const auto &text) { return memchr(text, 0, sizeof(text)) != nullptr; };
    return ends(param.title) && ends(param.subTitle) && ends(param.detail) && ends(param.iconPath);
}

EXPORT(int, sceAppUtilSaveDataDataRemove, SceAppUtilSaveDataFileSlot *slot, SceAppUtilSaveDataRemoveItem *files, unsigned int fileNum, SceAppUtilMountPoint *mountPoint) {
    TRACY_FUNC(sceAppUtilSaveDataDataRemove, slot, files, fileNum, mountPoint);

    if (!files || fileNum == 0 || (slot && (slot->id >= SCE_APPUTIL_SAVEDATA_SLOT_MAX)))
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);

    // With the default mode the slot goes too, so there is nothing to describe any more.
    const bool slot_goes = slot && files[0].mode == SCE_APPUTIL_SAVEDATA_DATA_REMOVE_MODE_DEFAULT;
    if (slot_goes && slot->slotParam)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    for (unsigned int i = 0; i < fileNum; i++) {
        if (!files[i].dataPath || files[i].mode < SCE_APPUTIL_SAVEDATA_DATA_REMOVE_MODE_DEFAULT || files[i].mode > SCE_APPUTIL_SAVEDATA_DATA_REMOVE_MODE_NO_SLOT)
            return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    }

    for (unsigned int i = 0; i < fileNum; i++) {
        const auto file = fs::path(construct_savedata0_path(files[i].dataPath.get(emuenv.mem)));
        if (fs_utils::is_file(file)) {
            remove_file(emuenv.io, file.string().c_str(), emuenv.vita_fs_path, export_name);
        } else
            remove_dir(emuenv.io, file.string().c_str(), emuenv.vita_fs_path, export_name, true);
    }

    if (slot_goes) {
        remove_file(emuenv.io, construct_slotparam_path(slot->id).c_str(), emuenv.vita_fs_path, export_name);
    } else if (slot && slot->slotParam) {
        SceAppUtilSaveDataSlotParam param;
        if (read_slot(emuenv, export_name, slot->id, param)) { // only a slot that is there gets the new description
            param = *slot->slotParam.get(emuenv.mem);
            param.status = 0;
            write_slot(emuenv, export_name, slot->id, param);
        }
    }

    return 0;
}

EXPORT(int, sceAppUtilSaveDataDataSave, SceAppUtilSaveDataFileSlot *slot, SceAppUtilSaveDataDataSaveItem *files, unsigned int fileNum, SceAppUtilMountPoint *mountPoint, SceSize *requiredSizeKiB) {
    TRACY_FUNC(sceAppUtilSaveDataDataSave, slot, files, fileNum, mountPoint, requiredSizeKiB);

    if (slot && (slot->id >= SCE_APPUTIL_SAVEDATA_SLOT_MAX))
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);

    if (fileNum && !files)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);

    // The slot is looked at first: nothing is written when it is wrong.
    SceAppUtilSaveDataSlotParam slot_param{};
    if (slot) {
        if (slot->slotParam) {
            slot_param = *slot->slotParam.get(emuenv.mem);
            if (!slot_texts_end(slot_param))
                return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
        } else if (!read_slot(emuenv, export_name, slot->id, slot_param)) {
            return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
        }
        slot_param.status = 0;
    }
    for (unsigned int i = 0; i < fileNum; i++) {
        if (files[i].mode < SCE_APPUTIL_SAVEDATA_DATA_SAVE_MODE_FILE || files[i].mode > SCE_APPUTIL_SAVEDATA_DATA_SAVE_MODE_DIRECTORY)
            return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    }

    if (requiredSizeKiB)
        // requiredSizeKiB must be set to 0 if there is enough space available
        *requiredSizeKiB = 0;

    for (unsigned int i = 0; i < fileNum; i++) {
        if (!files[i].dataPath)
            return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
        const auto file_path = construct_savedata0_path(files[i].dataPath.get(emuenv.mem));
        switch (files[i].mode) {
        case SCE_APPUTIL_SAVEDATA_DATA_SAVE_MODE_DIRECTORY:
            create_dir(emuenv.io, file_path.c_str(), 0777, emuenv.vita_fs_path, export_name);
            break;
        case SCE_APPUTIL_SAVEDATA_DATA_SAVE_MODE_FILE_TRUNCATE:
        case SCE_APPUTIL_SAVEDATA_DATA_SAVE_MODE_FILE:
        default: {
            const auto mode = files[i].mode == SCE_APPUTIL_SAVEDATA_DATA_SAVE_MODE_FILE_TRUNCATE ? app_util::SaveWriteMode::FileTruncate : app_util::SaveWriteMode::File;
            app_util::HostFile ops{ emuenv, export_name, file_path };
            switch (app_util::save_data_write(ops, mode, files[i].buf ? files[i].buf.get(emuenv.mem) : nullptr, files[i].bufSize, static_cast<std::uint64_t>(files[i].offset))) {
            case app_util::SaveWriteResult::Ok:
                break;
            case app_util::SaveWriteResult::BadParameter:
                return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
            case app_util::SaveWriteResult::IoError:
                return RET_ERROR(SCE_APPUTIL_ERROR_SAVEDATA_NO_SPACE_FS);
            }
            break;
        }
        }
    }

    if (slot && !write_slot(emuenv, export_name, slot->id, slot_param))
        return RET_ERROR(SCE_APPUTIL_ERROR_SAVEDATA_NO_SPACE_FS);

    return 0;
}

EXPORT(int, sceAppUtilSaveDataGetQuota, SceSize *quotaSizeKiB, SceSize *usedSizeKiB, const SceAppUtilMountPoint *mountPoint) {
    TRACY_FUNC(sceAppUtilSaveDataGetQuota, quotaSizeKiB, usedSizeKiB, mountPoint);

    if (!quotaSizeKiB && !usedSizeKiB)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);

    // Quota from SFO
    if (quotaSizeKiB) {
        std::string savedata_max_size;

        if (!sfo::get_data_by_key(savedata_max_size, emuenv.sfo_handle, "SAVEDATA_MAX_SIZE"))
            savedata_max_size = "0";

        *quotaSizeKiB = static_cast<SceSize>(std::strtoul(savedata_max_size.c_str(), nullptr, 10));
    }

    // Used size from VFS
    if (usedSizeKiB) {
        *usedSizeKiB = vfs::get_directory_used_size(VitaIoDevice::ux0, emuenv.io.device_paths.savedata0, emuenv.vita_fs_path) / KiB(1);

        // Clamp used size to quota
        if (quotaSizeKiB && (*quotaSizeKiB > 0) && (*usedSizeKiB > *quotaSizeKiB))
            *usedSizeKiB = *quotaSizeKiB;
    }

    return 0;
}

// Checks as in apputil.suprx, answers as measured on the console (twin56): a title without a save is a wrong parameter.
// Whether the passcode is that of the other title cannot be known here.
EXPORT(int, sceAppUtilSaveDataMount, const char *titleId, const char *passcode) {
    TRACY_FUNC(sceAppUtilSaveDataMount, titleId, passcode);
    if (!app_util::is_title_id(titleId) || !app_util::is_passcode(passcode))
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    if (!emuenv.io.device_paths.savedata1.empty())
        return RET_ERROR(SCE_APPUTIL_ERROR_BUSY);
    if (!mount_savedata(emuenv.io, emuenv.vita_fs_path, titleId))
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    LOG_INFO("The save of {} is mounted as savedata1:", titleId);
    return 0;
}

EXPORT(int, sceAppUtilSaveDataSlotCreate, unsigned int slotId, SceAppUtilSaveDataSlotParam *param, SceAppUtilMountPoint *mountPoint) {
    TRACY_FUNC(sceAppUtilSaveDataSlotCreate, slotId, param, mountPoint);
    if (slotId >= SCE_APPUTIL_SAVEDATA_SLOT_MAX || !param || !slot_texts_end(*param))
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    SceAppUtilSaveDataSlotParam stored;
    if (read_slot(emuenv, export_name, slotId, stored))
        return RET_ERROR(SCE_APPUTIL_ERROR_SAVEDATA_SLOT_EXISTS);
    if (!write_slot(emuenv, export_name, slotId, *param))
        return RET_ERROR(SCE_APPUTIL_ERROR_SAVEDATA_NO_SPACE_FS);
    return 0;
}

EXPORT(int, sceAppUtilSaveDataSlotDelete, unsigned int slotId, SceAppUtilMountPoint *mountPoint) {
    TRACY_FUNC(sceAppUtilSaveDataSlotDelete, slotId, mountPoint);
    if (slotId >= SCE_APPUTIL_SAVEDATA_SLOT_MAX)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    SceAppUtilSaveDataSlotParam stored;
    if (!read_slot(emuenv, export_name, slotId, stored))
        return RET_ERROR(SCE_APPUTIL_ERROR_SAVEDATA_SLOT_NOT_FOUND);
    remove_file(emuenv.io, construct_slotparam_path(slotId).c_str(), emuenv.vita_fs_path, export_name);
    return 0;
}

EXPORT(int, sceAppUtilSaveDataSlotGetParam, unsigned int slotId, SceAppUtilSaveDataSlotParam *param, SceAppUtilMountPoint *mountPoint) {
    TRACY_FUNC(sceAppUtilSaveDataSlotGetParam, slotId, param, mountPoint);
    if (slotId >= SCE_APPUTIL_SAVEDATA_SLOT_MAX || !param)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    VitaIoDevice device;
    if (const int refused = slot_device(emuenv, mountPoint, device); refused < 0)
        return RET_ERROR(refused);
    SceAppUtilSaveDataSlotParam stored{};
    const bool found = read_slot(emuenv, export_name, slotId, stored, device);
    *param = stored; // an empty description when there is no such slot
    return found ? 0 : RET_ERROR(SCE_APPUTIL_ERROR_SAVEDATA_SLOT_NOT_FOUND);
}

EXPORT(SceInt32, sceAppUtilSaveDataSlotSearch, SceAppUtilWorkBuffer *workBuf, const SceAppUtilSaveDataSlotSearchCond *cond,
    SceAppUtilSlotSearchResult *result, const SceAppUtilMountPoint *mountPoint) {
    TRACY_FUNC(sceAppUtilSaveDataSlotSearch, workBuf, cond, result, mountPoint);

    if (!cond || !result || !workBuf || !workBuf->buf)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    const bool known = (cond->type == SCE_APPUTIL_SAVEDATA_SLOT_SEARCH_TYPE_EXIST_SLOT || cond->type == SCE_APPUTIL_SAVEDATA_SLOT_SEARCH_TYPE_EMPTY_SLOT)
        && cond->key >= SCE_APPUTIL_SAVEDATA_SLOT_SORT_KEY_SLOT_ID && cond->key <= SCE_APPUTIL_SAVEDATA_SLOT_SORT_KEY_MODIFIED_TIME
        && (cond->order == SCE_APPUTIL_SAVEDATA_SLOT_SORT_TYPE_ASCENT || cond->order == SCE_APPUTIL_SAVEDATA_SLOT_SORT_TYPE_DESCENT);
    if (!known || cond->range == 0 || cond->range > SCE_APPUTIL_SAVEDATA_SLOT_MAX || cond->from > SCE_APPUTIL_SAVEDATA_SLOT_MAX - cond->range
        || workBuf->bufSize < cond->range * sizeof(SceAppUtilSaveDataSlot))
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);

    VitaIoDevice device;
    if (const int refused = slot_device(emuenv, mountPoint, device); refused < 0)
        return RET_ERROR(refused);

    result->slotList = Ptr<SceAppUtilSaveDataSlot>(workBuf->buf.address());

    // Collect the matching slots in id order, then order them by the requested key.
    std::vector<app_util::SlotEntry> hits;
    const SceUInt32 first = cond->from;
    const SceUInt32 last = static_cast<SceUInt32>(std::min<uint64_t>(static_cast<uint64_t>(cond->from) + cond->range, SCE_APPUTIL_SAVEDATA_SLOT_MAX));
    for (SceUInt32 i = first; i < last; i++) {
        const auto fd = open_file(emuenv.io, slotparam_path(device, i).c_str(), SCE_O_RDONLY, emuenv.vita_fs_path, export_name);
        switch (cond->type) {
        case SCE_APPUTIL_SAVEDATA_SLOT_SEARCH_TYPE_EXIST_SLOT:
            if (fd >= 0) {
                SceAppUtilSaveDataSlotParam param{};
                read_file(&param, emuenv.io, fd, sizeof(SceAppUtilSaveDataSlotParam), export_name);
                app_util::SlotEntry entry;
                entry.id = i;
                entry.status = param.status;
                entry.user_param = param.userParam;
                entry.size_kib = static_cast<std::uint32_t>(param.sizeKiB);
                entry.modified_key = app_util::modified_time_key(param.modifiedTime.year, param.modifiedTime.month, param.modifiedTime.day,
                    param.modifiedTime.hour, param.modifiedTime.minute, param.modifiedTime.second, param.modifiedTime.microsecond);
                hits.push_back(entry);
            }
            break;
        case SCE_APPUTIL_SAVEDATA_SLOT_SEARCH_TYPE_EMPTY_SLOT:
            if (fd < 0) {
                app_util::SlotEntry entry;
                entry.id = i;
                hits.push_back(entry);
            }
            break;
        default: break;
        }

        if (fd >= 0)
            close_file(emuenv.io, fd, export_name);
    }

    // Empty slots carry no parameters: only the slot id order is meaningful for them.
    const int sort_key = cond->type == SCE_APPUTIL_SAVEDATA_SLOT_SEARCH_TYPE_EMPTY_SLOT ? app_util::SORT_KEY_SLOT_ID : static_cast<int>(cond->key);
    app_util::sort_slots(hits, sort_key, static_cast<int>(cond->order));

    result->hitNum = static_cast<SceUInt32>(hits.size());
    auto slotList = result->slotList.get(emuenv.mem);
    if (slotList) {
        for (size_t n = 0; n < hits.size(); n++) {
            slotList[n].id = hits[n].id;
            slotList[n].status = hits[n].status;
            slotList[n].userParam = hits[n].user_param;
            slotList[n].emptyParam = Ptr<SceAppUtilSaveDataSlotEmptyParam>(0);
        }
        // the rest of the list up to the range asked for is marked as no slot; the pointer in it is left alone
        for (size_t n = hits.size(); n < cond->range; n++) {
            slotList[n].id = static_cast<SceAppUtilSaveDataSlotId>(-1);
            slotList[n].status = 0;
            slotList[n].userParam = 0;
        }
    }

    return 0;
}

EXPORT(SceInt32, sceAppUtilSaveDataSlotSetParam, SceAppUtilSaveDataSlotId slotId, SceAppUtilSaveDataSlotParam *param, SceAppUtilMountPoint *mountPoint) {
    TRACY_FUNC(sceAppUtilSaveDataSlotSetParam, slotId, param, mountPoint);
    if (slotId >= SCE_APPUTIL_SAVEDATA_SLOT_MAX || !param || !slot_texts_end(*param))
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    SceAppUtilSaveDataSlotParam stored;
    if (!read_slot(emuenv, export_name, slotId, stored))
        return RET_ERROR(SCE_APPUTIL_ERROR_SAVEDATA_SLOT_NOT_FOUND);
    if (!write_slot(emuenv, export_name, slotId, *param))
        return RET_ERROR(SCE_APPUTIL_ERROR_SAVEDATA_NO_SPACE_FS);
    return 0;
}

EXPORT(int, sceAppUtilSaveDataUmount) {
    TRACY_FUNC(sceAppUtilSaveDataUmount);
    return unmount_savedata(emuenv.io) ? 0 : RET_ERROR(SCE_APPUTIL_ERROR_NOT_MOUNTED);
}

// What was never written reads as zeros.
static std::vector<char> read_safe_memory(EmuEnvState &emuenv, const char *export_name) {
    std::vector<char> safe_mem(SCE_APPUTIL_SAFEMEMORY_MEMORY_SIZE);
    const auto fd = open_file(emuenv.io, construct_savedata0_path("sce_sys/safemem", "dat").c_str(), SCE_O_RDONLY, emuenv.vita_fs_path, export_name);
    if (fd >= 0) {
        read_file(safe_mem.data(), emuenv.io, fd, SCE_APPUTIL_SAFEMEMORY_MEMORY_SIZE, export_name);
        close_file(emuenv.io, fd, export_name);
    }
    return safe_mem;
}

static bool in_safe_memory(const void *buf, const SceSize size, const SceOff offset) {
    return buf && offset >= 0 && offset <= SCE_APPUTIL_SAFEMEMORY_MEMORY_SIZE && size <= SCE_APPUTIL_SAFEMEMORY_MEMORY_SIZE - offset;
}

EXPORT(SceInt32, sceAppUtilLoadSafeMemory, void *buf, SceSize bufSize, SceOff offset) {
    TRACY_FUNC(sceAppUtilLoadSafeMemory, buf, bufSize, offset);
    if (!in_safe_memory(buf, bufSize, offset))
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);

    const auto safe_mem = read_safe_memory(emuenv, export_name);
    memcpy(buf, safe_mem.data() + offset, bufSize);
    return bufSize;
}

EXPORT(SceInt32, sceAppUtilSaveSafeMemory, const void *buf, SceSize bufSize, SceOff offset) {
    TRACY_FUNC(sceAppUtilSaveSafeMemory, buf, bufSize, offset);
    if (!in_safe_memory(buf, bufSize, offset))
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);

    auto safe_mem = read_safe_memory(emuenv, export_name);
    memcpy(safe_mem.data() + offset, buf, bufSize);
    const auto fd = open_file(emuenv.io, construct_savedata0_path("sce_sys/safemem", "dat").c_str(), SCE_O_WRONLY | SCE_O_CREAT, emuenv.vita_fs_path, export_name, true);
    if (fd < 0)
        return RET_ERROR(SCE_APPUTIL_ERROR_SAVEDATA_NO_SPACE_FS);
    const int written = write_file(fd, safe_mem.data(), SCE_APPUTIL_SAFEMEMORY_MEMORY_SIZE, emuenv.io, export_name);
    if (close_file(emuenv.io, fd, export_name) < 0 || written != static_cast<int>(SCE_APPUTIL_SAFEMEMORY_MEMORY_SIZE))
        return RET_ERROR(SCE_APPUTIL_ERROR_SAVEDATA_NO_SPACE_FS);
    return bufSize;
}

EXPORT(int, sceAppUtilShutdown) {
    TRACY_FUNC(sceAppUtilShutdown);
    const std::lock_guard<std::mutex> lock(emuenv.app.services.mutex);
    if (!emuenv.app.services.apputil_inited)
        return RET_ERROR(SCE_APPUTIL_ERROR_NOT_INITIALIZED);
    emuenv.app.services.apputil_inited = false;
    return 0;
}

EXPORT(int, sceAppUtilStoreBrowse) {
    TRACY_FUNC(sceAppUtilStoreBrowse);
    return UNIMPLEMENTED();
}

EXPORT(SceInt32, sceAppUtilSystemParamGetInt, SceSystemParamId paramId, SceInt32 *value) {
    TRACY_FUNC(sceAppUtilSystemParamGetInt, paramId, value);
    if (!value)
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);

    switch (paramId) {
    case SCE_SYSTEM_PARAM_ID_LANG:
        *value = (SceSystemParamLang)emuenv.cfg.current_config.sys_lang;
        LOG_INFO("sceAppUtilSystemParamGetInt(LANG) -> {} (per-game={}, global={})",
            *value, emuenv.cfg.current_config.sys_lang, emuenv.cfg.sys_lang);
        return 0;
    case SCE_SYSTEM_PARAM_ID_ENTER_BUTTON:
        *value = (SceSystemParamEnterButtonAssign)emuenv.cfg.current_config.sys_button;
        return 0;
    case SCE_SYSTEM_PARAM_ID_DATE_FORMAT:
        *value = (SceSystemParamDateFormat)emuenv.cfg.current_config.sys_date_format;
        return 0;
    case SCE_SYSTEM_PARAM_ID_TIME_FORMAT:
        *value = (SceSystemParamTimeFormat)emuenv.cfg.current_config.sys_time_format;
        return 0;
    case SCE_SYSTEM_PARAM_ID_TIME_ZONE:
    case SCE_SYSTEM_PARAM_ID_SUMMERTIME: {
        // Generic: derived from the host clock (current offset from UTC and its DST flag).
        const std::time_t now = std::time(nullptr);
        tm local = {};
        SAFE_LOCALTIME(&now, &local);
        const auto offset = app_util::utc_offset_seconds(static_cast<std::int64_t>(now), local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
            local.tm_hour, local.tm_min, local.tm_sec);
        const auto params = app_util::time_zone_params(offset, local.tm_isdst > 0);
        *value = paramId == SCE_SYSTEM_PARAM_ID_TIME_ZONE ? params.time_zone_minutes : params.summertime;
        return 0;
    }
    default:
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    }
}

EXPORT(int, sceAppUtilSystemParamGetString, unsigned int paramId, SceChar8 *buf, SceSize bufSize) {
    TRACY_FUNC(sceAppUtilSystemParamGetString, paramId, buf, bufSize);
    switch (paramId) {
    case SCE_SYSTEM_PARAM_ID_USER_NAME: {
        if (buf == nullptr || bufSize < SCE_SYSTEM_PARAM_USERNAME_MAXSIZE) {
            return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
        }
        // copy user name into buf with size SCE_SYSTEM_PARAM_USERNAME_MAXSIZE or bufSize, whichever is smaller
        const auto copySize = std::min(bufSize, static_cast<unsigned int>(SCE_SYSTEM_PARAM_USERNAME_MAXSIZE));
        std::strncpy(reinterpret_cast<char *>(buf), emuenv.io.user_name.c_str(), copySize - 1);
        buf[copySize - 1] = '\0';
        // fallback to hostname
        if (buf[0] == '\0') {
            char devname[SCE_SYSTEM_PARAM_USERNAME_MAXSIZE];
            if (gethostname(devname, SCE_SYSTEM_PARAM_USERNAME_MAXSIZE) == 0) {
                std::strncpy(reinterpret_cast<char *>(buf), devname, copySize - 1);
                buf[copySize - 1] = '\0';
            }
            // double fallback to the default player name
            if (buf[0] == '\0') {
                std::strncpy(reinterpret_cast<char *>(buf), "EmuCore", copySize - 1);
                buf[copySize - 1] = '\0';
            }
        }
        break;
    }
    default:
        return RET_ERROR(SCE_APPUTIL_ERROR_PARAMETER);
    }
    return 0;
}
