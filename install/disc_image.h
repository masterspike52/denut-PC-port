#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace install
{
// An image of an Xbox 360 game disc. The game's part of the disc has a volume descriptor in its 33rd sector, and each
// folder is a binary tree of its entries.
class DiscImage
{
public:
    struct File
    {
        std::string name; // with its folders, split by '/'
        uint64_t at = 0;  // in the image
        uint32_t size = 0;
    };

    bool Open(const std::filesystem::path& path, std::string* why);
    const std::vector<File>& Files() const { return files; } // in the order they're on the disc
    uint32_t TitleId();                                      // 0 without a default.xex that can be read
    bool Read(uint64_t at, size_t count, uint8_t* out);

private:
    bool FindFiles(uint32_t sector, uint32_t size, const std::string& folder, uint32_t depth);

    std::ifstream stream;
    uint64_t imageBytes = 0;
    uint64_t start = 0; // of the game's part
    std::vector<File> files;
};
} // namespace install
