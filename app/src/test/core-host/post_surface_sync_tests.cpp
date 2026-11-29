// B165: a queued surface write-back (PostSurfaceSyncRequest) is a self-contained copy taken on the render
// thread. The surface slot it came from can be destroyed (copy buffer released) or reused for another
// surface before the wait thread runs the request; the request must still describe the original write-back.
#include <renderer/vulkan/surface_cache.h>
#include <vkutil/vkutil.h>

#include <gtest/gtest.h>

#include <memory>

namespace {
using namespace renderer::vulkan;

void make_f10_surface(ColorSurfaceCacheInfo &surface, void *readback) {
    surface.data = Ptr<void>(0x81000000);
    surface.total_bytes = 736 * 416 * 4;
    surface.format = SCE_GXM_COLOR_BASE_FORMAT_U2F10F10F10;
    surface.texture.format = vk::Format::eR16G16B16A16Sfloat;
    surface.swizzle = vkutil::default_comp_mapping;
    surface.stride_bytes = 736 * 4;
    surface.original_width = 736;
    surface.original_height = 416;
    surface.copy_buffer = std::make_unique<vkutil::Buffer>();
    surface.copy_buffer->mapped_data = readback;
}

TEST(PostSurfaceSync, JobKeepsTheWriteBackWhenTheSlotIsDestroyedAndReused) {
    alignas(8) static uint8_t readback[16];
    ColorSurfaceCacheInfo surface;
    make_f10_surface(surface, readback);

    const PostSurfaceSync job = make_post_surface_sync(surface);

    // the render thread evicts the slot (destroy_surface releases the copy buffer) and reuses it
    surface.copy_buffer.reset();
    surface.data = Ptr<void>(0x82000000);
    surface.format = SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8;
    surface.texture.format = vk::Format::eR8G8B8A8Unorm;
    surface.stride_bytes = 960 * 4;
    surface.original_width = 960;
    surface.original_height = 544;

    EXPECT_EQ(job.address, 0x81000000u);
    EXPECT_EQ(job.total_bytes, 736u * 416u * 4u);
    EXPECT_EQ(job.format, SCE_GXM_COLOR_BASE_FORMAT_U2F10F10F10);
    EXPECT_EQ(job.host_format, vk::Format::eR16G16B16A16Sfloat);
    EXPECT_EQ(job.stride_bytes, 736u * 4u);
    EXPECT_EQ(job.width, 736u);
    EXPECT_EQ(job.height, 416u);
    EXPECT_EQ(job.readback, static_cast<const void *>(readback));
}

TEST(PostSurfaceSync, InPlaceSwizzleJobHasNoReadback) {
    ColorSurfaceCacheInfo surface;
    surface.data = Ptr<void>(0x81000000);
    surface.format = SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8;
    surface.texture.format = vk::Format::eR8G8B8A8Unorm;
    surface.swizzle = vk::ComponentMapping{ vk::ComponentSwizzle::eB, vk::ComponentSwizzle::eG, vk::ComponentSwizzle::eR, vk::ComponentSwizzle::eA };
    surface.stride_bytes = 64;
    surface.original_width = 16;
    surface.original_height = 16;

    const PostSurfaceSync job = make_post_surface_sync(surface);
    EXPECT_EQ(job.readback, nullptr);
    EXPECT_EQ(job.swizzle_r, vk::ComponentSwizzle::eB);
}
} // namespace
