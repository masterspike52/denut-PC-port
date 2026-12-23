#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>

#include <windows.h>

#include "install/converter.h"
#include "install/install.h"

namespace
{
constexpr unsigned kMaxDefaultJobs = 4;

constexpr char kUsage[] =
    "denut_install [options]\n"
    "Converts the game's files into the content folder denut loads. A second run converts only what has changed.\n"
    "\n"
    "  --game <folder>    the game's files (default: assets)\n"
    "  --update <folder>  the title update's files (default: update)\n"
    "  --dlc <folder>     the game's downloaded content packages, if any (default: dlc)\n"
    "  --out <folder>     where the converted files go (default: content)\n"
    "  --only <types>     convert only these asset types, comma separated\n"
    "  --redo <types>     convert these asset types again, comma separated\n"
    "  --jobs <count>     threads (default: one per core, at most 4)\n";

bool ParseTypes(std::string_view list, std::vector<std::string>* out)
{
    while (!list.empty())
    {
        const size_t end = std::min(list.find(','), list.size());
        const std::string_view type = list.substr(0, end);
        if (!install::FindConverter(type))
        {
            std::fprintf(stderr, "nothing converts \"%.*s\"\n", static_cast<int>(type.size()), type.data());
            return false;
        }
        out->emplace_back(type);
        list.remove_prefix(std::min(end + 1, list.size()));
    }
    return true;
}
} // namespace

int main(int argc, char** argv)
{
    install::Options options;
    options.jobs = std::clamp(std::thread::hardware_concurrency(), 1u, kMaxDefaultJobs);
    for (int i = 1; i < argc; ++i)
    {
        const std::string_view name = argv[i];
        const char* const value = i + 1 < argc ? argv[i + 1] : nullptr;
        if (name == "--help")
        {
            std::fputs(kUsage, stdout);
            return 0;
        }
        bool ok = value != nullptr;
        if (ok && name == "--game")
            options.game = value;
        else if (ok && name == "--update")
            options.update = value;
        else if (ok && name == "--dlc")
            options.dlc = value;
        else if (ok && name == "--out")
            options.out = value;
        else if (ok && name == "--only")
            ok = ParseTypes(value, &options.only);
        else if (ok && name == "--redo")
            ok = ParseTypes(value, &options.redo);
        else if (ok && name == "--jobs")
            options.jobs = static_cast<unsigned>(std::max(1, std::atoi(value)));
        else
            ok = false;
        if (!ok)
        {
            std::fputs(kUsage, stderr);
            return 1;
        }
        ++i;
    }

    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    return install::Install(options);
}
