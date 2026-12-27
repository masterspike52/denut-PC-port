#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Whole files and folders of the PC, for what must survive a crash or a power cut in the middle of a write.
namespace platform
{
bool ReadWholeFile(const std::string& path, std::vector<uint8_t>* out);
// Written beside its place, flushed to the disk and then moved over the old file.
bool WriteWholeFile(const std::string& path, const void* data, size_t size);
bool PathExists(const std::string& path);
bool MakeFolder(const std::string& path);         // and the ones above it; true when it's there already
bool DeleteTree(const std::string& path);         // true when nothing's left there
bool FlushFolder(const std::string& path);        // every file in it, to the disk
bool MovePath(const std::string& from, const std::string& to); // a file or folder, where nothing is yet
std::vector<std::string> Subfolders(const std::string& path);  // their names, sorted
void DiskSpace(const std::string& path, uint64_t* total, uint64_t* available);

// Has one thread do it after what it was given before, as a hard disk can take half a second to flush a file.
void DoOnDiskThread(std::function<void()> work);
void FinishDiskWork(); // returns once all of it is done
} // namespace platform
