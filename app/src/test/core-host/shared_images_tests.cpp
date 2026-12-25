// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <renderer/shared_images.h>

#include <gtest/gtest.h>

#include <random>
#include <set>
#include <vector>

using renderer::ImageContent;
using Images = renderer::SharedImages<int>;

namespace {

struct Retired {
    std::vector<int> images;
    uint64_t bytes = 0;
    auto sink() {
        return [this](int &image, uint64_t size) {
            images.push_back(image);
            bytes += size;
        };
    }
};

Images::Node *make(Images &images, const int name, const uint64_t bytes) {
    Images::Node *const node = images.add();
    node->image = name;
    images.set_bytes(node, bytes);
    return node;
}

} // namespace

TEST(SharedImages, TheSameContentGivesTheSameImage) {
    Images images;
    Images::Node *const a = make(images, 1, 100);
    EXPECT_EQ(images.take({ 7, 7 }), nullptr);
    images.learn(a, { 7, 7 });
    EXPECT_EQ(images.take({ 7, 7 }), a);
    EXPECT_EQ(images.take({ 7, 8 }), nullptr);
    EXPECT_EQ(a->users(), 2u);
    EXPECT_EQ(images.total_bytes(), 100u);
}

TEST(SharedImages, AnImageComesBackAfterItsLastUserLeft) {
    Images images;
    Retired retired;
    Images::Node *const a = make(images, 1, 100);
    images.learn(a, { 1, 0 });
    images.release(a, retired.sink());
    EXPECT_EQ(images.unused_bytes(), 100u);
    EXPECT_TRUE(retired.images.empty());
    EXPECT_EQ(images.take({ 1, 0 }), a);
    EXPECT_EQ(images.unused_bytes(), 0u);
    EXPECT_EQ(a->users(), 1u);
}

TEST(SharedImages, AnImageOfUnknownContentGoesWithItsLastUser) {
    Images images;
    Retired retired;
    images.release(make(images, 5, 64), retired.sink());
    EXPECT_EQ(retired.images, std::vector<int>{ 5 });
    EXPECT_EQ(retired.bytes, 64u);
    EXPECT_EQ(images.total_bytes(), 0u);
    EXPECT_EQ(images.size(), 0u);
}

TEST(SharedImages, AWrittenImageIsNotFoundByItsOldContent) {
    Images images;
    Images::Node *const a = make(images, 1, 10);
    images.learn(a, { 1, 1 });
    images.forget(a);
    EXPECT_EQ(images.take({ 1, 1 }), nullptr);
    images.learn(a, { 2, 2 });
    EXPECT_EQ(images.take({ 2, 2 }), a);
}

TEST(SharedImages, TheFirstImageOfAContentStaysTheKnownOne) {
    Images images;
    Retired retired;
    Images::Node *const a = make(images, 1, 10);
    Images::Node *const b = make(images, 2, 10);
    images.learn(a, { 1, 1 });
    images.learn(b, { 1, 1 });
    images.release(b, retired.sink());
    EXPECT_EQ(retired.images, std::vector<int>{ 2 });
    EXPECT_EQ(images.take({ 1, 1 }), a);
}

TEST(SharedImages, TrimTakesTheOnesLeftLongestAgoAndNeverAUsedOne) {
    Images images;
    Retired retired;
    std::vector<Images::Node *> nodes;
    for (int i = 0; i < 4; i++) {
        nodes.push_back(make(images, i, 100));
        images.learn(nodes[i], { static_cast<uint64_t>(i), 0 });
    }
    for (const int i : { 2, 0, 1 })
        images.release(nodes[i], retired.sink());
    EXPECT_EQ(images.trim(300, retired.sink()), 0u);
    EXPECT_EQ(images.trim(150, retired.sink()), 200u);
    EXPECT_EQ(retired.images, (std::vector<int>{ 2, 0 }));
    EXPECT_EQ(images.trim(0, retired.sink()), 100u);
    EXPECT_EQ(images.total_bytes(), 100u);
    EXPECT_EQ(images.take({ 3, 0 }), nodes[3]);
    EXPECT_EQ(images.take({ 2, 0 }), nullptr);
}

// Any order of the calls the texture cache makes: an entry always sees the content it asked for and no image is lost or destroyed twice.
TEST(SharedImages, EntriesAlwaysSeeTheirOwnContent) {
    Images images;
    std::mt19937 random(12);
    std::set<int> alive;
    int next = 0;
    const auto retire = [&](int &image, uint64_t) { ASSERT_EQ(alive.erase(image), 1u); };
    struct Entry {
        Images::Node *node = nullptr;
        uint64_t content = 0;
    };
    std::vector<Entry> entries(12);
    std::vector<uint64_t> pixels(1 << 20); // of every image made
    for (int step = 0; step < 200000; step++) {
        Entry &entry = entries[random() % entries.size()];
        const uint64_t content = random() % 30;
        if (Images::Node *const found = images.take({ content, content })) {
            if (entry.node)
                images.release(entry.node, retire);
            entry.node = found;
        } else {
            const bool written_in_place = entry.node && entry.node->users() == 1 && random() % 2;
            if (written_in_place) {
                images.forget(entry.node);
            } else {
                if (entry.node)
                    images.release(entry.node, retire);
                entry.node = make(images, next, 1 + random() % 50);
                alive.insert(next++);
            }
            pixels[entry.node->image] = content;
            if (random() % 8 != 0)
                images.learn(entry.node, { content, content });
        }
        entry.content = content;
        images.trim(200, retire);
        ASSERT_LE(images.unused_bytes(), 200u);
        ASSERT_EQ(images.size(), alive.size());
        for (const Entry &other : entries) {
            if (other.node)
                ASSERT_EQ(pixels[other.node->image], other.content);
        }
    }
    images.clear([&](int &image) { alive.erase(image); });
    EXPECT_TRUE(alive.empty());
    EXPECT_EQ(images.total_bytes(), 0u);
}
