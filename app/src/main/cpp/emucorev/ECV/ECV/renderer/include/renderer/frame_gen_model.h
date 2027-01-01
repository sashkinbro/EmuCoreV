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

#pragma once

// Frame generation, the part without a GPU: the modes, the picture sizes, when an in-between frame is made and when it is shown.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <numeric>
#include <string_view>

namespace renderer::frame_gen {

enum class Mode {
    Off,
    Performance,
    Quality
};

inline Mode mode_from_name(std::string_view name) {
    if (name == "performance")
        return Mode::Performance;
    if (name == "quality")
        return Mode::Quality;
    return Mode::Off;
}

struct Size {
    uint32_t width = 0;
    uint32_t height = 0;
    bool operator==(const Size &) const = default;
};

// The motion search works on the picture of the console scaled down to 240x136, 120x68 and 60x34, whatever the internal resolution
// is. A finer level on top was measured on films of games: dear, and the frames were no closer to the true ones.
constexpr uint32_t level_count = 3;

constexpr Size level_size(uint32_t level) {
    return { 240u >> level, 136u >> level };
}

// one vector per 8x8 pixels of a level
constexpr Size block_count(Size level) {
    return { (level.width + 7) / 8, (level.height + 7) / 8 };
}

// One movement for every cell of the generated frame, 8x8 pixels of the picture of the console
constexpr Size field_size{ 120, 68 };

constexpr Size group_count(Size pixels) {
    return { (pixels.width + 7) / 8, (pixels.height + 7) / 8 };
}

// The pictures kept and made are as large as the one of the game, up to 1920 on the longer side: above that the generated frame
// is a little softer, the memory and the last pass do not grow with the internal resolution any more.
constexpr Size picture_size(Size game) {
    constexpr uint32_t limit = 1920;
    const uint32_t longer = std::max(game.width, game.height);
    if (longer <= limit)
        return game;
    return { std::max(1u, game.width * limit / longer), std::max(1u, game.height * limit / longer) };
}

// The buffer the shaders fill and read, in the order of their declaration
struct Stats {
    uint32_t changed; // pixels of the smallest brightness picture that differ from the frame before
    uint32_t total; // pixels compared
    uint32_t unmatched; // blocks of the coarsest level that no movement explains
    uint32_t blocks;
    uint32_t poor; // cells of the field that no movement explains
    uint32_t cells;
};

// framegen_motion/select/warp.comp hold the same rules.
enum class Scene {
    Unchanged,
    Cut,
    Motion
};

constexpr Scene classify(const Stats &s) {
    if (uint64_t(s.changed) * 1000 < s.total)
        return Scene::Unchanged;
    if (uint64_t(s.unmatched) * 5 > uint64_t(s.blocks) * 2 || uint64_t(s.poor) * 5 > uint64_t(s.cells) * 2)
        return Scene::Cut;
    return Scene::Motion;
}

// what the buffer holds before the passes of a frame
constexpr Stats fresh_stats() {
    const Size coarsest = level_size(level_count - 1), blocks = block_count(coarsest);
    return { 0, coarsest.width * coarsest.height, 0, blocks.width * blocks.height, 0, field_size.width * field_size.height };
}

struct Plan {
    bool analyse = false; // keep this frame, so that the next one has one before it
    bool generate = false; // and make the frame between this one and the one before
    int64_t delay_ns = 0; // how long after the generated frame the real one is shown
    // when the two are to be seen, where the system takes such an order (steady clock); 0: as soon as they are drawn and after delay_ns
    int64_t middle_at_ns = 0;
    int64_t real_at_ns = 0;
};

// How long before it is to be seen a frame of the game has to be here: the GPU still draws it then, and the generated one after it. Learned
// from what the system says about pictures shown: one that came too late asks for more at once, time to spare is given back slowly.
class Lead {
public:
    static constexpr int64_t least_ns = 6'000'000, most_ns = 25'000'000;

    int64_t get() const { return lead_ns_; }

    // wanted_ns, seen_ns: when a generated picture was to be seen and was; spare_ns: how much earlier it was drawn than needed
    void shown(int64_t wanted_ns, int64_t seen_ns, int64_t spare_ns, int64_t refresh_ns) {
        // the system reports a picture a little after the refresh it was for
        if (seen_ns - wanted_ns > refresh_ns * 5 / 4 || spare_ns < 500'000) {
            lead_ns_ += 1'000'000;
            count_ = 0;
        } else {
            least_spare_ns_ = count_ ? std::min(least_spare_ns_, spare_ns) : spare_ns;
            // only what none of many pictures needed is given back
            if (++count_ == 128) {
                if (least_spare_ns_ > 3'000'000)
                    lead_ns_ -= 500'000;
                count_ = 0;
            }
        }
        lead_ns_ = std::clamp(lead_ns_, least_ns, most_ns);
    }

private:
    int64_t lead_ns_ = 10'000'000;
    int64_t least_spare_ns_ = 0;
    int count_ = 0;
};

// A screen with refreshes to spare (120 Hz, game at 30) shows a picture on the first refresh after it is drawn, and that is now earlier, now
// later: every third step was one refresh too short or too long. So the pictures get times on an even line that follows the game slowly.
class Timeline {
public:
    struct Times {
        int64_t middle = 0;
        int64_t real = 0;
    };

