#pragma once

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>
#include <vector>

// Vulkan's functions and what a backend starts with. They're looked up when it does, as a PC may have no Vulkan.
#define DENUT_VULKAN_INSTANCE_FUNCTIONS(X)                                                                             \
    X(vkCreateDevice)                                                                                                  \
    X(vkDestroyInstance)                                                                                               \
    X(vkDestroySurfaceKHR)                                                                                             \
    X(vkEnumerateDeviceExtensionProperties)                                                                            \
    X(vkEnumeratePhysicalDevices)                                                                                      \
    X(vkGetDeviceProcAddr)                                                                                             \
    X(vkGetPhysicalDeviceFeatures2)                                                                                    \
    X(vkGetPhysicalDeviceFormatProperties)                                                                             \
    X(vkGetPhysicalDeviceMemoryProperties)                                                                             \
    X(vkGetPhysicalDeviceProperties)                                                                                   \
    X(vkGetPhysicalDeviceQueueFamilyProperties)                                                                        \
    X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)                                                                       \
    X(vkGetPhysicalDeviceSurfaceFormatsKHR)                                                                            \
    X(vkGetPhysicalDeviceSurfacePresentModesKHR)                                                                       \
    X(vkGetPhysicalDeviceSurfaceSupportKHR)

#define DENUT_VULKAN_DEVICE_FUNCTIONS(X)                                                                               \
    X(vkAcquireNextImageKHR)                                                                                           \
    X(vkAllocateCommandBuffers)                                                                                        \
    X(vkAllocateDescriptorSets)                                                                                        \
    X(vkAllocateMemory)                                                                                                \
    X(vkBeginCommandBuffer)                                                                                            \
    X(vkBindBufferMemory)                                                                                              \
    X(vkBindImageMemory)                                                                                               \
    X(vkCmdBeginRendering)                                                                                             \
    X(vkCmdBindDescriptorSets)                                                                                         \
    X(vkCmdBindIndexBuffer2)                                                                                           \
    X(vkCmdBindPipeline)                                                                                               \
    X(vkCmdBindVertexBuffers2)                                                                                         \
    X(vkCmdBlitImage)                                                                                                  \
    X(vkCmdClearAttachments)                                                                                           \
    X(vkCmdClearColorImage)                                                                                            \
    X(vkCmdClearDepthStencilImage)                                                                                     \
    X(vkCmdCopyBuffer)                                                                                                 \
    X(vkCmdCopyBufferToImage)                                                                                          \
    X(vkCmdCopyImage)                                                                                                  \
    X(vkCmdCopyImageToBuffer)                                                                                          \
    X(vkCmdDraw)                                                                                                       \
    X(vkCmdDrawIndexed)                                                                                                \
    X(vkCmdEndRendering)                                                                                               \
    X(vkCmdFillBuffer)                                                                                                 \
    X(vkCmdPipelineBarrier2)                                                                                           \
    X(vkCmdPushDescriptorSet)                                                                                          \
    X(vkCmdResetQueryPool)                                                                                             \
    X(vkCmdResolveImage)                                                                                               \
    X(vkCmdSetBlendConstants)                                                                                          \
    X(vkCmdSetCullMode)                                                                                                \
    X(vkCmdSetDepthBias)                                                                                               \
    X(vkCmdSetDepthBiasEnable)                                                                                         \
    X(vkCmdSetDepthCompareOp)                                                                                          \
    X(vkCmdSetDepthTestEnable)                                                                                         \
    X(vkCmdSetDepthWriteEnable)                                                                                        \
    X(vkCmdSetPrimitiveRestartEnable)                                                                                  \
    X(vkCmdSetPrimitiveTopology)                                                                                       \
    X(vkCmdSetScissor)                                                                                                 \
    X(vkCmdSetStencilCompareMask)                                                                                      \
    X(vkCmdSetStencilOp)                                                                                               \
    X(vkCmdSetStencilReference)                                                                                        \
    X(vkCmdSetStencilTestEnable)                                                                                       \
    X(vkCmdSetStencilWriteMask)                                                                                        \
    X(vkCmdSetViewport)                                                                                                \
    X(vkCmdUpdateBuffer)                                                                                               \
    X(vkCmdWriteTimestamp2)                                                                                            \
    X(vkCreateBuffer)                                                                                                  \
    X(vkCreateCommandPool)                                                                                             \
    X(vkCreateDescriptorPool)                                                                                          \
    X(vkCreateDescriptorSetLayout)                                                                                     \
    X(vkCreateGraphicsPipelines)                                                                                       \
    X(vkCreateImage)                                                                                                   \
    X(vkCreateImageView)                                                                                               \
    X(vkCreatePipelineCache)                                                                                           \
    X(vkCreatePipelineLayout)                                                                                          \
    X(vkCreateQueryPool)                                                                                               \
    X(vkCreateSampler)                                                                                                 \
    X(vkCreateSemaphore)                                                                                               \
    X(vkCreateShaderModule)                                                                                            \
    X(vkCreateSwapchainKHR)                                                                                            \
    X(vkDestroyBuffer)                                                                                                 \
    X(vkDestroyCommandPool)                                                                                            \
    X(vkDestroyDescriptorPool)                                                                                         \
    X(vkDestroyDescriptorSetLayout)                                                                                    \
    X(vkDestroyDevice)                                                                                                 \
    X(vkDestroyImage)                                                                                                  \
    X(vkDestroyImageView)                                                                                              \
    X(vkDestroyPipeline)                                                                                               \
    X(vkDestroyPipelineCache)                                                                                          \
    X(vkDestroyPipelineLayout)                                                                                         \
    X(vkDestroyQueryPool)                                                                                              \
    X(vkDestroySampler)                                                                                                \
    X(vkDestroySemaphore)                                                                                              \
    X(vkDestroyShaderModule)                                                                                           \
    X(vkDestroySwapchainKHR)                                                                                           \
    X(vkDeviceWaitIdle)                                                                                                \
    X(vkEndCommandBuffer)                                                                                              \
    X(vkFreeMemory)                                                                                                    \
    X(vkGetBufferMemoryRequirements)                                                                                   \
    X(vkGetDeviceQueue)                                                                                                \
    X(vkGetImageMemoryRequirements)                                                                                    \
    X(vkGetQueryPoolResults)                                                                                           \
    X(vkGetSemaphoreCounterValue)                                                                                      \
    X(vkGetSwapchainImagesKHR)                                                                                         \
    X(vkMapMemory)                                                                                                     \
    X(vkQueuePresentKHR)                                                                                               \
    X(vkQueueSubmit2)                                                                                                  \
    X(vkQueueWaitIdle)                                                                                                 \
    X(vkResetCommandPool)                                                                                              \
    X(vkResetDescriptorPool)                                                                                           \
    X(vkSignalSemaphore)                                                                                               \
    X(vkUpdateDescriptorSets)                                                                                          \
    X(vkWaitSemaphores)

