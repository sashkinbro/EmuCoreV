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

// Images that belong to a content, not to an address. Games that stream their textures push them together in memory all the time
// (Killzone: 95 of 100 uploads were of pixels the GPU had already, at another address), and the same pixels often lie at several
// addresses at once. Every address with the same content uses the same image; an image nobody uses any more is kept for a while, for
// it usually comes back.

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <list>
#include <unordered_map>
#include <utility>

namespace renderer {

// Hash of the bytes of a texture and of everything in its descriptor the image depends on
struct ImageContent {
    uint64_t low = 0;
    uint64_t high = 0;
    bool operator==(const ImageContent &) const = default;
};

template <typename Image>
class SharedImages {
public:
    class Node {
    public:
        Image image{};
        uint64_t bytes = 0; // of the allocation, counted by total_bytes()

        uint32_t users() const { return users_; }

    private:
        friend class SharedImages;
        ImageContent content_;
        bool known_ = false; // found by its content
        uint32_t users_ = 0;
        typename std::list<Node>::iterator place_;
    };

    SharedImages() = default;
    SharedImages(const SharedImages &) = delete;
    SharedImages &operator=(const SharedImages &) = delete;

    // A new image with one user, its content not known yet
    Node *add() {
        used_.emplace_back();
        Node &node = used_.back();
        node.place_ = std::prev(used_.end());
        node.users_ = 1;
        return &node;
    }

    void set_bytes(Node *node, const uint64_t bytes) {
        total_bytes_ += bytes - node->bytes;
        node->bytes = bytes;
    }

    // The image with this content, one user more; null: there is none
    Node *take(const ImageContent &content) {
        const auto it = by_content_.find(content);
        if (it == by_content_.end())
            return nullptr;
        Node *const node = it->second;
        if (node->users_++ == 0) {
            unused_bytes_ -= node->bytes;
            used_.splice(used_.end(), unused_, node->place_);
        }
        return node;
    }

    // The image holds this content now (all of it was uploaded)
    void learn(Node *node, const ImageContent &content) {
        forget(node);
        node->known_ = by_content_.try_emplace(content, node).second;
        node->content_ = content;
    }

    // The image is about to be written: nobody may find it by the content it had
    void forget(Node *node) {
        if (std::exchange(node->known_, false))
            by_content_.erase(node->content_);
    }

    // One user less. After the last one the image is kept if its content is known, otherwise retire(image, bytes) gets it.
    template <typename Retire>
    void release(Node *node, Retire &&retire) {
        if (--node->users_ != 0)
            return;
        if (!node->known_) {
            remove(used_, node, retire);
            return;
        }
        unused_bytes_ += node->bytes;
        unused_.splice(unused_.end(), used_, node->place_);
    }

    // Retires images nobody uses, the ones left longest ago first, until at most `limit` bytes of them are kept. Returns the bytes retired.
    template <typename Retire>
    uint64_t trim(const uint64_t limit, Retire &&retire) {
        const uint64_t before = total_bytes_;
        while (!unused_.empty() && (unused_bytes_ > limit || limit == 0)) {
            Node *const node = &unused_.front();
            forget(node);
            unused_bytes_ -= node->bytes;
            remove(unused_, node, retire);
        }
        return before - total_bytes_;
    }

    // Everything goes, used or not
    template <typename Destroy>
    void clear(Destroy &&destroy) {
        for (std::list<Node> *const list : { &used_, &unused_ }) {
            for (Node &node : *list)
                destroy(node.image);
            list->clear();
        }
        by_content_.clear();
        total_bytes_ = unused_bytes_ = 0;
    }

    // of all images, used or kept
    uint64_t total_bytes() const { return total_bytes_; }
    uint64_t unused_bytes() const { return unused_bytes_; }
    size_t size() const { return used_.size() + unused_.size(); }

private:
    struct Hash {
        size_t operator()(const ImageContent &content) const { return static_cast<size_t>(content.low); }
    };

    template <typename Retire>
    void remove(std::list<Node> &list, Node *node, Retire &&retire) {
        const uint64_t bytes = node->bytes;
        total_bytes_ -= bytes;
        retire(node->image, bytes);
        list.erase(node->place_);
    }

    std::list<Node> used_, unused_;
    std::unordered_map<ImageContent, Node *, Hash> by_content_;
    uint64_t total_bytes_ = 0, unused_bytes_ = 0;
};

} // namespace renderer
