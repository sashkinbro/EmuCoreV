#pragma once

#include <patch/patch.h>

#include <cstdint>
#include <string>
#include <vector>

// Frame-rate patches in the VitaGrafix patchlist format (https://github.com/Electry/VitaGrafixPatchlist).
// Only the @FPS feature is read: the emulator already scales the internal resolution itself, and the
// other features need values (ib_w, fb_w, msaa) this core does not configure.
namespace vitagrafix {

struct FpsPatchSet {
    std::vector<Patch> patches;
    // ">sceDisplaySetFrameBuf_withWait()": wait this many vblanks after every frame-buffer flip (0 = no hook).
    int setbuf_wait_vblanks = 0;
    // ">sceCtrlReadBufferPositive*_peekPatched()": blocking pad reads behave as peeks.
    bool ctrl_read_as_peek = false;
};

enum class LookupResult {
    Found, // the game section matched and every @FPS line was understood
    NoPatch, // no section for this title, binary and module NID, or the section has no @FPS lines
    Unsupported, // the matched @FPS section uses syntax or hooks this core cannot apply: nothing is applied
};

/**
 * Collect the @FPS patches for one executable. [vblank] is the VitaGrafix setting: 1 = 60 FPS, 2 = 30 FPS.
 * A section header is [TITLEID, self, NID]; NID 0 or missing matches any module. All-or-nothing: if one
 * line of the matched section cannot be evaluated, nothing is returned, so a game is never half-patched.
 */
LookupResult find_fps_patches(const std::string &patchlist, const std::string &title_id, const std::string &self_name,
    uint32_t module_nid, int vblank, FpsPatchSet &out, std::string *error = nullptr);

/** Evaluate one VitaGrafix value expression to the bytes it writes. False on any unsupported syntax. */
bool evaluate(const std::string &expression, int vblank, std::vector<uint8_t> &bytes, std::string *error = nullptr);

} // namespace vitagrafix
