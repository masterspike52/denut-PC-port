#pragma once

#include <array>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

#include "render/card_clock.h"
#include "render/command_recorder.h"
#include "render/vulkan_api.h"
#include "render/vulkan_recording.h"

// Vulkan's part of CommandRecorder and PictureQueue. Only the latter's thread uses the queue and the swap chain.
namespace render::vulkan
{
class ListClockVulkan final : public ListClock
{
public:
    static std::unique_ptr<ListClockVulkan> Make(VkDevice device); // or null
    ~ListClockVulkan() override { vkDestroyQueryPool(m_device, m_queries, nullptr); }
    void OpenList(VkCommandBuffer commands);

private:
    void Begin() override { vkCmdResetQueryPool(m_commands, m_queries, 0, kMostTimes); }
    void Note(uint32_t index) override
    {
        vkCmdWriteTimestamp2(m_commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, m_queries, index);
    }
    void End(uint32_t) override {}
    bool Read(std::span<uint64_t> times) const override;

    VkDevice m_device = VK_NULL_HANDLE;
    VkCommandBuffer m_commands = VK_NULL_HANDLE;
    VkQueryPool m_queries = VK_NULL_HANDLE;
};

class PictureDevice
{
public:
    struct List
    {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        ListClock* clock = nullptr; // or null when it isn't timed
    };
    using Recording = vulkan::Recording*;

    // What puts everything back as it was when a picture's commands began, so that they can be run again.
    struct Loop
    {
        struct Image
        {
            VkImage to;
            VkImage from;
            ImageShape shape;
        };
        struct Buffer
        {
            VkBuffer to;
            VkBuffer from;
            VkDeviceSize size;
        };
        std::vector<VkImageMemoryBarrier2> before;
        std::vector<Image> images;
        std::vector<Buffer> buffers; // which need no barriers
        std::vector<VkImageMemoryBarrier2> after;
    };

    struct Frame : ShownFrame
    {
        VkImage image = VK_NULL_HANDLE; // in kBackBufferFormat, and ready to be copied from
        VkExtent2D size{};
        Loop loop;
    };

    // Two command buffers with the memory for them.
    class Lists
    {
    public:
        Lists() = default;
        Lists(const Lists&) = delete;
        Lists& operator=(const Lists&) = delete;
        ~Lists();

        bool Record(const PictureDevice& device, const std::vector<CommandStream<vulkan::Recording*>>& streams,
                    bool hasTwin);
        List First() const { return m_recorded[0]; }
        List Twin() const { return m_recorded[1]; }

        bool Make(const Device& device);
        void Reset() const; // once the GPU is done with both
        VkCommandBuffer Open(uint32_t list, bool isOnce) const;
        List OpenWithClock(const CardClock& card, uint32_t list, bool isOnce); // when it's to be timed

    private:
        VkDevice m_device = VK_NULL_HANDLE;
        VkCommandPool m_pool = VK_NULL_HANDLE;
        VkCommandBuffer m_lists[2] = {};
        std::unique_ptr<ListClockVulkan> m_clocks[2]; // once they're needed
        List m_recorded[2];
    };

    struct Kept
    {
        VkDevice device = VK_NULL_HANDLE;
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        Lists lists;

        ~Kept();
    };

    PictureDevice() = default;
    PictureDevice(const PictureDevice&) = delete;
    PictureDevice& operator=(const PictureDevice&) = delete;
    ~PictureDevice();

    // The fence is the timeline semaphore that Signal signals.
    bool Start(const Device& device, void* window, VkSemaphore fence);

    // The constant buffer with how much of the way from the picture before is left, from 1 to 0.
    VkBuffer LeftBuffer() const { return m_left; }
    uint64_t DoneValue() const { return ValueOf(m_fence); } // on any thread
    bool WaitForValue(uint64_t value) const;                // the same

    void Execute(const std::vector<List>& lists, bool hasMore);
    void Signal(uint64_t value);
    void SignalPicture(uint64_t number);
    uint64_t DonePicture() const { return ValueOf(m_pictures); }
    void WaitForPicture(uint64_t number) const;
    void SetEventAt(uint64_t number, platform::Event* event);
    void NoteDone(uint64_t number) { m_clock.NoteDone(number); }
    CardTimes TakeTimes() { return m_clock.Take(); } // on any thread

    void BeginPicture(uint64_t number, const Frame* again, float left);
    void CopyToWindow(uint64_t number, const Frame& frame);
    bool Present(const Frame& frame, uint32_t syncInterval);

    uint32_t MostKept(const Frame& frame) const;
    std::unique_ptr<Kept> MakeKept(const Frame& frame) const;
    Frame Keep(Kept& kept, const Frame& frame);

private:
    // For the few commands that each picture has of its own.
    struct Slot
    {
        Lists lists;
        VkSemaphore acquired = VK_NULL_HANDLE; // the window's image is there
        uint64_t number = 0;                   // the picture that used it
    };

    struct WindowImage
    {
        VkImage image;
        VkSemaphore copied; // it can be shown
    };

    static constexpr uint32_t kSlots = 6;
    static constexpr uint32_t kNoImage = UINT32_MAX;

    uint64_t ValueOf(VkSemaphore fence) const;
    VkSemaphore MakeSemaphore(bool isFence) const;
    List Open(uint64_t number, uint32_t list);
    void Close(const List& list); // and holds it back until the next Flush
    void Flush(const VkSemaphoreSubmitInfo* signal);
    void Watch();

    VkPresentModeKHR PresentModeFor(uint32_t syncInterval, bool replaces) const;
    bool MakeSwapChain(VkPresentModeKHR mode);
    void DropSwapChain();
    bool FitsWindow() const;
    bool CanShowWith(VkPresentModeKHR mode) const;
    bool AcquireImage(VkSemaphore acquired, VkPresentModeKHR mode);

    const Device* m_device = nullptr;
    void* m_window = nullptr;
    VkSemaphore m_fence = VK_NULL_HANDLE;    // the caller's
    VkSemaphore m_pictures = VK_NULL_HANDLE; // counts them
    VkBuffer m_left = VK_NULL_HANDLE;
    VkDeviceMemory m_leftMemory = VK_NULL_HANDLE;
    std::array<Slot, kSlots> m_slots;
    std::vector<VkCommandBufferSubmitInfo> m_held; // for the next Flush
    CardClock m_clock;

    VkSwapchainKHR m_swapChain = VK_NULL_HANDLE;
    VkExtent2D m_size{};
    std::vector<VkPresentModeKHR> m_modes; // that the window can be shown with
    std::vector<VkPresentModeKHR> m_swapChainModes; // the ones for this swap chain
    std::vector<WindowImage> m_images;
    uint32_t m_image = kNoImage; // to be shown next
    bool m_isStale = false;      // the swap chain doesn't fit the window any more
    int64_t m_waited = 0;        // for that image

    // The thread that sets the event.
    std::thread m_watcher;
    std::mutex m_mutex; // for the rest
    std::condition_variable m_wake;
    uint64_t m_watched = 0;
    platform::Event* m_event = nullptr;
    bool m_ends = false;
};
} // namespace render::vulkan
