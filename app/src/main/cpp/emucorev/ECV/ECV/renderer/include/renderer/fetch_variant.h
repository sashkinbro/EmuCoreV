// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <shader/hints.h>

namespace renderer {

// How a fragment program that reads the old colour gets it: at most one of the hints below is left. In a multisampled scene the console runs
// such a program once for a pixel and only its last phase, the blend, for each sample (PHAS, selective rate). The blend unit does the same,
// so a draw that is given to it (fetch_as_*) stays a program of one run for a pixel there too. What still reads the attachment has to read
// it for each sample, and runs as often.
// reads_colour: the program does, and this device reads it from the attachment
inline void settle_fetch_hints(shader::Hints &hints, const bool reads_colour, const bool multisampled) {
    const bool may_blend = reads_colour && !hints.raw_color_attachment_input;
    hints.fetch_as_one = hints.fetch_as_one && may_blend;
    hints.fetch_as_blend = hints.fetch_as_blend && may_blend && !hints.fetch_as_one;
    hints.fetch_as_zero = hints.fetch_as_zero && may_blend && !hints.fetch_as_one && !hints.fetch_as_blend;
    hints.fetch_watched = hints.fetch_watched && hints.fetch_as_blend;
    hints.fetch_slope = hints.fetch_slope && hints.fetch_as_blend;
    hints.ms_color_input = reads_colour && multisampled && !hints.fetch_as_one && !hints.fetch_as_blend && !hints.fetch_as_zero;
}

} // namespace renderer
