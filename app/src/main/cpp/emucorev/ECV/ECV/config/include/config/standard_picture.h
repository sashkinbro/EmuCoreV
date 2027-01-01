#pragma once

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

// A launch after the screen stayed black goes without the user's picture settings (PictureWatch.kt). Nothing of this is stored.

#include <atomic>

namespace config {

// Set by the shell before every launch
inline std::atomic<bool> standard_picture_wanted{ false };

// The settings a picture can depend on, at their defaults. Those of a game that has them already did not show a picture either:
// it gets the other road, so that the launch is never the same as the one before.
template <typename Settings>
void use_standard_picture(Settings &settings) {
    const Settings standard{};
    const bool had_them = settings.resolution_multiplier == standard.resolution_multiplier
        && settings.msaa_samples_override == standard.msaa_samples_override
        && settings.high_accuracy == standard.high_accuracy
        && settings.memory_mapping == standard.memory_mapping
        && settings.screen_filter == standard.screen_filter
        && settings.frame_generation == standard.frame_generation
        && settings.v_sync == standard.v_sync
        && settings.anisotropic_filtering == standard.anisotropic_filtering
        && settings.async_pipeline_compilation == standard.async_pipeline_compilation
        && settings.import_textures == standard.import_textures;
    settings.resolution_multiplier = standard.resolution_multiplier;
    settings.msaa_samples_override = standard.msaa_samples_override;
    settings.high_accuracy = had_them ? false : standard.high_accuracy;
    settings.memory_mapping = had_them ? "double-buffer" : standard.memory_mapping;
    settings.screen_filter = standard.screen_filter;
    settings.frame_generation = standard.frame_generation;
    settings.v_sync = standard.v_sync;
    settings.anisotropic_filtering = standard.anisotropic_filtering;
    settings.async_pipeline_compilation = standard.async_pipeline_compilation;
    settings.import_textures = standard.import_textures;
}

} // namespace config
