#include <windows.h>

#define VK_USE_PLATFORM_WIN32_KHR
#include "render/vulkan_window.h"

namespace render::vulkan
{
PFN_vkGetInstanceProcAddr OpenLibrary()
{
    static const HMODULE library = ::LoadLibraryW(L"vulkan-1.dll");
    return library ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(::GetProcAddress(library, "vkGetInstanceProcAddr"))
                   : nullptr;
}

std::vector<const char*> WindowExtensions()
{
    return {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
}

VkSurfaceKHR MakeSurface(VkInstance instance, PFN_vkGetInstanceProcAddr getProcedure, void* window)
{
    const auto create = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(getProcedure(instance, "vkCreateWin32SurfaceKHR"));
    VkWin32SurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    info.hinstance = ::GetModuleHandleW(nullptr);
    info.hwnd = static_cast<HWND>(window);
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (create && create(instance, &info, nullptr, &surface) == VK_SUCCESS)
        return surface;
    return VK_NULL_HANDLE;
}
} // namespace render::vulkan
