// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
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

#include "vkutil/objects.h"

#include "vkutil/vkutil.h"

#include <util/align.h>
#include <util/log.h>
#include <util/prepared_work.h>

namespace vkutil {

static vma::Allocator allocator = nullptr;

void init(vma::Allocator vma_allocator) {
    allocator = vma_allocator;
}

void deinit() {
    allocator = nullptr;
}

void invalidate_allocation(vma::Allocation allocation, vk::DeviceSize offset, vk::DeviceSize length) {
    if (allocation && allocator)
        allocator.invalidateAllocation(allocation, offset, length);
}

Image::Image() = default;

Image::Image(Image &&other) noexcept {
    memcpy(this, &other, sizeof(Image));
    other.sampler = nullptr;
    other.view = nullptr;
    other.image = nullptr;
    other.layout = ImageLayout::Undefined;
    other.sync = sync::State{};
}
Image &Image::operator=(Image &&other) noexcept {
    memcpy(this, &other, sizeof(Image));
    other.sampler = nullptr;
    other.view = nullptr;
    other.image = nullptr;
    other.layout = ImageLayout::Undefined;
    other.sync = sync::State{};
    return *this;
}

Image::Image(uint32_t width, uint32_t height, vk::Format format)
    : width(width)
    , height(height)
    , format(format) {
}

void Image::destroy() {
    if (!destroy_on_deletion || !allocator)
        return;

    vk::Device device = allocator.getAllocatorInfo().device;
    if (sampler) {
        device.destroySampler(sampler);
        sampler = nullptr;
    }
    if (view) {
        device.destroyImageView(view);
        view = nullptr;
    }
    if (image) {
        allocator.destroyImage(image, allocation);
        image = nullptr;
    }
}

Image::~Image() {
    destroy();
}

void Image::init_image(vk::ImageUsageFlags usage, vk::ComponentMapping mapping, const vk::ImageCreateFlags image_create_flags, const void *pNext, const vma::AllocationCreateInfo &alloc_info) {
    prepared_work::note(prepared_work::Kind::Image);
    sync.reset();
    vk::ImageCreateInfo image_info{
        .pNext = pNext,
        .flags = image_create_flags,
        .imageType = vk::ImageType::e2D,
        .format = format,
        .extent = vk::Extent3D{
            .width = width,
            .height = height,
            .depth = 1 },
        .mipLevels = mip_levels,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = usage,
        .sharingMode = vk::SharingMode::eExclusive,
        .initialLayout = vk::ImageLayout::eUndefined,
    };

    std::tie(image, allocation) = allocator.createImage(image_info, alloc_info);

    // only create a view if one of these flags is set
    constexpr vk::ImageUsageFlags view_usages = vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eStorage;
    if (!(usage & view_usages))
        return;

    vk::ImageSubresourceRange range;
    if (format == vk::Format::eD16UnormS8Uint || format == vk::Format::eD24UnormS8Uint || format == vk::Format::eD32SfloatS8Uint || format == vk::Format::eX8D24UnormPack32) {
        range = vkutil::ds_subresource_range;
    } else if (format == vk::Format::eD16Unorm || format == vk::Format::eD32Sfloat) {
        range = vkutil::d_subresource_range;
    } else if (format == vk::Format::eS8Uint) {
        // stencil only: the view names the stencil aspect (it used to claim depth, which this format does not have)
        range = vkutil::d_subresource_range;
        range.aspectMask = vk::ImageAspectFlagBits::eStencil;
    } else {
        range = vkutil::color_subresource_range;
        range.levelCount = mip_levels;
    }

    vk::ImageViewCreateInfo view_info{
        .image = image,
        .viewType = vk::ImageViewType::e2D,
        .format = format,
        .components = mapping,
        .subresourceRange = range
    };
    view = allocator.getAllocatorInfo().device.createImageView(view_info);
}

void Image::init_transient_attachment(vk::ImageUsageFlags attachment_usage, bool lazy, vk::SampleCountFlagBits samples) {
    prepared_work::note(prepared_work::Kind::Image);
    // the multisampled variant needs the sample count in the create info: init_image creates single-sample images, so create it here
    vma::AllocationCreateInfo alloc = vma_auto_alloc;
    vk::ImageUsageFlags usage = attachment_usage;
    if (lazy) {
        alloc.usage = vma::MemoryUsage::eGpuLazilyAllocated;
        usage |= vk::ImageUsageFlagBits::eTransientAttachment;
    }
    if (samples == vk::SampleCountFlagBits::e1) {
        init_image(usage, default_comp_mapping, vk::ImageCreateFlags(), nullptr, alloc);
        return;
    }
    sync.reset();
    vk::ImageCreateInfo image_info{
        .imageType = vk::ImageType::e2D,
        .format = format,
        .extent = vk::Extent3D{ .width = width, .height = height, .depth = 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = samples,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = usage,
        .sharingMode = vk::SharingMode::eExclusive,
        .initialLayout = vk::ImageLayout::eUndefined,
    };
    std::tie(image, allocation) = allocator.createImage(image_info, alloc);
    const bool ds = format == vk::Format::eD16UnormS8Uint || format == vk::Format::eD24UnormS8Uint || format == vk::Format::eD32SfloatS8Uint
        || format == vk::Format::eX8D24UnormPack32 || format == vk::Format::eD16Unorm || format == vk::Format::eD32Sfloat;
    vk::ImageViewCreateInfo view_info{
        .image = image,
        .viewType = vk::ImageViewType::e2D,
        .format = format,
        .components = default_comp_mapping,
        .subresourceRange = ds ? ds_subresource_range : color_subresource_range
    };
    view = allocator.getAllocatorInfo().device.createImageView(view_info);
}

void Image::sync_reset() {
    sync.reset();
}

// the tracked state is the whole image's
static vk::ImageSubresourceRange all_levels(const Image &img, vk::ImageSubresourceRange range) {
    range.levelCount = std::max(range.levelCount, img.mip_levels);
    return range;
}

void Image::use(sync::Batch &batch, sync::Stage stage, sync::Access access, vk::ImageLayout vk_layout, const vk::ImageSubresourceRange &range, bool discard) {
    batch.use_image(sync, image, all_levels(*this, range), stage, access, vk_layout, discard);
}

void Image::use_in_place(sync::Batch &batch, sync::Stage stage, sync::Access access, const vk::ImageSubresourceRange &range) {
    batch.use_image(sync, image, all_levels(*this, range), stage, access, sync.layout == vk::ImageLayout::eUndefined ? vk::ImageLayout::eGeneral : sync.layout, false);
}

// A barrier may only name aspects the image has: callers pass the combined depth+stencil range, a depth-only or
// stencil-only format keeps just its own aspect.
static vk::ImageSubresourceRange range_for_format(const vk::Format format, vk::ImageSubresourceRange range) {
    constexpr vk::ImageAspectFlags ds = vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil;
    if (!(range.aspectMask & ds))
        return range;
    switch (format) {
    case vk::Format::eD16Unorm:
    case vk::Format::eD32Sfloat:
    case vk::Format::eX8D24UnormPack32:
        range.aspectMask &= vk::ImageAspectFlagBits::eDepth;
        break;
    case vk::Format::eS8Uint:
        range.aspectMask &= vk::ImageAspectFlagBits::eStencil;
        break;
    default:
        break;
    }
    return range;
}

static void transition_tracked(Image &img, vk::CommandBuffer buffer, ImageLayout new_layout, const vk::ImageSubresourceRange &range, bool discard) {
    // some call sites still assign `layout = Undefined` after re-creating the image: that is a fresh tracked state
    if (img.layout == ImageLayout::Undefined && img.sync.layout != vk::ImageLayout::eUndefined)
        img.sync.reset();
    const LayoutBarrierMasks m = get_layout_barrier_masks(new_layout);
    sync::Batch batch;
    // legacy and sync2 share the low 32 bits of both masks
    const sync::Stage stages(static_cast<VkPipelineStageFlags2>(static_cast<VkPipelineStageFlags>(m.stages)));
    const sync::Access access(static_cast<VkAccessFlags2>(static_cast<VkAccessFlags>(m.access)));
    batch.use_image(img.sync, img.image, range_for_format(img.format, all_levels(img, range)), stages, access, get_underlying_layout(new_layout), discard);
    batch.flush(buffer);
    img.layout = new_layout;
}

void Image::transition_to(vk::CommandBuffer buffer, ImageLayout new_layout, const vk::ImageSubresourceRange &range) {
    transition_tracked(*this, buffer, new_layout, range, false);
}

void Image::transition_to_discard(vk::CommandBuffer buffer, ImageLayout new_layout, const vk::ImageSubresourceRange &range) {
    transition_tracked(*this, buffer, new_layout, range, true);
}

void Buffer::use(sync::Batch &batch, sync::Stage stage, sync::Access access) {
    batch.use_buffer(sync, buffer, stage, access);
}

Buffer::Buffer() = default;

Buffer::Buffer(Buffer &&other) noexcept {
    memcpy(this, &other, sizeof(Buffer));
    other.allocation = nullptr;
    other.buffer = nullptr;
    other.size = 0;
    other.mapped_data = nullptr;
}
Buffer &Buffer::operator=(Buffer &&other) noexcept {
    memcpy(this, &other, sizeof(Buffer));
    other.allocation = nullptr;
    other.buffer = nullptr;
    other.size = 0;
    other.mapped_data = nullptr;
    return *this;
}

Buffer::Buffer(vk::DeviceSize size)
    : size(size) {
}

void Buffer::destroy() {
    if (!destroy_on_deletion || !allocator)
        return;

    if (buffer) {
        allocator.destroyBuffer(buffer, allocation);
        buffer = nullptr;
    }
}

Buffer::~Buffer() {
    destroy();
}

void Buffer::init_buffer(vk::BufferUsageFlags usage_flags, const vma::AllocationCreateInfo &alloc_create_info) {
    sync.reset();
    vk::BufferCreateInfo buffer_info{
        .size = size,
        .usage = usage_flags,
        .sharingMode = vk::SharingMode::eExclusive
    };
    vma::AllocationInfo alloc_info;
    std::tie(buffer, allocation) = allocator.createBuffer(buffer_info, alloc_create_info, alloc_info);
    mapped_data = alloc_info.pMappedData;
    if (mapped_data != nullptr && allocation) {
        const vk::MemoryPropertyFlags props = allocator.getAllocationMemoryProperties(allocation);
        is_coherent = static_cast<bool>(props & vk::MemoryPropertyFlagBits::eHostCoherent);
        is_cached = static_cast<bool>(props & vk::MemoryPropertyFlagBits::eHostCached);
    } else {
        is_coherent = true;
        is_cached = true;
    }
}

void Buffer::invalidate(vk::DeviceSize offset, vk::DeviceSize length) const {
    if (!is_coherent && allocation && allocator)
        allocator.invalidateAllocation(allocation, offset, length);
}

RingBuffer::RingBuffer(vk::BufferUsageFlags usage, const size_t capacity)
    : usage(usage)
    , capacity(capacity) {
    uint32_t buffer_capacity = capacity;
    if (usage & vk::BufferUsageFlagBits::eStorageBuffer)
        // TODO: put max size of a gxm uniform buffer
        buffer_capacity += 500 * 1024;
    if (usage & vk::BufferUsageFlagBits::eVertexBuffer)
        // for AMD GPUs, in case the buffer ends exactly with an rgb16 component (which is read as rgba)
        buffer_capacity += 2;
    if (usage & vk::BufferUsageFlagBits::eUniformBuffer)
        // the descriptor set for the uniform buffers specify the max possible size while we only allocate
        // the actual size, this prevents validation errors
        buffer_capacity += UNIFORM_TAIL;

    buffer = Buffer(buffer_capacity);
}

void RingBuffer::mark_submitted(const uint64_t value) {
    if (value == 0 || cursor == ~0u)
        return;
    const uint64_t end = static_cast<uint64_t>(wraps) * capacity + cursor;
    // nothing written since the previous mark: that submit already covers everything
    if (end <= consumed_end || (!submit_marks.empty() && submit_marks.back().end >= end))
        return;
    submit_marks.push_back({ end, value });
}

void RingBuffer::wait_for_reuse(const uint32_t end_offset) {
    // no completion tracking (no timeline semaphore): nothing to wait on
    if (wraps == 0 || !wait_submit)
        return;
    // the previous content of [data_offset, end_offset) was written one lap earlier, below this absolute position
    const uint64_t threshold = static_cast<uint64_t>(wraps - 1) * capacity + end_offset;
    if (threshold <= consumed_end)
        return;
    // the first submit covering the threshold covers everything before it too (queue submission order)
    while (!submit_marks.empty() && submit_marks.front().end < threshold)
        submit_marks.pop_front();
    if (submit_marks.empty()) {
        // the previous lap is still in the unsubmitted recording: one submission uses more than the whole ring
        LOG_WARN_ONCE("Ring buffer ({} bytes) reused inside one submission: the GPU may read overwritten data", capacity);
        return;
    }
    const SubmitMark mark = submit_marks.front();
    if (wait_submit && wait_submit(mark.value)) {
        consumed_end = mark.end;
        submit_marks.pop_front();
    }
}

void RingBuffer::allocate(const uint32_t data_size) {
    // some rings are needed by few games only and are made by the first draw that writes into them
    if (cursor == ~0u)
        create();

    if (cursor + data_size > capacity) {
        cursor = 0;
        wraps++;
    }

    data_offset = cursor;
    wait_for_reuse(data_offset + data_size);

    cursor += data_size;

    cursor = align(cursor, alignment);
}

void HostRingBuffer::create() {
    buffer.init_buffer(usage, vma_mapped_alloc);

    vk::MemoryPropertyFlags memory_properties = allocator.getAllocationMemoryProperties(buffer.allocation);
    is_coherent = static_cast<bool>(memory_properties & vk::MemoryPropertyFlagBits::eHostCoherent);

    cursor = 0;
}

void HostRingBuffer::copy(vk::CommandBuffer cmd_buffer, const uint32_t size, const void *data, const uint32_t offset) {
    memcpy(static_cast<uint8_t *>(buffer.mapped_data) + data_offset + offset, data, size);

    if (!is_coherent)
        allocator.flushAllocation(buffer.allocation, data_offset + offset, size);
}

void HostRingBuffer::read_back(const uint32_t absolute_offset, const uint32_t size, void *dst) {
    if (!is_coherent)
        allocator.invalidateAllocation(buffer.allocation, absolute_offset, size);
    memcpy(dst, static_cast<const uint8_t *>(buffer.mapped_data) + absolute_offset, size);
}

void HostRingBuffer::flush_written(const uint32_t size) {
    if (!is_coherent)
        allocator.flushAllocation(buffer.allocation, data_offset, size);
}

void LocalRingBuffer::create() {
    // the auto_alloc default behavior should give us memory on the gpu
    // UpdateBuffer needs the buffer to have TransferDst specified
    buffer.init_buffer(usage | vk::BufferUsageFlagBits::eTransferDst);
    cursor = 0;
}

void LocalRingBuffer::copy(vk::CommandBuffer cmd_buffer, const uint32_t size, const void *data, const uint32_t offset) {
    cmd_buffer.updateBuffer(buffer.buffer, data_offset + offset, size, data);
}

void DestroyQueue::init(vk::Device device) {
    this->device = device;
}

void DestroyQueue::add_image(Image &image) {
    if (image.sampler) {
        add(image.sampler);
        image.sampler = nullptr;
    }
    if (image.view) {
        add(image.view);
        image.view = nullptr;
    }

    if (image.image) {
        add(image.image);
        image.image = nullptr;
        destroy_list.push_back(std::bit_cast<uint64_t>(image.allocation));
    }
}

void DestroyQueue::add_buffer(Buffer &buffer) {
    if (buffer.buffer) {
        add(buffer.buffer);
        buffer.buffer = nullptr;
        destroy_list.push_back(std::bit_cast<uint64_t>(buffer.allocation));
    }
}

void DestroyQueue::release(std::shared_ptr<Buffer> &&buffer) {
    if (buffer)
        released.push_back(std::move(buffer));
}

#define HANDLE_DESTROY(type)                          \
    case vk::ObjectType::e##type: {                   \
        auto vk_object = std::bit_cast<vk::type>(el); \
        device.destroy(vk_object);                    \
        break;                                        \
    }

void DestroyQueue::destroy_objects() {
    released.clear();
    if (destroy_list.empty())
        return;

    int idx = 0;
    while (idx < destroy_list.size()) {
        const vk ::ObjectType type = static_cast<vk::ObjectType>(destroy_list[idx++]);
        uint64_t el = destroy_list[idx++];
        switch (type) {
            // handle special cases apart

        case vk::ObjectType::eImage: {
            // special case: this is a vma allocation
            auto image = std::bit_cast<vk::Image>(el);
            auto allocation = std::bit_cast<vma::Allocation>(destroy_list[idx++]);
            allocator.destroyImage(image, allocation);
            break;
        }

        case vk::ObjectType::eBuffer: {
            // special case: this is a vma allocation
            auto buffer = std::bit_cast<vk::Buffer>(el);
            auto allocation = std::bit_cast<vma::Allocation>(destroy_list[idx++]);
            allocator.destroyBuffer(buffer, allocation);
            break;
        }

            HANDLE_DESTROY(ImageView)
            HANDLE_DESTROY(Sampler)
            HANDLE_DESTROY(Fence)
            HANDLE_DESTROY(Semaphore)
            HANDLE_DESTROY(Framebuffer)
            HANDLE_DESTROY(DescriptorPool)

        default:
            LOG_ERROR("Unknown object type {}", vk::to_string(type));
        }
    }

    destroy_list.clear();
}
} // namespace vkutil
