#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>

#include "assets/wave_bank_layout.h"

namespace assets
{
class WaveBankFile
{
public:
    WaveBankFile() = default;
    ~WaveBankFile() { CancelReads(); }
    WaveBankFile(const WaveBankFile&) = delete;
    WaveBankFile& operator=(const WaveBankFile&) = delete;

    bool Open(uint32_t id); // from the pack or the bank's own files, but reads none of the waves
    uint32_t Size() const { return layout.size; }
    bool IsStreamed() const { return layout.isStreamed; }
    bool Read(uint32_t offset, uint32_t count, uint8_t* out); // only on the wave banks' thread

    // Reads on the wave banks' thread, which then calls done; the range must be inside the file.
    using ReadDone = std::function<void(bool succeeded)>;
    void ReadAsync(uint32_t offset, uint32_t count, uint8_t* out, ReadDone done);
    void CancelReads(); // calls done with false for what's left, once nothing is being read

private:
    bool OpenPacked(uint32_t id);

    std::filesystem::path folder;
    WaveBankLayout layout;
    std::ifstream pack; // that has what comes after the head, if one does
    size_t packFile = 0;
    uint64_t restAt = 0; // in that pack, or 0 when it's in the waves' own files
};
} // namespace assets
