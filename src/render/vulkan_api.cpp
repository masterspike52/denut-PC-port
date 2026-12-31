#include "render/vulkan_api.h"

#include <algorithm>
#include <iterator>
#include <string_view>
#include <vector>

#include "render/backend.h"
#include "render/vulkan_window.h"

namespace render::vulkan
{
#define DENUT_VULKAN_DEFINE(name) PFN_##name name = nullptr;
DENUT_VULKAN_INSTANCE_FUNCTIONS(DENUT_VULKAN_DEFINE)
DENUT_VULKAN_DEVICE_FUNCTIONS(DENUT_VULKAN_DEFINE)
#undef DENUT_VULKAN_DEFINE

namespace
{
constexpr uint32_t kVersion = VK_API_VERSION_1_4;

bool Fail(std::string* why, const char* what)
{
    if (why)
        *why = std::string("Vulkan: ") + what;
    return false;
}

bool Has(const std::vector<VkExtensionProperties>& extensions, std::string_view name)
{
    return std::any_of(extensions.begin(), extensions.end(),
                       [&](const VkExtensionProperties& each) { return name == each.extensionName; });
}

// All that's asked of a graphics card, and what is then turned on.
struct Features
{
    VkPhysicalDeviceFeatures2 base{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    VkPhysicalDeviceVulkan11Features vulkan11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceVulkan12Features vulkan12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan13Features vulkan13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan14Features vulkan14{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES};
    VkPhysicalDeviceRobustness2FeaturesKHR robustness{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_KHR};
    VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR swapChain{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_KHR};

    Features()
    {
        base.pNext = &vulkan11;
        vulkan11.pNext = &vulkan12;
        vulkan12.pNext = &vulkan13;
        vulkan13.pNext = &vulkan14;
        vulkan14.pNext = &robustness;
    }
    Features(const Features&) = delete;
    Features& operator=(const Features&) = delete;

    // Those the backend can't do without.
    template <typename Visit>
    void ForEachNeeded(const Visit& visit)
    {
        visit(base.features.robustBufferAccess);
        visit(base.features.independentBlend);
        visit(base.features.sampleRateShading);
        visit(base.features.fillModeNonSolid);
        visit(base.features.depthBiasClamp);
        visit(base.features.samplerAnisotropy);
        visit(base.features.textureCompressionBC);
        visit(base.features.vertexPipelineStoresAndAtomics);
        visit(base.features.shaderImageGatherExtended);
        visit(base.features.shaderClipDistance);
        visit(base.features.shaderCullDistance);
        visit(vulkan11.shaderDrawParameters);
        visit(vulkan12.samplerMirrorClampToEdge);
        visit(vulkan12.descriptorBindingPartiallyBound);
        visit(vulkan12.scalarBlockLayout);
        visit(vulkan12.uniformBufferStandardLayout);
        visit(vulkan12.timelineSemaphore);
        visit(vulkan13.robustImageAccess);
        visit(vulkan13.shaderDemoteToHelperInvocation);
        visit(vulkan13.synchronization2);
        visit(vulkan13.dynamicRendering);
        visit(vulkan14.maintenance5);
        visit(vulkan14.pipelineRobustness);
        visit(vulkan14.pushDescriptor);
        visit(robustness.robustBufferAccess2);
        visit(robustness.robustImageAccess2);
        visit(robustness.nullDescriptor);
    }
};
} // namespace

bool Device::CreateInstance(std::string* why)
{
    const PFN_vkGetInstanceProcAddr getProcedure = OpenLibrary();
    if (!getProcedure)
        return Fail(why, "it isn't installed");
    const auto enumerateVersion =
        reinterpret_cast<PFN_vkEnumerateInstanceVersion>(getProcedure(nullptr, "vkEnumerateInstanceVersion"));
    const auto enumerateExtensions = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
        getProcedure(nullptr, "vkEnumerateInstanceExtensionProperties"));
    const auto createInstance = reinterpret_cast<PFN_vkCreateInstance>(getProcedure(nullptr, "vkCreateInstance"));
    // An older one passes on what it doesn't know, so only the graphics driver has to be as new as kVersion.
    uint32_t version = 0;
    if (!enumerateVersion || !enumerateExtensions || !createInstance || enumerateVersion(&version) != VK_SUCCESS ||
        version < VK_API_VERSION_1_1)
        return Fail(why, "version 1.4 or later is needed");

