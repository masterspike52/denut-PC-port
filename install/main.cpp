#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "install/converter.h"
#include "install/gui/window.h"
#include "install/install.h"

namespace
{
constexpr char kUsage[] =
    "denut_install [options]\n"
    "Turns the game's files into the content folder denut loads. A second run converts only what has changed.\n"
    "Without any options it opens a window that does it all.\n"
    "\n"
    "  --disc <file>          extract this image of the game's disc into the game folder first\n"
    "  --title-update <file>  extract this title update 3 package into the update folder first\n"
    "  --add-dlc <file>       put this downloaded content package into the dlc folder first\n"
    "  --game <folder>        the game's files (default: assets)\n"
    "  --update <folder>      the title update's files (default: update)\n"
    "  --dlc <folder>         the game's downloaded content packages, if any (default: dlc)\n"
    "  --out <folder>         where the converted files go (default: content)\n"
    "  --only <types>         convert only these asset types, comma separated\n"
    "  --redo <types>         convert these asset types again, comma separated\n"
    "  --jobs <count>         threads (default: one per core, at most 4)\n"
    "  --only-pack            convert nothing, only pack what's in the content folder already\n"
    "  --repack               the same, but pack everything again, also what the packs have already\n"
    "  --keep-in-memory      have denut load all packs into memory, not only those it needs (about 1.1 GB)\n"
    "  --no-pack              leave the converted files unpacked, which makes denut load slower\n";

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
#ifdef _WIN32
    ::SetPriorityClass(::GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
#else
    [[maybe_unused]] const int share = ::nice(5);
#endif
    if (argc < 2)
        return install::RunWindow();

    install::Options options;
    options.jobs = install::DefaultJobs();
    for (int i = 1; i < argc; ++i)
    {
        const std::string_view name = argv[i];
        const char* const value = i + 1 < argc ? argv[i + 1] : nullptr;
        if (name == "--help")
        {
            std::fputs(kUsage, stdout);
            return 0;
        }
        if (name == "--only-pack")
        {
            options.onlyPack = true;
            continue;
        }
        if (name == "--repack")
        {
            options.onlyPack = true;
            options.packsAnew = true;
            continue;
        }
        if (name == "--keep-in-memory")
        {
            options.keepsAll = true;
            continue;
        }
        if (name == "--no-pack")
        {
            options.pack = false;
            continue;
        }
        bool ok = value != nullptr;
        if (ok && name == "--disc")
            options.disc = value;
        else if (ok && name == "--title-update")
            options.titleUpdate = value;
        else if (ok && name == "--add-dlc")
            options.packages.emplace_back(value);
        else if (ok && name == "--game")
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
    return install::Install(options);
}