    void reset() { at_ns_ = 0; }

    // a frame of the game that came at now_ns, interval_ns after the one before, with a generated one between them; lead_ns: see Lead
    Times on_frame(int64_t now_ns, int64_t interval_ns, int64_t refresh_ns, int64_t lead_ns) {
        if (interval_ns * 10 < refresh_ns * 36) { // one refresh for each picture: nothing to choose
            reset();
            return {};
        }
        const int64_t wanted = now_ns + lead_ns;
        if (at_ns_) {
            period_ns_ += (interval_ns - period_ns_) / 16;
            at_ns_ += period_ns_;
            const int64_t off = wanted - at_ns_;
            if (std::abs(off) > refresh_ns * 3 / 2)
                reset();
            else
                at_ns_ += off / 16;
        }
        if (!at_ns_) {
            at_ns_ = wanted;
            period_ns_ = interval_ns;
        }
        return { at_ns_, at_ns_ + period_ns_ / 2 };
    }

private:
    int64_t at_ns_ = 0;
    int64_t period_ns_ = 0;
};

// Times of the new frames of the game in, what to do out. A game at the rate of the screen costs nothing.
class Pacer {
public:
    static constexpr int64_t longest_interval_ns = 70'000'000; // slower than 14 fps: nothing to smooth

    void reset() {
        last_ns_ = 0;
        interval_ns_ = 0;
        kept_ = false;
        timeline_.reset();
    }

    // now_ns: when this new frame is shown; panel_milli_hz: rate of the screen, 0 when unknown; waited_ns: how long the frame before
    // had to wait for a free picture of the screen
    Plan on_frame(int64_t now_ns, int64_t panel_milli_hz, int64_t waited_ns = 0, int64_t lead_ns = Lead{}.get()) {
        if (panel_milli_hz <= 0) {
            reset();
            return {};
        }
        const int64_t before = interval_ns_;
        const int64_t interval = last_ns_ ? now_ns - last_ns_ : 0;
        last_ns_ = now_ns;
        const int64_t refresh = 1'000'000'000'000LL / panel_milli_hz;
        // the screen has to have room for two pictures in the time of one frame of the game
        const auto fits = [&](int64_t i) { return i * 10 >= refresh * 18 && i <= longest_interval_ns; };
        interval_ns_ = interval;

        Plan plan;
        plan.analyse = fits(interval) && fits(before);
        // a frame that is late is not filled in: the one before it is too old
        plan.generate = plan.analyse && kept_ && interval * 10 <= before * 16;
        // As many pictures as the screen has refreshes: once it is behind it stays behind and the game waits for it. One left out and it has caught up.
        constexpr int64_t full_ns = 4'000'000;
        if (waited_ns > full_ns)
            plan.generate = false;
        kept_ = plan.analyse;
        if (plan.generate) {
            // a little early: v-sync holds the picture until its refresh, too late would miss it
            constexpr int64_t early_ns = 2'000'000;
            plan.delay_ns = std::max<int64_t>(0, std::min(interval, before) / 2 - early_ns);
            const Timeline::Times times = timeline_.on_frame(now_ns, interval, refresh, lead_ns);
            plan.middle_at_ns = times.middle;
            plan.real_at_ns = times.real;
        } else {
            timeline_.reset();
        }
        return plan;
    }

private:
    int64_t last_ns_ = 0;
    int64_t interval_ns_ = 0;
    bool kept_ = false;
    Timeline timeline_;
};

// Frame generation must not take frames from the game. Its rate is measured without it first; when the game is slower with it the GPU has
// nothing to spare and it rests, longer every time. While it rests the rate is measured anew, so a scene that is slow by itself
// does not keep it away. Only frames the generator could work on count: a menu at 60 and the game at 30 are not compared.
class Guard {
public:
    static constexpr int window = 24; // frames looked at together
    static constexpr int hitches = 2; // of them: the longest ones, a hitch is no rate
    static constexpr int64_t first_rest_ns = 2'000'000'000, longest_rest_ns = 32'000'000'000;

    void reset() { *this = {}; }

