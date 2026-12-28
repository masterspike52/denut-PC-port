#include "render/picture_device_vulkan.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "platform/platform.h"
#include "platform/window.h"
#include "render/picture_rate.h"
#include "render/vulkan_states.h"

namespace render::vulkan
{
namespace
{
constexpr uint32_t kConstantBytes = 256;
constexpr uint32_t kWantedImages = 5; // the display has up to 4, and the GPU shouldn't wait for it
constexpr VkImageSubresourceRange kColorImage = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

// All that a picture's commands do with buffers comes before what's done ahead of the next, or the other way round.
constexpr VkPipelineStageFlags2 kBufferStages =
    VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_2_PRE_RASTERIZATION_SHADERS_BIT |
    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;

VkMemoryBarrier2 MemoryBarrier(VkPipelineStageFlags2 from, VkAccessFlags2 written, VkPipelineStageFlags2 to,
                               VkAccessFlags2 used)
{
    VkMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    barrier.srcStageMask = from;
    barrier.srcAccessMask = written;
    barrier.dstStageMask = to;
    barrier.dstAccessMask = used;
    return barrier;
}

// To or from being shown, for the copy.
VkImageMemoryBarrier2 WindowBarrier(VkImage image, bool isBefore)
{
    VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    barrier.srcStageMask = barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    (isBefore ? barrier.dstAccessMask : barrier.srcAccessMask) = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.oldLayout = isBefore ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = isBefore ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = kColorImage;
    return barrier;
}

VkSemaphoreSubmitInfo SemaphoreAt(VkSemaphore semaphore, uint64_t value, VkPipelineStageFlags2 stages)
{
    VkSemaphoreSubmitInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    info.semaphore = semaphore;
    info.value = value;
    info.stageMask = stages;
    return info;
}
} // namespace

std::unique_ptr<ListClockVulkan> ListClockVulkan::Make(VkDevice device)
{
    auto clock = std::make_unique<ListClockVulkan>();
    clock->m_device = device;
    VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = kMostTimes;
    return vkCreateQueryPool(device, &info, nullptr, &clock->m_queries) == VK_SUCCESS ? std::move(clock) : nullptr;
}

void ListClockVulkan::OpenList(VkCommandBuffer commands)
{
    m_commands = commands;
    Open();
}

bool ListClockVulkan::Read(std::span<uint64_t> times) const
{
    return vkGetQueryPoolResults(m_device, m_queries, 0, static_cast<uint32_t>(times.size()), times.size_bytes(),
                                 times.data(), sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS;
}

PictureDevice::Lists::~Lists()
{
    if (m_pool)
        vkDestroyCommandPool(m_device, m_pool, nullptr);
}

bool PictureDevice::Lists::Make(const Device& device)
{
    if (m_pool)
        return true;
    m_device = device.Get();
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.queueFamilyIndex = device.QueueFamily();
    if (vkCreateCommandPool(m_device, &pool, nullptr, &m_pool) != VK_SUCCESS)
        return false;
    VkCommandBufferAllocateInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    info.commandPool = m_pool;
    info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    info.commandBufferCount = static_cast<uint32_t>(std::size(m_lists));
    return vkAllocateCommandBuffers(m_device, &info, m_lists) == VK_SUCCESS;
}

void PictureDevice::Lists::Reset() const
{
    vkResetCommandPool(m_device, m_pool, 0);
}

VkCommandBuffer PictureDevice::Lists::Open(uint32_t list, bool isOnce) const
{
    VkCommandBufferBeginInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    info.flags = isOnce ? VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT : 0;
    vkBeginCommandBuffer(m_lists[list], &info);
    return m_lists[list];
}

PictureDevice::List PictureDevice::Lists::OpenWithClock(const CardClock& card, uint32_t list, bool isOnce)
{
    std::unique_ptr<ListClockVulkan>& clock = m_clocks[list];
    m_recorded[list] = {Open(list, isOnce)};
    if (!card.IsOn())
        return m_recorded[list];
    if (!clock)
        clock = ListClockVulkan::Make(m_device);
    if (clock)
        clock->OpenList(m_lists[list]);
    m_recorded[list].clock = clock.get();
    return m_recorded[list];
}

bool PictureDevice::Lists::Record(const PictureDevice& device,
                                  const std::vector<CommandStream<vulkan::Recording*>>& streams, bool hasTwin)
{
    if (!Make(*device.m_device))
        return false;
    Reset();
    for (uint32_t i = 0; i < (hasTwin ? 2u : 1u); ++i)
    {
        const List list = OpenWithClock(device.m_clock, i, !hasTwin);
        vulkan::Recording recording(list.commands, list.clock);
        for (const CommandStream<vulkan::Recording*>& stream : streams)
            stream.Play(&recording);
        const VkCommandBuffer commands = recording.Apart();
        if (list.clock)
            list.clock->Close();
        if (vkEndCommandBuffer(commands) != VK_SUCCESS)
            return false;
    }
    return true;
}

PictureDevice::Kept::~Kept()
{
    if (image)
        vkDestroyImage(device, image, nullptr);
    if (memory)
        vkFreeMemory(device, memory, nullptr);
}

PictureDevice::~PictureDevice()
{
    if (m_watcher.joinable())
    {
        {
            const std::lock_guard lock(m_mutex);
            m_ends = true;
        }
        m_wake.notify_all();
        m_watcher.join();
    }
    if (!m_device)
        return;
    const VkDevice device = m_device->Get();
    vkDeviceWaitIdle(device);
    DropSwapChain();
    for (const Slot& slot : m_slots)
        vkDestroySemaphore(device, slot.acquired, nullptr);
    vkDestroySemaphore(device, m_pictures, nullptr);
    vkDestroyBuffer(device, m_left, nullptr);
    vkFreeMemory(device, m_leftMemory, nullptr);
}

VkSemaphore PictureDevice::MakeSemaphore(bool isFence) const
{
    VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
    type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    info.pNext = isFence ? &type : nullptr;
    VkSemaphore semaphore = VK_NULL_HANDLE;
    vkCreateSemaphore(m_device->Get(), &info, nullptr, &semaphore);
    return semaphore;
}

bool PictureDevice::Start(const Device& device, void* window, VkSemaphore fence)
{
    m_device = &device;
    m_window = window;
    m_fence = fence;
    m_pictures = MakeSemaphore(true);
    for (Slot& slot : m_slots)
    {
        slot.acquired = MakeSemaphore(false);
        if (!slot.acquired || !slot.lists.Make(device))
            return false;
    }

    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = kConstantBytes;
    info.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (!m_pictures || vkCreateBuffer(device.Get(), &info, nullptr, &m_left) != VK_SUCCESS)
        return false;
    VkMemoryRequirements need{};
    vkGetBufferMemoryRequirements(device.Get(), m_left, &need);
    VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    memory.allocationSize = need.size;
    memory.memoryTypeIndex = device.MemoryType(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(device.Get(), &memory, nullptr, &m_leftMemory) != VK_SUCCESS ||
        vkBindBufferMemory(device.Get(), m_left, m_leftMemory, 0) != VK_SUCCESS)
        return false;

    uint32_t count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(device.Card(), device.Surface(), &count, nullptr);
    m_modes.resize(count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(device.Card(), device.Surface(), &count, m_modes.data());
    uint32_t width = 0;
    uint32_t height = 0;
    if (!MakeSwapChain(PresentModeFor(g_waitsForVerticalBlank ? 1 : 0, false)) &&
        platform::WindowSize(window, &width, &height) && width && height)
        return false; // it isn't minimized
    m_watcher = std::thread([this] { Watch(); });
    if (device.HasClock())
        m_clock.Start(device.Limits().timestampPeriod / 1e6);
    return true;
}

uint64_t PictureDevice::ValueOf(VkSemaphore fence) const
{
    uint64_t value = 0;
    vkGetSemaphoreCounterValue(m_device->Get(), fence, &value);
    return value;
}

bool PictureDevice::WaitForValue(uint64_t value) const
{
    VkSemaphoreWaitInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
    info.semaphoreCount = 1;
    info.pSemaphores = &m_fence;
    info.pValues = &value;
    return vkWaitSemaphores(m_device->Get(), &info, UINT64_MAX) == VK_SUCCESS;
}

void PictureDevice::WaitForPicture(uint64_t number) const
{
    VkSemaphoreWaitInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
    info.semaphoreCount = 1;
    info.pSemaphores = &m_pictures;
    info.pValues = &number;
    vkWaitSemaphores(m_device->Get(), &info, UINT64_MAX);
}

void PictureDevice::SetEventAt(uint64_t number, platform::Event* event)
{
    if (DonePicture() >= number)
    {
        platform::SetEvent(event);
        return;
    }
    {
        const std::lock_guard lock(m_mutex);
        m_watched = std::max(m_watched, number);
        m_event = event;
    }
    m_wake.notify_one();
}

void PictureDevice::Watch()
{
    platform::SetCurrentThreadPriority(1);
    uint64_t seen = 0;
    std::unique_lock lock(m_mutex);
    for (;;)
    {
        m_wake.wait(lock, [&] { return m_ends || m_watched > seen; });
        if (m_ends)
            return;
        seen = m_watched;
        platform::Event* const event = m_event;
        lock.unlock();
        WaitForPicture(seen);
        platform::SetEvent(event);
        lock.lock();
    }
}

void PictureDevice::Execute(const std::vector<List>& lists, bool hasMore)
{
    for (const List& list : lists)
    {
        VkCommandBufferSubmitInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        info.commandBuffer = list.commands;
        m_held.push_back(info);
        m_clock.AddRun(list.clock);
    }
    if (!hasMore)
        Flush(nullptr);
}

void PictureDevice::Flush(const VkSemaphoreSubmitInfo* signal)
{
    if (m_held.empty() && !signal)
        return;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.commandBufferInfoCount = static_cast<uint32_t>(m_held.size());
    submit.pCommandBufferInfos = m_held.data();
    submit.signalSemaphoreInfoCount = signal ? 1 : 0;
    submit.pSignalSemaphoreInfos = signal;
    vkQueueSubmit2(m_device->Queue(), 1, &submit, VK_NULL_HANDLE);
    m_held.clear();
}

void PictureDevice::Signal(uint64_t value)
{
    const VkSemaphoreSubmitInfo signal = SemaphoreAt(m_fence, value, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
    Flush(&signal);
}

// After CopyToWindow the copy is the last of what's held back, and it alone waits for the window's image.
void PictureDevice::SignalPicture(uint64_t number)
{
    const VkSemaphoreSubmitInfo picture = SemaphoreAt(m_pictures, number, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
    m_clock.EndPicture(number);
    if (m_image == kNoImage || m_held.empty())
    {
        Flush(&picture);
        return;
    }
    const VkSemaphoreSubmitInfo acquired =
        SemaphoreAt(m_slots[number % kSlots].acquired, 0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
    const VkSemaphoreSubmitInfo signals[] = {
        picture, SemaphoreAt(m_images[m_image].copied, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT)};
    VkSubmitInfo2 submits[2] = {{VK_STRUCTURE_TYPE_SUBMIT_INFO_2}, {VK_STRUCTURE_TYPE_SUBMIT_INFO_2}};
    submits[0].commandBufferInfoCount = static_cast<uint32_t>(m_held.size() - 1);
    submits[0].pCommandBufferInfos = m_held.data();
    submits[1].waitSemaphoreInfoCount = 1;
    submits[1].pWaitSemaphoreInfos = &acquired;
    submits[1].commandBufferInfoCount = 1;
    submits[1].pCommandBufferInfos = &m_held.back();
    submits[1].signalSemaphoreInfoCount = static_cast<uint32_t>(std::size(signals));
    submits[1].pSignalSemaphoreInfos = signals;
    const uint32_t first = m_held.size() > 1 ? 0 : 1;
    vkQueueSubmit2(m_device->Queue(), 2 - first, submits + first, VK_NULL_HANDLE);
    m_held.clear();
}

// The one list has what comes ahead of the picture, and the other what comes after it.
PictureDevice::List PictureDevice::Open(uint64_t number, uint32_t list)
{
    Slot& slot = m_slots[number % kSlots];
    if (slot.number != number)
    {
        if (DonePicture() < slot.number)
            WaitForPicture(slot.number);
        slot.number = number;
        slot.lists.Reset();
    }
    return slot.lists.OpenWithClock(m_clock, list, true);
}

void PictureDevice::Close(const List& list)
{
    if (list.clock)
        list.clock->Close();
    if (vkEndCommandBuffer(list.commands) == VK_SUCCESS)
        Execute({list}, true);
}

void PictureDevice::BeginPicture(uint64_t number, const Frame* again, float left)
{
    const List opened = Open(number, 0);
    const VkCommandBuffer list = opened.commands;
    const VkMemoryBarrier2 before =
        MemoryBarrier(kBufferStages, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);
    AddBarriers(list, again ? std::span(again->loop.before) : std::span<const VkImageMemoryBarrier2>(), &before);
    if (again)
    {
        for (const Loop::Image& image : again->loop.images)
            CopyImage(list, image.to, image.from, image.shape);
        for (const Loop::Buffer& buffer : again->loop.buffers)
        {
            const VkBufferCopy region = {0, 0, buffer.size};
            vkCmdCopyBuffer(list, buffer.from, buffer.to, 1, &region);
        }
    }
    vkCmdUpdateBuffer(list, m_left, 0, sizeof(left), &left);
    const VkMemoryBarrier2 after = MemoryBarrier(VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                                 kBufferStages, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    AddBarriers(list, again ? std::span(again->loop.after) : std::span<const VkImageMemoryBarrier2>(), &after);
    Close(opened);
}

// Without waiting for the display, a new picture takes the place of the one that waits when that has to be so.
VkPresentModeKHR PictureDevice::PresentModeFor(uint32_t syncInterval, bool replaces) const
{
    const auto has = [&](VkPresentModeKHR mode) { return std::find(m_modes.begin(), m_modes.end(), mode) != m_modes.end(); };
    if (syncInterval)
        return VK_PRESENT_MODE_FIFO_KHR; // which there always is
    if (!replaces && has(VK_PRESENT_MODE_IMMEDIATE_KHR))
        return VK_PRESENT_MODE_IMMEDIATE_KHR;
    return has(VK_PRESENT_MODE_MAILBOX_KHR) ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;
}

bool PictureDevice::MakeSwapChain(VkPresentModeKHR mode)
{
    const VkDevice device = m_device->Get();
    VkSurfaceCapabilitiesKHR surface{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_device->Card(), m_device->Surface(), &surface) != VK_SUCCESS)
        return false;
    if (!surface.currentExtent.width || !surface.currentExtent.height)
        return false; // the window is minimized
    VkExtent2D size = surface.currentExtent;
    if (size.width == UINT32_MAX) // the window takes any, as Wayland's do
    {
        if (!platform::WindowSize(m_window, &size.width, &size.height) || !size.width || !size.height)
            return false;
        size.width = std::clamp(size.width, surface.minImageExtent.width, surface.maxImageExtent.width);
        size.height = std::clamp(size.height, surface.minImageExtent.height, surface.maxImageExtent.height);
    }

    m_swapChainModes = m_device->PresentModesWith(mode);
    VkSwapchainPresentModesCreateInfoKHR modes{VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_MODES_CREATE_INFO_KHR};
    modes.presentModeCount = static_cast<uint32_t>(m_swapChainModes.size());
    modes.pPresentModes = m_swapChainModes.data();

    const VkSwapchainKHR old = m_swapChain;
    VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.pNext = m_swapChainModes.size() > 1 ? &modes : nullptr;
    info.surface = m_device->Surface();
    info.minImageCount = std::max(kWantedImages, surface.minImageCount);
    if (surface.maxImageCount)
        info.minImageCount = std::min(info.minImageCount, surface.maxImageCount);
    info.imageFormat = FormatOf(kBackBufferFormat);
    info.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    info.imageExtent = size;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.preTransform = surface.currentTransform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = mode;
    info.clipped = VK_TRUE;
    info.oldSwapchain = old;
    VkSwapchainKHR made = VK_NULL_HANDLE;
    if (old)
        vkQueueWaitIdle(m_device->Queue());
    const VkResult result = vkCreateSwapchainKHR(device, &info, nullptr, &made);
    DropSwapChain();
    if (result != VK_SUCCESS)
        return false;
    m_swapChain = made;
    m_size = size;
    m_isStale = false;

    uint32_t count = 0;
    vkGetSwapchainImagesKHR(device, m_swapChain, &count, nullptr);
    std::vector<VkImage> images(count);
    vkGetSwapchainImagesKHR(device, m_swapChain, &count, images.data());
    for (const VkImage image : images)
        m_images.push_back({image, MakeSemaphore(false)});
    return true;
}

void PictureDevice::DropSwapChain()
{
    const VkDevice device = m_device->Get();
    for (const WindowImage& image : m_images)
        vkDestroySemaphore(device, image.copied, nullptr);
    m_images.clear();
    if (m_swapChain)
        vkDestroySwapchainKHR(device, std::exchange(m_swapChain, VK_NULL_HANDLE), nullptr);
}

bool PictureDevice::FitsWindow() const
{
    uint32_t width = 0;
    uint32_t height = 0;
    return !platform::WindowSize(m_window, &width, &height) || (width == m_size.width && height == m_size.height);
}

bool PictureDevice::CanShowWith(VkPresentModeKHR mode) const
{
    return std::find(m_swapChainModes.begin(), m_swapChainModes.end(), mode) != m_swapChainModes.end();
}

// The GPU gets what's held back before anything here waits for the display.
bool PictureDevice::AcquireImage(VkSemaphore acquired, VkPresentModeKHR mode)
{
    constexpr uint64_t kLongestWait = 1'000'000'000;
    constexpr uint32_t kTries = 2;
    const VkDevice device = m_device->Get();
    for (uint32_t i = 0; i < kTries; ++i)
    {
        if (!m_swapChain || m_isStale || !FitsWindow() || !CanShowWith(mode))
        {
            Flush(nullptr);
            if (!MakeSwapChain(mode))
                return false;
        }
        VkResult result = vkAcquireNextImageKHR(device, m_swapChain, 0, acquired, VK_NULL_HANDLE, &m_image);
        if (result == VK_NOT_READY || result == VK_TIMEOUT)
        {
            Flush(nullptr);
            const int64_t begun = platform::QueryCounter();
            result = vkAcquireNextImageKHR(device, m_swapChain, kLongestWait, acquired, VK_NULL_HANDLE, &m_image);
            m_waited += platform::QueryCounter() - begun;
        }
        if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR)
            return true;
        m_image = kNoImage;
        m_isStale = true;
        if (result != VK_ERROR_OUT_OF_DATE_KHR)
            return false;
    }
    return false;
}

void PictureDevice::CopyToWindow(uint64_t number, const Frame& frame)
{
    const List opened = Open(number, 1);
    const VkCommandBuffer list = opened.commands;
    m_waited = 0;
    if (!AcquireImage(m_slots[number % kSlots].acquired, PresentModeFor(frame.syncInterval, false)))
    {
        vkEndCommandBuffer(list);
        return;
    }
    const VkImage window = m_images[m_image].image;
    const VkImageMemoryBarrier2 before = WindowBarrier(window, true);
    AddBarriers(list, {&before, 1}, nullptr);
    if (frame.size.width == m_size.width && frame.size.height == m_size.height)
        CopyImage(list, window, frame.image, {{m_size.width, m_size.height, 1}, 1, 1, VK_IMAGE_ASPECT_COLOR_BIT});
    else
    {
        const auto corner = [](const VkExtent2D& size)
        { return VkOffset3D{static_cast<int32_t>(size.width), static_cast<int32_t>(size.height), 1}; };
        VkImageBlit region{};
        region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.srcOffsets[1] = corner(frame.size);
        region.dstOffsets[1] = corner(m_size);
        vkCmdBlitImage(list, frame.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, window,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);
    }
    const VkImageMemoryBarrier2 after = WindowBarrier(window, false);
    AddBarriers(list, {&after, 1}, nullptr);
    Close(opened);
}

bool PictureDevice::Present(const Frame& frame, uint32_t syncInterval)
{
    if (m_image != kNoImage)
    {
        const uint32_t image = std::exchange(m_image, kNoImage);
        VkPresentModeKHR mode = PresentModeFor(syncInterval, frame.syncInterval != 0);
        if (!CanShowWith(mode))
            mode = PresentModeFor(frame.syncInterval, false);
        VkSwapchainPresentModeInfoKHR modes{VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_MODE_INFO_KHR};
        modes.swapchainCount = 1;
        modes.pPresentModes = &mode;
        VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        info.pNext = m_swapChainModes.size() > 1 ? &modes : nullptr;
        info.waitSemaphoreCount = 1;
        info.pWaitSemaphores = &m_images[image].copied;
        info.swapchainCount = 1;
        info.pSwapchains = &m_swapChain;
        info.pImageIndices = &image;
        const int64_t begun = platform::QueryCounter();
        if (vkQueuePresentKHR(m_device->Queue(), &info) == VK_ERROR_OUT_OF_DATE_KHR)
            m_isStale = true;
        m_waited += platform::QueryCounter() - begun;
    }
    for (uint32_t i = 1; i < syncInterval; ++i)
        platform::WaitForVerticalBlank();
    return m_waited * kFullWaitsPerSecond > platform::QueryFrequency();
}

uint32_t PictureDevice::MostKept(const Frame& frame) const
{
    return MostKeptPictures(frame.size.width, frame.size.height);
}

std::unique_ptr<PictureDevice::Kept> PictureDevice::MakeKept(const Frame& frame) const
{
    const VkDevice device = m_device->Get();
    auto kept = std::make_unique<Kept>();
    kept->device = device;
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = FormatOf(kBackBufferFormat);
    info.extent = {frame.size.width, frame.size.height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (vkCreateImage(device, &info, nullptr, &kept->image) != VK_SUCCESS)
        return nullptr;
    VkMemoryRequirements need{};
    vkGetImageMemoryRequirements(device, kept->image, &need);
    VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    memory.allocationSize = need.size;
    memory.memoryTypeIndex = m_device->MemoryType(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(device, &memory, nullptr, &kept->memory) != VK_SUCCESS ||
        vkBindImageMemory(device, kept->image, kept->memory, 0) != VK_SUCCESS || !kept->lists.Make(*m_device))
        return nullptr;
    return kept;
}

PictureDevice::Frame PictureDevice::Keep(Kept& kept, const Frame& frame)
{
    kept.lists.Reset();
    const VkCommandBuffer list = kept.lists.Open(0, true);
    const VkImageMemoryBarrier2 before = ImageBarrier(kept.image, kColorImage, kNoState, kCopyDest);
    AddBarriers(list, {&before, 1}, nullptr);
    CopyImage(list, kept.image, frame.image,
              {{frame.size.width, frame.size.height, 1}, 1, 1, VK_IMAGE_ASPECT_COLOR_BIT});
    const VkImageMemoryBarrier2 after = ImageBarrier(kept.image, kColorImage, kCopyDest, kCopySource);
    AddBarriers(list, {&after, 1}, nullptr);
    Close({list});
    Flush(nullptr);
    Frame shown = frame;
    shown.image = kept.image;
    return shown;
}
} // namespace render::vulkan
