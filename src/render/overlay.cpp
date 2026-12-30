#include "render/overlay.h"

#include <atomic>

namespace render
{
namespace
{
std::atomic<Overlay> s_overlay{nullptr};
} // namespace

void SetOverlay(Overlay overlay)
{
    s_overlay = overlay;
}

void DrawOverlay(const OverlayTarget& target)
{
    if (const Overlay overlay = s_overlay)
        overlay(target);
}
} // namespace render
