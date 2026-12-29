#include "game/ray_tracing.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "game/graphics_quality.h"
#include "game/render_frame.h"
#include "game/worlds.h"
#include "render/renderer.h"

namespace
{
// The overhaul leaves nothing of the game's own.
uint32_t WantedEffects()
{
    const uint32_t wanted = g_graphicsQuality.rayEffects.load(std::memory_order_relaxed);
    return wanted & render::kRaysForOverhaul ? wanted | render::kOverhauledEffects : wanted;
}

uint32_t EffectsOf(render::RayView view)
{
    switch (view)
    {
    case render::RayView::Lighting: // of those that are switched on, or all when none is
    {
        const uint32_t wanted = WantedEffects() & render::kOverhauledLights;
        return wanted ? wanted : render::kOverhauledLights & ~render::kRaysForOverhaul;
    }
    case render::RayView::Sun:
        return render::kRaysForSun;
    case render::RayView::Lights:
        return render::kRaysForLights;
    case render::RayView::Bounce:
        return render::kRaysForBounce;
    case render::RayView::Glow:
        return render::kRaysForGlow;
    case render::RayView::Reflections:
        return render::kRaysForReflections;
    case render::RayView::Water:
        return render::kRaysForWater;
    case render::RayView::Glass:
        return render::kRaysForGlass;
    default:
        return render::kRaysForCorners; // the quickest that finds the surfaces too
    }
}
} // namespace

uint32_t RayTracing_Effects()
{
    if (g_graphicsQuality.rayQuality.load(std::memory_order_relaxed) == render::RayQuality::Off || !render::TracesRays())
        return 0;
    const render::RayView view = g_graphicsQuality.rayView.load(std::memory_order_relaxed);
    return view == render::RayView::Off ? WantedEffects() : EffectsOf(view);
}

bool RayTracing_IsOn(const RendererFrameBuffer* buffer, uint32_t effects)
{
    return buffer->cameraCount == 1 && (RayTracing_Effects() & effects);
}

bool RayTracing_Reaches(const RendererDrawItems* items, int32_t viewport, const Vec4& eye, const Vec4& centre,
                        float radius)
{
    constexpr float kNear = 60.0f; // metres
    constexpr float kLeastSize = 0.03f; // of the radius over the distance
    constexpr int32_t kSpare = 1024; // entries that are left for what's seen
    const WorldDrawList* const list = items->drawList;
    const auto most = static_cast<int32_t>(std::size(list->entries)) - kSpare;
    if (!items->hasRays || list->entryCount >= most || list->matrixCount >= most ||
        items->itemCounts[viewport] >= static_cast<int32_t>(items->capacity) - kSpare)
        return false;
    const float distance = std::sqrt((centre.x - eye.x) * (centre.x - eye.x) + (centre.y - eye.y) * (centre.y - eye.y) +
                                     (centre.z - eye.z) * (centre.z - eye.z));
    return distance - radius < kNear || radius > kLeastSize * distance;
}

void RayTracing_MarkItems(RendererDrawItems* items, const RendererFrameBuffer* buffer, int32_t viewport)
{
    constexpr uint32_t kHidden = 0x400;
    constexpr uint32_t kNotInView = 0x100000;
    for (int32_t i = 0; i < items->itemCounts[viewport]; ++i)
    {
        RendererDrawItem& item = items->items[viewport][i];
        const WorldDrawEntry* const entry = item.entry;
        item.isForRays = items->hasRays && !(entry->flags[viewport] & (kHidden | kNotInView)) &&
                         (item.isInView || RayTracing_Reaches(items, viewport, buffer->views[viewport].eye,
                                                              entry->center, entry->radius));
    }
}
