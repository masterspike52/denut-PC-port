#define NS_PRIVATE_IMPLEMENTATION
#define MTL_PRIVATE_IMPLEMENTATION
#define CA_PRIVATE_IMPLEMENTATION
#include "render/window_metal.h"

#include <CoreGraphics/CGColorSpace.h>
#include <SDL3/SDL_metal.h>
#include <SDL3/SDL_video.h>
#include <dispatch/data.h>
#include <objc/runtime.h>

#include "platform/main_thread_sdl.h"

namespace render::metal
{
CA::MetalLayer* MakeLayer(void* window)
{
    CA::MetalLayer* layer = nullptr;
    platform::sdl::OnMainThread(
        [&]
        {
            if (const SDL_MetalView view = SDL_Metal_CreateView(static_cast<SDL_Window*>(window)))
                layer = static_cast<CA::MetalLayer*>(SDL_Metal_GetLayer(view));
            if (!layer)
                return;
            // Without its colours said to be a normal display's, those of one with more would be too strong.
            const CGColorSpaceRef colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            layer->setColorspace(colors);
            CGColorSpaceRelease(colors);
        });
    return layer;
}

bool IsCovered(void* window)
{
    const SDL_WindowFlags flags = SDL_GetWindowFlags(static_cast<SDL_Window*>(window));
    return !(flags & SDL_WINDOW_HIDDEN) && (flags & (SDL_WINDOW_OCCLUDED | SDL_WINDOW_MINIMIZED)) != 0;
}

NS::SharedPtr<MTL::Library> LoadLibrary(MTL::Device* device, std::span<const uint8_t> file)
{
    const dispatch_data_t data =
        dispatch_data_create(file.data(), file.size(), nullptr, DISPATCH_DATA_DESTRUCTOR_DEFAULT); // which copies it
    NS::Error* error = nullptr;
    NS::SharedPtr<MTL::Library> library = NS::TransferPtr(device->newLibrary(data, &error));
    dispatch_release(data);
    return library;
}

void SetBias(MTL::SamplerDescriptor* sampler, float bias)
{
    static const bool hasBias =
        class_respondsToSelector(object_getClass(reinterpret_cast<id>(sampler)), sel_registerName("setLodBias:"));
    if (hasBias)
        sampler->setLodBias(bias);
}
} // namespace render::metal
