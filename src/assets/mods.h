#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// The mods folder next to content: a folder for each mod, with files named and placed as in content, which are then used
// in the place of the game's. Of two mods with the same file, the one whose name comes first has it.
namespace assets
{
constexpr std::string_view kModsFolder = "mods";
constexpr std::string_view kScriptsFolder = "scripts"; // in a mod's own, for the Lua scripts in src/scripting
constexpr std::string_view kMainScript = "main.lua";   // in there

struct Mod
{
    std::string name; // its folder's
    std::filesystem::path folder;
    bool isOn;
    bool hasScripts = false;
    bool changesFiles = false; // which needs a restart to turn it on or off
};

class ModTable
{
public:
    // Off are the names of the mods that the player doesn't want.
    void Load(const std::filesystem::path& folder, const std::vector<std::string>& off);

    // Where a mod has this file of content's, or null.
    const std::filesystem::path* Find(std::string_view file) const;
    // Whether a mod has any of an asset's files, given one of them. What the packs have of it is then out of date.
    bool Changes(std::string_view file) const;
    const std::vector<Mod>& All() const { return mods; }

private:
    void AddFiles(Mod& mod);

    std::vector<Mod> mods; // sorted by name
    std::unordered_map<std::string, std::filesystem::path> files; // by their place in content, in lower case
    std::unordered_set<std::string> assets;                       // those places up to the first point of the name
};
} // namespace assets
