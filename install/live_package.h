#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace install
{
// A downloaded content package as the Xbox keeps it on its disk: a "LIVE" or "PIRS" header, then 4 KB blocks with
// tables of their hashes among them, and the list of files in the first ones.
class LivePackage
{
public:
    struct File
    {
        std::string name;
        uint32_t block = 0; // its first
        uint32_t size = 0;
        bool contiguous = false;
    };

    bool Open(const std::filesystem::path& path, std::string* why);
    uint32_t TitleId() const { return titleId; }
    uint32_t ContentType() const { return contentType; }
    const std::string& DisplayName() const { return displayName; } // UTF-8
    const std::vector<uint8_t>& Thumbnail() const { return thumbnail; }

    const std::vector<File>& Files() const { return files; } // those at the top; folders aren't looked into
    const File* Find(std::string_view name) const;
    bool Read(const File& file, std::vector<uint8_t>* out); // on any thread

private:
    bool ReadAt(uint64_t at, uint64_t count, uint8_t* out);
    uint64_t BlockAt(uint32_t block) const;
    bool NextBlock(uint32_t block, uint32_t* next);

    std::mutex lock; // of the stream
    std::ifstream stream;
    uint64_t firstBlock = 0; // where the blocks start
    uint32_t blockCount = 0;
    uint32_t titleId = 0;
    uint32_t contentType = 0;
    std::string displayName;
    std::vector<uint8_t> thumbnail;
    std::vector<File> files;
};

// A picture from the game's configuration (spa.bin, an XDBF file), by its id; empty when it isn't there.
std::vector<uint8_t> ConfigurationImage(const std::vector<uint8_t>& configuration, uint64_t id);
} // namespace install
