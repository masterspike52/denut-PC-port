#pragma once

#include <memory>

#include "render/backend.h"

namespace render
{
// Notes down the calls made to it and plays them to the given one in order, on a thread of its own.
// Only calls that need an answer wait for those before them; at most one frame that was presented waits to be played.
std::unique_ptr<Backend> MakeThreadedBackend(std::unique_ptr<Backend> backend);
} // namespace render
