#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>

// Models and textures needn't stay in memory once the graphics card has them: their pages are given up, and are read
// from the pack again should anything want them after all. Any thread can call these.
namespace assets
{
// Makes all of a block's bytes as they are in the parts that are given up; false when it can't.
using AssetRestorer = std::function<bool(std::span<uint8_t> out)>;

void AssetData_Add(void* block, size_t size, AssetRestorer restore);
void AssetData_Remove(const void* block); // before it's freed

// Gives up a part of an added block. False when that has to stay as it is, which it always does in other memory.
bool AssetData_GiveUp(const void* data, size_t size);
// Has all of a block there for good, for those that hold on to a pointer or write to it.
void AssetData_Keep(const void* data);

// Has the part of a block that data is the start of there while it exists. Without restores it may not be.
class AssetDataUse
{
public:
    explicit AssetDataUse(const void* data, bool restores = true);
    AssetDataUse(const AssetDataUse&) = delete;
    AssetDataUse& operator=(const AssetDataUse&) = delete;
    ~AssetDataUse();

    bool IsThere() const { return m_isThere; }

private:
    uintptr_t m_block = 0; // 0 for other memory
    bool m_isThere = true;
};

struct AssetCopy
{
    uintptr_t block = 0;
    std::span<const uint8_t> bytes; // empty when it couldn't be made

    // Where the copy has what's at such a place in the block, or null.
    const uint8_t* Find(const void* data, size_t size) const
    {
        const uintptr_t at = reinterpret_cast<uintptr_t>(data) - block;
        return at <= bytes.size() && size <= bytes.size() - at ? bytes.data() + at : nullptr;
    }
};
// Calls use on another thread with a copy of the block, which goes afterwards.
void AssetData_Copy(const void* data, std::function<void(const AssetCopy& copy)> use);
} // namespace assets
