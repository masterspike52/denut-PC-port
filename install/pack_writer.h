#pragma once

#include <filesystem>
#include <string>

#include "install/install.h"
#include "install/monitor.h"

namespace install
{
// Builds every asset of the content folder into its packs (assets/pack.h). What older packs have of assets that are still
// the same is copied, unless it's to be redone and its files are there, and only the index is written when all are.
bool WritePacks(const Options& options, Monitor& monitor, std::string* why);
bool RemovePacks(const std::filesystem::path& content, std::string* why);
} // namespace install
