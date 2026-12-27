#pragma once

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include "render/memory_pool.h"
#include "render/vulkan_api.h"

namespace render::vulkan
{
// One of Vulkan's objects, which goes when this does. Destroy is one of the functions of vulkan_api.h.
template <typename Handle, auto& Destroy>
class Owned
{
public:
    Owned() = default;
    Owned(VkDevice device, Handle handle) : m_device(device), m_handle(handle) {}
    Owned(Owned&& other) noexcept
        : m_device(other.m_device), m_handle(std::exchange(other.m_handle, Handle(VK_NULL_HANDLE)))
    {
    }
    Owned& operator=(Owned&& other) noexcept
    {
        std::swap(m_device, other.m_device);
        std::swap(m_handle, other.m_handle);
        return *this;
    }
    ~Owned()
    {
        if (m_handle)
            Destroy(m_device, m_handle, nullptr);
    }

    Handle Get() const { return m_handle; }
    explicit operator bool() const { return m_handle != Handle(VK_NULL_HANDLE); }

private:
    VkDevice m_device = VK_NULL_HANDLE;
    Handle m_handle = VK_NULL_HANDLE;
};

using OwnedMemory = Owned<VkDeviceMemory, vkFreeMemory>;
using OwnedBuffer = Owned<VkBuffer, vkDestroyBuffer>;
using OwnedImage = Owned<VkImage, vkDestroyImage>;
using OwnedView = Owned<VkImageView, vkDestroyImageView>;
using OwnedSampler = Owned<VkSampler, vkDestroySampler>;
using OwnedSemaphore = Owned<VkSemaphore, vkDestroySemaphore>;
using OwnedPool = Owned<VkDescriptorPool, vkDestroyDescriptorPool>;
using OwnedSetLayout = Owned<VkDescriptorSetLayout, vkDestroyDescriptorSetLayout>;
using OwnedLayout = Owned<VkPipelineLayout, vkDestroyPipelineLayout>;
using OwnedPipeline = Owned<VkPipeline, vkDestroyPipeline>;
using OwnedCache = Owned<VkPipelineCache, vkDestroyPipelineCache>;

using HeapPool = MemoryPool<OwnedMemory>;
using HeapPlace = HeapPool::Place;

struct BufferObject
{
    OwnedMemory memory; // none when it has a place in a pool
    OwnedBuffer buffer;
    std::byte* mapped = nullptr; // for the CPU, if it can get at it
};

struct ImageObject
{
    OwnedMemory memory; // the same
    OwnedImage image;
    std::vector<OwnedView> views;
};
} // namespace render::vulkan
