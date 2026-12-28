#pragma once

#include <string>

// The PC's own paths, which each system writes its own way.
namespace platform
{
std::string GameFolder(); // that content and user are in: the exe's
// A path with the Xbox's backslashes, and its letters in either case, as this system finds it.
std::string NativePath(std::string path);
} // namespace platform
