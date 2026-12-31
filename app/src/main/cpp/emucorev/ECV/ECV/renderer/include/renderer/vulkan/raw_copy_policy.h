// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// When an F16F16F16F16 surface is drawn a second time as whole numbers (R16G16B16A16_UINT). Some drivers do not keep every bit
// pattern of a half that goes through a float attachment, and a few games pack numbers into such a surface. Blending exists only on
// the float attachment: once something is blended into the surface nobody reads the second copy any more, for as long as the
// surface lives. Drawing, loading and storing it then is 8 bytes per pixel and pass for nothing.
#pragma once

#include <shader/fetch_lift.h>

namespace renderer::vulkan::raw_copy {

// A program that blends by itself: what it reads is a colour like any other, not packed numbers
constexpr bool is_a_blend(const shader::FloatFetch use) {
    return use == shader::FloatFetch::Adds || use == shader::FloatFetch::Mixes;
}

// Looks through the draws of a scene before the first one is drawn: is something blended, with nothing read back from the surface before that?
class SceneAhead {
public:
    // false: the answer is known, no need to look further
    bool draw(const bool blends, const bool reads_colour) {
        if (blends)
            blends_ = true;
        else if (reads_colour)
            reads_first_ = true;
        return !blends_ && !reads_first_;
    }
    bool blends() const { return blends_; }

private:
    bool blends_ = false;
    bool reads_first_ = false;
};

struct Surface {
    bool reused = false; // the scene goes on with a live surface (otherwise it makes a new one)
    bool has_copy = false;
    bool blended = false; // something has been blended into it
};

constexpr bool is_wanted(const Surface &surface, const bool blends_ahead) {
    if (blends_ahead)
        return false;
    // a copy that was left out misses the draws since: it does not come back
    return !surface.reused || (surface.has_copy && !surface.blended);
}

} // namespace renderer::vulkan::raw_copy
