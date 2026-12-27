#pragma once

#include "render/vulkan_api.h"

// What of Vulkan's start is different on each system.
namespace render::vulkan
{
PFN_vkGetInstanceProcAddr OpenLibrary(); // null when Vulkan isn't installed; it stays loaded
const char* WindowExtension();           // the instance's, which MakeSurface needs
VkSurfaceKHR MakeSurface(VkInstance instance, PFN_vkGetInstanceProcAddr getProcedure, void* window); // or null
} // namespace render::vulkan
