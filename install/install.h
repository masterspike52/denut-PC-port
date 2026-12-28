#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "install/monitor.h"

namespace install
{
struct Options
{
    std::filesystem::path disc;              // the image to extract, unless empty
    std::filesystem::path titleUpdate;       // the package to extract, unless empty
    std::vector<std::filesystem::path> packages; // of downloaded content to add

    std::filesystem::path game = "assets";   // what the game sees as GAME:
    std::filesystem::path update = "update"; // and as UPDATE:
    std::filesystem::path dlc = "dlc";       // downloaded packages, as they come off the Xbox's disk
    std::filesystem::path out = "content";
    std::vector<std::string> only; // asset types to convert, all when empty
    std::vector<std::string> redo; // asset types to convert again
    unsigned jobs = 1;
    bool onlyPack = false; // extracts and converts nothing
    bool pack = true;      // false leaves no packs, so the game loads the converted files themselves
    bool packsAnew = false; // also what the packs have already, for files that were changed by hand
    bool keepsAll = false; // the game then reads all packs into memory, not only those it needs
};

unsigned DefaultJobs();

// These return false when they can't be finished, and why is empty if that's because they were stopped. Assets that
// can't be converted are only reported.
bool Extract(const Options& options, Monitor& monitor, std::string* why); // into the game, update and dlc folders
bool Convert(const Options& options, Monitor& monitor, std::string* why); // what's new or has changed
bool Pack(const Options& options, Monitor& monitor, std::string* why);

bool IsConverted(const std::filesystem::path& content); // all of it once, so that it can be packed
bool HasPacks(const std::filesystem::path& content);

// All of it. The process's exit code.
int Install(const Options& options);
} // namespace install
