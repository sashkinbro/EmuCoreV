// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

#pragma once

#include <dialog/types.h>

#include <cstdint>
#include <cstdio>
#include <string>

// The window "could not save" of the system. A game may open its dialog with it at once (Uncharted when its save cannot be written)
// or bring it into an open one. It always has its text and its button: without them nobody can close it and the game waits for ever.
namespace save_error {

struct Texts {
    std::string save;
    std::string load;
    std::string erase;
    std::string ok;
};

inline std::string text(const uint32_t display_type, const int32_t code, const Texts &texts) {
    char number[16];
    std::snprintf(number, sizeof(number), "0x%08X", static_cast<uint32_t>(code));
    const std::string &what = display_type == SCE_SAVEDATA_DIALOG_TYPE_LOAD ? texts.load
        : display_type == SCE_SAVEDATA_DIALOG_TYPE_DELETE                   ? texts.erase
                                                                            : texts.save;
    return what + "\n(" + number + ")";
}

template <typename State>
void fill(State &window, const int32_t code, const Texts &texts) {
    window.mode_to_display = SCE_SAVEDATA_DIALOG_MODE_FIXED;
    window.has_progress_bar = false;
    window.msg = text(window.display_type, code, texts);
    window.btn_num = 1;
    window.btn[0] = texts.ok;
    window.btn_val[0] = SCE_SAVEDATA_DIALOG_BUTTON_ID_OK;
}

} // namespace save_error