namespace render::vulkan
{
#define DENUT_VULKAN_DECLARE(name) extern PFN_##name name;
DENUT_VULKAN_INSTANCE_FUNCTIONS(DENUT_VULKAN_DECLARE)
DENUT_VULKAN_DEVICE_FUNCTIONS(DENUT_VULKAN_DECLARE)
#undef DENUT_VULKAN_DECLARE

// The graphics card and its one queue, which only one thread at a time may use. There's one in a process at most.
class Device
{
public:
    Device() = default;
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    ~Device();

    bool Init(void* window, std::string* why);

    VkDevice Get() const { return m_device; }
    VkPhysicalDevice Card() const { return m_card; }
    VkSurfaceKHR Surface() const { return m_surface; }
    VkQueue Queue() const { return m_queue; }
    uint32_t QueueFamily() const { return m_family; }
    const VkPhysicalDeviceLimits& Limits() const { return m_limits; }
    bool HasClock() const { return m_hasClock; } // for its command buffers to note the time
    // Those that a swap chain made for the given one can be shown with. It's always one of them.
    std::vector<VkPresentModeKHR> PresentModesWith(VkPresentModeKHR mode) const;

    // The kind of memory to use of those in types, a bit for each. UINT32_MAX when there's none with what's needed.
    uint32_t MemoryType(uint32_t types, VkMemoryPropertyFlags needed, VkMemoryPropertyFlags preferred = 0) const;

private:
    bool CreateInstance(std::string* why);
    bool CanUse(VkPhysicalDevice card, std::string* why); // and notes what it's found to have
    bool ChooseCard(std::string* why);
    bool CreateDevice(std::string* why);

    VkInstance m_instance = VK_NULL_HANDLE;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    VkPhysicalDevice m_card = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_queue = VK_NULL_HANDLE;
    uint32_t m_family = 0;
    VkPhysicalDeviceLimits m_limits{};
    VkPhysicalDeviceMemoryProperties m_memory{};
    const char* m_robustness = nullptr; // the extension's name, of which there are two
    PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR m_getSurface = nullptr; // when there's what the next needs
    bool m_changesPresentModes = false;
    bool m_hasClock = false;
};
} // namespace render::vulkan
