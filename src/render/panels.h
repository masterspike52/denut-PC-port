#pragma once

#include <cstdint>
#include <memory>
#include <vector>

// Pictures over the game's own, for what other systems show in windows. They may be set by any thread.
namespace render
{
enum class PanelPlace : uint32_t // later ones are on top
{
    Dialog,
    Toast,
    Count,
};

struct Panel
{
    int32_t left = 0; // in the window's pixels
    int32_t top = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint32_t> pixels; // blue in the lowest byte, and the colours already multiplied by the alpha
};

void SetPanel(PanelPlace place, std::shared_ptr<const Panel> panel); // null takes it away
std::shared_ptr<const Panel> ShownPanel(PanelPlace place);
} // namespace render