    uint32_t count = 0;
    enumerateExtensions(nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> found(count);
    enumerateExtensions(nullptr, &count, found.data());
    std::vector<const char*> extensions = WindowExtensions();
    const bool hasMaintenance = Has(found, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME) &&
                                Has(found, VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
    if (hasMaintenance)
        extensions.insert(extensions.end(), {VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME,
                                             VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME});

    VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    application.pApplicationName = "denut";
    application.apiVersion = kVersion;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &application;
    info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    VkResult result = VK_ERROR_LAYER_NOT_PRESENT;
#ifdef _DEBUG
    const char* const layers[] = {"VK_LAYER_KHRONOS_validation"};
    info.enabledLayerCount = static_cast<uint32_t>(std::size(layers));
    info.ppEnabledLayerNames = layers;
    result = createInstance(&info, nullptr, &m_instance);
    info.enabledLayerCount = 0;
#endif
    if (result != VK_SUCCESS)
        result = createInstance(&info, nullptr, &m_instance);
    if (result != VK_SUCCESS)
        return Fail(why, "it couldn't be started");

    bool hasAll = true;
#define DENUT_VULKAN_LOAD(name)                                                                                        \
    name = reinterpret_cast<PFN_##name>(getProcedure(m_instance, #name));                                              \
    hasAll &= name != nullptr;
    DENUT_VULKAN_INSTANCE_FUNCTIONS(DENUT_VULKAN_LOAD)
#undef DENUT_VULKAN_LOAD
    if (hasMaintenance)
        m_getSurface = reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR>(
            getProcedure(m_instance, "vkGetPhysicalDeviceSurfaceCapabilities2KHR"));
    return hasAll || Fail(why, "some of its functions are missing");
}

bool Device::CanUse(VkPhysicalDevice card, std::string* why)
{
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(card, &properties);
    if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU)
        return Fail(why, "there's no graphics card for it");
    if (properties.apiVersion < kVersion)
        return Fail(why, "the graphics driver needs version 1.4 or later");

    uint32_t count = 0;
    vkEnumerateDeviceExtensionProperties(card, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> extensions(count);
    vkEnumerateDeviceExtensionProperties(card, nullptr, &count, extensions.data());
    const char* const robustness = Has(extensions, VK_KHR_ROBUSTNESS_2_EXTENSION_NAME) ? VK_KHR_ROBUSTNESS_2_EXTENSION_NAME
                                   : Has(extensions, VK_EXT_ROBUSTNESS_2_EXTENSION_NAME)
                                       ? VK_EXT_ROBUSTNESS_2_EXTENSION_NAME
                                       : nullptr;
    if (!robustness || !Has(extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME) ||
        properties.limits.minStorageBufferOffsetAlignment > kRawAlignment)
        return Fail(why, "the graphics card or its driver lacks what's needed");
    const bool hasMaintenance = m_getSurface && Has(extensions, VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);

    Features features;
    if (hasMaintenance)
        features.robustness.pNext = &features.swapChain;
    vkGetPhysicalDeviceFeatures2(card, &features.base);
    bool hasAll = true;
    features.ForEachNeeded([&](VkBool32 feature) { hasAll &= feature == VK_TRUE; });
    if (!hasAll)
        return Fail(why, "the graphics card or its driver lacks what's needed");

    vkGetPhysicalDeviceQueueFamilyProperties(card, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(card, &count, families.data());
    for (uint32_t i = 0; i < count; ++i)
    {
        VkBool32 canShow = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(card, i, m_surface, &canShow);
        if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !canShow)
            continue;
        m_card = card;
        m_family = i;
        m_limits = properties.limits;
        m_hasClock = families[i].timestampValidBits != 0;
        m_robustness = robustness;
        m_changesPresentModes = hasMaintenance && features.swapChain.swapchainMaintenance1;
        vkGetPhysicalDeviceMemoryProperties(card, &m_memory);
        return true;
    }
    return Fail(why, "the graphics card can't show pictures in the window");
}

bool Device::ChooseCard(std::string* why)
{
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(m_instance, &count, nullptr);
    std::vector<VkPhysicalDevice> cards(count);
    if (vkEnumeratePhysicalDevices(m_instance, &count, cards.data()) < VK_SUCCESS || !count)
        return Fail(why, "there's no graphics card for it");
    const auto isOwn = [](VkPhysicalDevice card)
    {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(card, &properties);
        return properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU; // rather than a part of the processor
    };
    std::stable_partition(cards.begin(), cards.end(), isOwn);
    for (const VkPhysicalDevice card : cards)
    {
        if (CanUse(card, why))
            return true;
    }
    return false;
}

bool Device::CreateDevice(std::string* why)
{
    std::vector<const char*> extensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME, m_robustness};
    Features features;
    features.ForEachNeeded([](VkBool32& feature) { feature = VK_TRUE; });
    if (m_changesPresentModes)
    {
        extensions.push_back(VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
        features.swapChain.swapchainMaintenance1 = VK_TRUE;
        features.robustness.pNext = &features.swapChain;
    }
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue.queueFamilyIndex = m_family;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    info.pNext = &features.base;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queue;
    info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    if (vkCreateDevice(m_card, &info, nullptr, &m_device) != VK_SUCCESS)
        return Fail(why, "the graphics card couldn't be started");

    bool hasAll = true;
#define DENUT_VULKAN_LOAD(name)                                                                                        \
    name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(m_device, #name));                                         \
    hasAll &= name != nullptr;
    DENUT_VULKAN_DEVICE_FUNCTIONS(DENUT_VULKAN_LOAD)
#undef DENUT_VULKAN_LOAD
    if (!hasAll)
        return Fail(why, "some of its functions are missing");
    vkGetDeviceQueue(m_device, m_family, 0, &m_queue);
    return true;
}

bool Device::Init(void* window, std::string* why)
{
    if (!CreateInstance(why))
        return false;
    m_surface = MakeSurface(m_instance, OpenLibrary(), window);
    if (!m_surface)
        return Fail(why, "it can't use the window");
    return ChooseCard(why) && CreateDevice(why);
}

Device::~Device()
{
    if (m_device && vkDestroyDevice)
        vkDestroyDevice(m_device, nullptr);
    if (m_surface)
        vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
    if (m_instance && vkDestroyInstance)
        vkDestroyInstance(m_instance, nullptr);
}

std::vector<VkPresentModeKHR> Device::PresentModesWith(VkPresentModeKHR mode) const
{
    if (!m_changesPresentModes)
        return {mode};
    VkSurfacePresentModeKHR wanted{VK_STRUCTURE_TYPE_SURFACE_PRESENT_MODE_KHR};
    wanted.presentMode = mode;
    VkPhysicalDeviceSurfaceInfo2KHR surface{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR};
    surface.pNext = &wanted;
    surface.surface = m_surface;
    VkSurfacePresentModeCompatibilityKHR found{VK_STRUCTURE_TYPE_SURFACE_PRESENT_MODE_COMPATIBILITY_KHR};
    VkSurfaceCapabilities2KHR capabilities{VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR};
    capabilities.pNext = &found;
    if (m_getSurface(m_card, &surface, &capabilities) != VK_SUCCESS || !found.presentModeCount)
        return {mode};
    std::vector<VkPresentModeKHR> modes(found.presentModeCount);
    found.pPresentModes = modes.data();
    if (m_getSurface(m_card, &surface, &capabilities) != VK_SUCCESS)
        return {mode};
    modes.resize(found.presentModeCount);
    return modes;
}

uint32_t Device::MemoryType(uint32_t types, VkMemoryPropertyFlags needed, VkMemoryPropertyFlags preferred) const
{
    for (const VkMemoryPropertyFlags wanted : {needed | preferred, needed})
    {
        for (uint32_t i = 0; i < m_memory.memoryTypeCount; ++i)
        {
            if ((types >> i & 1) && (m_memory.memoryTypes[i].propertyFlags & wanted) == wanted)
                return i;
        }
    }
    return UINT32_MAX;
}
} // namespace render::vulkan
