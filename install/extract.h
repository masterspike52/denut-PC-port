#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "install/disc_image.h"
#include "install/live_package.h"
#include "install/monitor.h"

namespace install
{
// Each opens a file only if it's the one it's named after, and says in why what's wrong with it otherwise.
bool OpenGameDisc(const std::filesystem::path& path, DiscImage* disc, std::string* why);
bool OpenTitleUpdate(const std::filesystem::path& path, LivePackage* package, std::string* why);
bool OpenDlc(const std::filesystem::path& path, LivePackage* package, std::string* why);

// Whether a folder has all of the disc or the title update.
bool HasDisc(const std::filesystem::path& folder);
bool HasTitleUpdate(const std::filesystem::path& folder);

// Files that are there already stay as they are, as the converted ones are known by their times. False with an empty
// why when it was stopped.
bool ExtractDisc(const std::filesystem::path& image, const std::filesystem::path& folder, uint64_t roomToLeave,
                 Monitor& monitor, std::string* why);
bool ExtractTitleUpdate(const std::filesystem::path& package, const std::filesystem::path& folder, Monitor& monitor,
                        std::string* why);
// Kept as it is: the converter reads what's inside.
bool AddDlc(const std::filesystem::path& package, const std::filesystem::path& folder, Monitor& monitor,
            std::string* why);
} // namespace install
