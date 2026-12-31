// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace renderer::vulkan {

// Images that another one at the same guest address replaced. Killzone draws three scenes of different sizes in every frame, all with their
// depth in one place: each time the image was destroyed and a new one made, with memory from the driver, a view and framebuffers. Here an
// image waits for the next scene that needs one of its size. What it holds is not kept: whoever takes it clears it.
template <typename Image>
class ParkedImages {
public:
    static constexpr size_t max_images = 4;
    static constexpr uint64_t lifetime_frames = 8;

    // drop(Image &): it is not needed any more, but the GPU may still be using it
    template <typename Drop>
    void park(Image &&image, const uint64_t scene, const uint64_t frame, Drop &&drop) {
        if (items.size() >= max_images) {
            drop(items.front().image);
            items.erase(items.begin());
        }
        items.push_back({ std::move(image), scene, frame });
    }

    // One of exactly this size and format. Its new content is recorded ahead of the draws of the scene, so one that this scene has used
    // already does not fit. Those that waited too long are dropped.
    template <typename Format, typename Drop>
    std::optional<Image> take(const uint32_t width, const uint32_t height, const Format format, const uint64_t scene, const uint64_t frame, Drop &&drop) {
        std::optional<Image> taken;
        for (auto item = items.begin(); item != items.end();) {
            if (!taken && item->scene < scene && item->image.width == width && item->image.height == height && item->image.format == format) {
                taken.emplace(std::move(item->image));
            } else if (item->frame + lifetime_frames < frame) {
                drop(item->image);
            } else {
                ++item;
                continue;
            }
            item = items.erase(item);
        }
        return taken;
    }

    template <typename Drop>
    void clear(Drop &&drop) {
        for (Item &item : items)
            drop(item.image);
        items.clear();
    }

    size_t size() const { return items.size(); }

private:
    struct Item {
        Image image;
        uint64_t scene, frame;
    };
    std::vector<Item> items;
};

} // namespace renderer::vulkan
