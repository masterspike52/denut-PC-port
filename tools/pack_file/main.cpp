#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include "core/packed_bytes.h"

// Packs a file for the exe to have as a resource, while the game is built:
//   denut_pack_file <the file> <what to write>
int main(int argc, char** argv)
{
    if (argc != 3)
        return 1;
    const std::filesystem::path from = argv[1];
    std::vector<uint8_t> bytes(static_cast<size_t>(std::filesystem::file_size(from)));
    std::ifstream in(from, std::ios::binary);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
    {
        std::fprintf(stderr, "%s can't be read.\n", argv[1]);
        return 1;
    }
    const std::vector<uint8_t> packed = PackedBlocks::Pack(bytes);
    std::vector<uint8_t> unpacked(bytes.size());
    if (!PackedBlocks(packed).Unpack(unpacked) || unpacked != bytes)
    {
        std::fprintf(stderr, "%s doesn't come out of its packed bytes again.\n", argv[1]);
        return 1;
    }
    std::ofstream out(argv[2], std::ios::binary);
    out.write(reinterpret_cast<const char*>(packed.data()), static_cast<std::streamsize>(packed.size()));
    out.close();
    if (!out)
    {
        std::fprintf(stderr, "%s can't be written.\n", argv[2]);
        return 1;
    }
    return 0;
}
