/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace Dynarmic::A32 {

struct UserConfig;

/// The generated code of all threads of one guest process (UserConfig::code_share): what one of them has translated, every other one runs
/// as well. All Jits that use it have the same configuration but for callbacks, coprocessors, coprocessor_data and processor_id, and the
/// callbacks answer the translator the same way whichever thread asks. The code goes together with the last Jit that uses it.
/// Only the arm64 backend shares code; elsewhere this does nothing.
class CodeShare final {
public:
    CodeShare();
    ~CodeShare();

    /// Translates one more piece of code that some thread will probably come to. To be called by a thread of its own; the callbacks of its
    /// configuration are only asked what a translator asks, and only while this runs. False if there is nothing to do now.
    bool TranslateAhead(const UserConfig& conf);

    struct Place {
        std::uint64_t location;  // descriptor
        std::uint32_t code;      // the word there; zero: not known
    };
    /// What this run has shown and the next one would like to know from the start
    struct Experience {
        std::vector<Place> entries;            // where threads went that could not be foreseen
        bool flags_outlive_functions = false;  // UserConfig::flags_end_with_functions is not true
        std::size_t code_size = 0;             // bytes of code there are now
    };
    Experience Learned() const;
    void Remember(Experience experience);
    /// More places to translate ahead that need not be remembered
    void Foresee(std::vector<Place> places);

    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace Dynarmic::A32
