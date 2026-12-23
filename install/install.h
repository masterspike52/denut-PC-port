#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace install
{
struct Options
{
    std::filesystem::path game = "assets";   // what the game sees as GAME:
    std::filesystem::path update = "update"; // and as UPDATE:
    std::filesystem::path dlc = "dlc";       // downloaded packages, as they come off the Xbox's disk
    std::filesystem::path out = "content";
    std::vector<std::string> only; // asset types to convert, all when empty
    std::vector<std::string> redo; // asset types to convert again
    unsigned jobs = 1;
};

// Converts what isn't installed yet, or whose game file or converter has changed. The process's exit code.
int Install(const Options& options);
} // namespace install
