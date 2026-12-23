#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace install
{
// A file of the game. The Xbox's file calls unpacked 0FF512ED files as they were read (XFileCache, 0x826F6378);
// here one is unpacked whole when it's opened.
class GameFile
{
public:
    bool Open(const std::filesystem::path& path, std::string* why);
    bool Open(std::vector<uint8_t> bytes, std::string* why); // one that was inside another file
    uint64_t Size() const { return size; }
    bool Read(uint64_t at, uint64_t count, std::vector<uint8_t>* out);

private:
    bool Unpack(const std::vector<uint8_t>& packed, std::string* why);

    std::ifstream stream;
    std::vector<uint8_t> unpacked;
    uint64_t size = 0;
    bool inMemory = false;
};
} // namespace install