    // for every new frame of the game: may it be worked on? useful: its rate leaves room for made frames (Plan::analyse)
    bool allow(int64_t now_ns, bool useful) {
        const int64_t interval = last_ns_ ? now_ns - last_ns_ : 0;
        last_ns_ = now_ns;
        // one frame early or late is no other rate yet
        useless_ = useful ? 0 : useless_ + 1;
        if (useless_ >= window / 2) {
            running_ = false; // measured anew first
            count_ = 0;
            return false;
        }
        if (interval <= 0 || interval > 150'000'000) { // loading: says nothing
            count_ = 0;
            return running_;
        }
        intervals_[count_++] = interval;
        if (count_ < window)
            return running_;
        count_ = 0;
        std::nth_element(intervals_.begin(), intervals_.end() - hitches, intervals_.end());
        const int64_t mean = std::accumulate(intervals_.begin(), intervals_.end() - hitches, int64_t{ 0 }) / (window - hitches);
        if (!running_) {
            alone_ns_ = mean;
            running_ = now_ns >= rest_until_ns_;
        } else if (mean * 100 > alone_ns_ * 112) {
            running_ = false;
            good_ = 0;
            rest_until_ns_ = now_ns + rest_ns_;
            rest_ns_ = std::min(rest_ns_ * 2, longest_rest_ns);
        } else if (++good_ >= 12) {
            rest_ns_ = first_rest_ns;
        }
        return running_;
    }

private:
    bool running_ = false;
    int good_ = 0; // windows in a row
    int useless_ = 0; // frames in a row
    int64_t last_ns_ = 0;
    std::array<int64_t, window> intervals_{};
    int count_ = 0;
    int64_t alone_ns_ = 0; // one frame of the game without frame generation
    int64_t rest_ns_ = first_rest_ns;
    int64_t rest_until_ns_ = 0;
};

// ---------------------------------------------------------------------------------------------
// The work on the GPU: the same list for the renderer and for the host test that runs the shaders.

enum class Shader {
    Copy,
    Luma,
    Stats,
    Motion,
    Select,
    Smooth,
    Warp
};
constexpr uint32_t shader_count = 7;
constexpr const char *shader_files[shader_count] = { "framegen_copy.comp.spv", "framegen_luma.comp.spv", "framegen_stats.comp.spv",
    "framegen_motion.comp.spv", "framegen_select.comp.spv", "framegen_smooth.comp.spv", "framegen_warp.comp.spv" };

// Images of the work, by number. Pictures and brightness levels exist twice: this frame and the one before.
constexpr int source_image = 0; // the picture of the game, not ours
constexpr int colour_image = 1; // and 2
constexpr int middle_image = 3; // the generated frame
constexpr int field_image = 4;
constexpr int raw_field_image = 5; // before it is smoothed
constexpr int luma_image = 6; // 6 + which * level_count + level
constexpr int motion_image = luma_image + 2 * level_count;
constexpr int image_count = motion_image + level_count;

struct ImageShape {
    Size size; // 0x0: not one of ours
    bool vectors = false; // rgba16f, else rgba8
};

constexpr ImageShape image_shape(Size picture, int image) {
    if (image == colour_image || image == colour_image + 1 || image == middle_image)
        return { picture };
    if (image == field_image || image == raw_field_image)
        return { field_size, true };
    if (image >= luma_image && image < motion_image) {
        return { level_size((image - luma_image) % level_count) };
    }
    if (image >= motion_image) {
        return { block_count(level_size(image - motion_image)), true };
    }
    return {};
}

struct Pass {
    Shader shader;
    std::array<int, 3> read{ -1, -1, -1 }; // bindings 0..2
    int write = -1; // binding 4
    Size pixels; // what the pass works on, its groups are group_count(pixels)
    std::array<float, 2> flags{}; // Motion: coarsest, finest; Select: 1 = every movement around the cell, then to parts of a pixel
};

constexpr uint32_t max_passes = 16;

struct PassList {
    std::array<Pass, max_passes> pass{};
    uint32_t count = 0;
    void add(const Pass &p) { pass[count++] = p; }
};

// current: which of the two is this frame's; make_middle: false keeps the frame and looks at it only
inline PassList passes(Mode mode, Size picture, uint32_t current, bool make_middle) {
    const int now = static_cast<int>(current), before = 1 - now;
    const auto luma = [](int which, int level) { return luma_image + which * static_cast<int>(level_count) + level; };
    const int levels = static_cast<int>(level_count);

    PassList list;
    list.add({ Shader::Copy, { source_image, -1, -1 }, colour_image + now, picture });
    for (int level = 0; level < levels; level++)
        list.add({ Shader::Luma, { level ? luma(now, level - 1) : colour_image + now, -1, -1 }, luma(now, level), level_size(level) });
    list.add({ Shader::Stats, { luma(now, levels - 1), luma(before, levels - 1), -1 }, -1, level_size(levels - 1) });
    if (!make_middle)
        return list;
    // the coarsest level has nothing coarser and does not look; what the shader names has to be bound all the same
    for (int level = levels - 1; level >= 0; level--)
        list.add({ Shader::Motion, { luma(now, level), luma(before, level), level + 1 < levels ? motion_image + level + 1 : luma(now, level) },
            motion_image + level, block_count(level_size(level)), { level == levels - 1 ? 1.f : 0.f, level == 0 ? 1.f : 0.f } });
    list.add({ Shader::Select, { luma(now, 0), luma(before, 0), motion_image }, raw_field_image, field_size, { mode == Mode::Quality ? 1.f : 0.f } });
    list.add({ Shader::Smooth, { raw_field_image, -1, -1 }, field_image, field_size });
    list.add({ Shader::Warp, { colour_image + now, colour_image + before, field_image }, middle_image, picture });
    return list;
}

} // namespace renderer::frame_gen
