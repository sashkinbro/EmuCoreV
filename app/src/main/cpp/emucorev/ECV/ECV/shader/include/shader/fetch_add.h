// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
#pragma once

// Light added by hand: a fragment program that reads the colour it is about to overwrite and does nothing with it but add something of its
// own, o = dst + s. Games that light a scene in a half float surface draw every light this way, each of them over a large part of the picture.
// That is the fixed-function blend ONE, ONE: the program is drawn as if it had read 0 (Hints::fetch_as_zero) and the blend unit adds the old
// colour. A tile based GPU then neither waits for the draws before it nor reads the picture back.
//
// Unlike fetch_lift.h this asks nothing about the values. The addition holds for every colour a half can be, so it is for signed float
// attachments (the caller checks the format) and is a property of the program, not of a draw.

#include <cstddef>
#include <cstdint>

namespace shader {

// words: a translated and simplified fragment program (spirv_simplify.h) with its fetch read from the float subpass input. True: it is certain
// that every written channel c of the colour ends as dst_c + s_c, where s_c does not depend on the fetched colour (it may be 0), and that the
// fetched colour has no other effect. Saturating at the largest half is allowed on the way: a half is never larger.
bool adds_to_fetched_colour(const uint32_t *words, size_t word_count, uint32_t write_mask);

} // namespace shader
