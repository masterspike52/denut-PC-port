#include "render/panels.h"

#include <mutex>
#include <utility>

namespace render
{
namespace
{
std::mutex s_mutex;
std::shared_ptr<const Panel> s_panels[static_cast<size_t>(PanelPlace::Count)];
} // namespace

void SetPanel(PanelPlace place, std::shared_ptr<const Panel> panel)
{
    const std::lock_guard lock(s_mutex);
    std::swap(s_panels[static_cast<size_t>(place)], panel);
}

std::shared_ptr<const Panel> ShownPanel(PanelPlace place)
{
    const std::lock_guard lock(s_mutex);
    return s_panels[static_cast<size_t>(place)];
}
} // namespace render
