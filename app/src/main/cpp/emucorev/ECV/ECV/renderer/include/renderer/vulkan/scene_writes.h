// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// What the draws of one scene have written so far, for the scenes that sample the surface they render to
// (SCE_GXM_RENDER_TARGET_MACROTILE_SYNC: every macroblock is finished before the next one starts, so a draw may read what the macroblocks
// before it hold). Such a draw needs a new render pass only when it reads something the open pass has drawn; everything else it reads is
// in the image already and is copied ahead of the open pass.

#pragma once

#include <vkutil/sync_tracker.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace renderer::vulkan {

class SceneWrites {
public:
    using Rect = vkutil::sync::IRect;
    // the draws of the scene do not keep to one macroblock each
    static constexpr uint32_t no_block = ~0u;

    void begin_scene() {
        writes.clear();
        pass_start = 0;
        marked = 0;
    }

    void begin_pass() {
        pass_start = writes.size();
    }

    // A draw of `block` can have written `area`.
    void add(const Rect &area, const uint32_t block) {
        if (area.empty())
            return;
        // the same place again, and nobody took a copy in between
        if (writes.size() > pass_start && writes.size() > marked) {
            const Write &last = writes.back();
            if (last.block == block && last.area.x0 <= area.x0 && last.area.y0 <= area.y0 && last.area.x1 >= area.x1 && last.area.y1 >= area.y1)
                return;
        }
        writes.push_back({ area, block });
    }

    // The point of the scene a copy taken now belongs to (written_since)
    size_t mark() {
        marked = writes.size();
        return marked;
    }

    // Did a draw behind `point` write into `area`? A draw does not see what its own macroblock (`reader`) has drawn: that is not in memory yet.
    bool written_since(const size_t point, const Rect &area, const uint32_t reader) const {
        for (size_t i = point; i < writes.size(); i++) {
            if ((reader == no_block || writes[i].block != reader) && writes[i].area.intersects(area))
                return true;
        }
        return false;
    }

    bool open_pass_wrote(const Rect &area) const {
        return written_since(pass_start, area, no_block);
    }

private:
    struct Write {
        Rect area;
        uint32_t block;
    };
    std::vector<Write> writes;
    size_t pass_start = 0;
    size_t marked = 0;
};

} // namespace renderer::vulkan
