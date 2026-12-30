#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The files RexLiveless keeps for the game: the replays that go with scores, a player's own and the title's.
namespace online
{
constexpr uint32_t kReplayFiles = 1; // the owner's, under their board's id; in the Xbox's byte order there
constexpr uint32_t kTitleFiles = 2;  // nobody's own

// What a file is known by. Info is the text of where it is, such as a board's id; both it and the name may be empty.
std::string FilePath(uint32_t kind, uint64_t owner, std::string_view info, std::string_view name);

struct File
{
    std::string bytes;
    uint64_t owner = 0;
    int64_t created = 0; // seconds since 1970
};
struct ListedFile
{
    std::string path;
    uint32_t size = 0;
};
struct FileList
{
    uint32_t total = 0;
    std::vector<ListedFile> files;
};

// These call back on another thread.
void Upload(std::string path, std::string bytes, std::function<void(const std::string& problem)> done);
void Download(std::string path, std::function<void(const std::optional<File>& file)> done);
// The path's name may have wildcards.
void ListFiles(std::string path, uint32_t first, uint32_t most,
               std::function<void(const std::optional<FileList>& list)> done);
} // namespace online
