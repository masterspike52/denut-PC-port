#include "render/vulkan_window.h"

#include <SDL3/SDL_vulkan.h>

#include "platform/main_thread_sdl.h"

namespace render::vulkan
{
PFN_vkGetInstanceProcAddr OpenLibrary()
{
    static const PFN_vkGetInstanceProcAddr getProcedure = []
    {
        PFN_vkGetInstanceProcAddr found = nullptr;
        if (platform::sdl::HasStarted())
            platform::sdl::OnMainThread(
                [&]
                {
                    if (SDL_Vulkan_LoadLibrary(nullptr))
                        found = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
                });
        return found;
    }();
    return getProcedure;
}

std::vector<const char*> WindowExtensions()
{
    uint32_t count = 0;
    const char* const* const names = SDL_Vulkan_GetInstanceExtensions(&count);
    return names ? std::vector<const char*>(names, names + count) : std::vector<const char*>();
}

VkSurfaceKHR MakeSurface(VkInstance instance, PFN_vkGetInstanceProcAddr, void* window)
{
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    platform::sdl::OnMainThread(
        [&]
        {
            if (!SDL_Vulkan_CreateSurface(static_cast<SDL_Window*>(window), instance, nullptr, &surface))
                surface = VK_NULL_HANDLE;
        });
    return surface;
}
} // namespace render::vulkan
