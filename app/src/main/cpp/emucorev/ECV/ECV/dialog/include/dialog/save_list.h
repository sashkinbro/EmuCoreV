// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

#pragma once

#include <dialog/types.h>
#include <emuenv/app_util.h>
#include <util/types.h>

#include <cstdint>
#include <tuple>
#include <vector>

// The list of saves of the system, as libcdlg_savedata.suprx of the firmware treats what a game asks for.
namespace save_list {

// -1 is a place without a slot: Sorcery Saga begins its list with one. Every other number has to be a slot
constexpr bool slot_id_allowed(const uint32_t id) {
    return id < SCE_APPUTIL_SAVEDATA_SLOT_MAX || id == 0xFFFFFFFF;
}

struct Row {
    uint32_t id = 0;
    bool has_data = false;
    SceDateTime date{};
};

// The row the list opens on. A wish no row fulfils leaves the first one
inline int focused_row(const std::vector<Row> &rows, const uint32_t wish, const uint32_t wished_id) {
    const auto time = [](const Row &row) {
        const SceDateTime &d = row.date;
        return std::make_tuple(d.year, d.month, d.day, d.hour, d.minute, d.second, d.microsecond);
    };
    int found = -1;
    for (int i = 0; i < static_cast<int>(rows.size()); i++) {
        const Row &row = rows[i];
        bool take = false;
        switch (wish) {
        case SCE_SAVEDATA_DIALOG_FOCUS_POS_LISTTAIL: take = true; break;
        case SCE_SAVEDATA_DIALOG_FOCUS_POS_EMPTYHEAD: take = !row.has_data && found < 0; break;
        case SCE_SAVEDATA_DIALOG_FOCUS_POS_EMPTYTAIL: take = !row.has_data; break;
        case SCE_SAVEDATA_DIALOG_FOCUS_POS_DATAHEAD: take = row.has_data && found < 0; break;
        case SCE_SAVEDATA_DIALOG_FOCUS_POS_DATATAIL: take = row.has_data; break;
        case SCE_SAVEDATA_DIALOG_FOCUS_POS_DATALATEST: take = row.has_data && (found < 0 || time(row) > time(rows[found])); break;
        case SCE_SAVEDATA_DIALOG_FOCUS_POS_DATAOLDEST: take = row.has_data && (found < 0 || time(row) < time(rows[found])); break;
        case SCE_SAVEDATA_DIALOG_FOCUS_POS_ID: take = row.id == wished_id && found < 0; break;
        default: break;
        }
        if (take)
            found = i;
    }
    return found < 0 ? 0 : found;
}

} // namespace save_list
