#include "assets/mods.h"

#include <algorithm>
#include <system_error>
#include <utility>

namespace assets
{
namespace
{
std::string LowerCase(std::string_view text)
{
    std::string out(text);
    for (char& letter : out)
    {
        if (letter >= 'A' && letter <= 'Z')
            letter = static_cast<char>(letter - 'A' + 'a');
    }
    return out;
}

// All of an asset's files have the same.
std::string AssetPlace(std::string_view file)
{
    const size_t name = file.rfind('/') + 1; // npos + 1 is 0
    return LowerCase(file.substr(0, file.find('.', name)));
}

// UTF-8 whatever the system's own encoding is; path::string can throw for names that it doesn't have.
std::string TextOf(const std::filesystem::path& path)
{
    const std::u8string text = path.generic_u8string();
    return {text.begin(), text.end()};
}
} // namespace

void ModTable::Load(const std::filesystem::path& folder, const std::vector<std::string>& off)
{
    mods.clear();
    files.clear();
    assets.clear();

    std::error_code error;
    const std::filesystem::directory_iterator end;
    for (std::filesystem::directory_iterator it(folder, error); !error && it != end; it.increment(error))
    {
        std::error_code ignored;
        if (!it->is_directory(ignored))
            continue;
        std::string name = TextOf(it->path().filename());
        if (name.starts_with('.')) // an editor's
            continue;
        const bool isOn = std::find(off.begin(), off.end(), name) == off.end();
        mods.push_back({std::move(name), it->path(), isOn});
    }
    std::sort(mods.begin(), mods.end(), [](const Mod& a, const Mod& b) { return a.name < b.name; });
    for (Mod& mod : mods)
        AddFiles(mod);
}

void ModTable::AddFiles(Mod& mod)
{
    std::error_code error;
    mod.hasScripts = std::filesystem::is_regular_file(mod.folder / kScriptsFolder / kMainScript, error);
    error.clear();
    const std::filesystem::recursive_directory_iterator last;
    for (std::filesystem::recursive_directory_iterator it(mod.folder, error); !error && it != last;
         it.increment(error))
    {
        std::error_code ignored;
        const std::string file = LowerCase(TextOf(it->path().lexically_relative(mod.folder)));
        if (it->is_directory(ignored))
        {
            if (file == kScriptsFolder)
                it.disable_recursion_pending();
            continue;
        }
        // All of content's are in a folder, so one that isn't is a note or a picture for the scripts.
        if (file.find('/') == std::string::npos)
            continue;
        mod.changesFiles = true;
        if (mod.isOn && files.try_emplace(file, it->path()).second)
            assets.insert(AssetPlace(file));
    }
}

const std::filesystem::path* ModTable::Find(std::string_view file) const
{
    if (files.empty())
        return nullptr;
    const auto it = files.find(LowerCase(file));
    return it == files.end() ? nullptr : &it->second;
}

bool ModTable::Changes(std::string_view file) const
{
    return !assets.empty() && assets.contains(AssetPlace(file));
}
} // namespace assets
