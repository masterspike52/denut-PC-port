#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include <Metal/Metal.hpp>
#include <QuartzCore/QuartzCore.hpp>

// What Metal needs of the Mac itself.
namespace render::metal
{
CA::MetalLayer* MakeLayer(void* window); // the window's, which it keeps, or null
bool IsCovered(void* window);            // so nothing of it can be seen, and asking for its next image would wait
NS::SharedPtr<MTL::Library> LoadLibrary(MTL::Device* device, std::span<const uint8_t> file); // or null
void SetBias(MTL::SamplerDescriptor* sampler, float bias); // does nothing on the Macs that have none
} // namespace render::metal
