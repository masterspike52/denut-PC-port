#pragma once

#include <atomic>
#include <cstdint>

// What the graphics options choose about how draws are done. Any thread can set these, and the next draws have them.
namespace render
{
enum class ShadowSoftness : uint32_t // model_lighting.hlsli knows these
{
    Game,
    Soft,
    Softer,
    Softest,
};

inline std::atomic<uint32_t> g_leastAnisotropy{0}; // of the smooth textures with smaller levels, or 0 for each its own
inline std::atomic<bool> g_smoothsCutOuts{false};  // the alpha test leaves out samples, where a target has some
inline std::atomic<ShadowSoftness> g_shadowSoftness{ShadowSoftness::Game};
} // namespace render
