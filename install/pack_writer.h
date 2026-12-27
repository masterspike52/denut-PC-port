#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "install/monitor.h"

namespace install
{
// Builds every asset of a content folder into its pack (assets/pack.h). What an older pack has of assets that are still
// the same is copied, but for the types to redo, and nothing is written when all are.
bool WritePack(const std::filesystem::path& content, const std::vector<std::string>& redo, unsigned jobs,
               Monitor& monitor, std::string* why);
} // namespace install
