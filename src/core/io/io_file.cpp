#include "core/io/io_file.h"

#include <cstring>

#include "core/string_util.h"

// 0x82A03B60
uint32_t AsyncIo_HashFileName(const char* name)
{
    uint32_t hash = 0;
    for (; *name; ++name)
    {
        hash = 16 * hash + static_cast<int32_t>(static_cast<signed char>(*name));
        const uint32_t high = hash & 0xF0000000;
        if (high)
            hash ^= (high >> 24) | high;
    }
    return hash;
}

// 0x826CF030
IoFile::IoFile(const IoFileDesc& desc)
    : deviceIndex(desc.deviceIndex), bufferOwner(desc.bufferOwner), baseOffset(desc.baseOffset),
      sortKey(desc.sortKey), revision(desc.revision)
{
    if (desc.path)
        String_CopyTruncated(path, sizeof(path), desc.path);
    else
        path[0] = '\0';

    if (desc.path2)
        String_CopyTruncated(path2, sizeof(path2), desc.path2);
    else
        path2[0] = '\0';
}

// 0x826CF180
int32_t IoFile::Compare(const IoFile* other) const
{
    if (other->sortKey > sortKey)
        return -1;
    return sortKey != other->sortKey;
}

// 0x824E3AD0
void IoFile::OnOpenQueued(IoFile*)
{
}

// 0x826CF130
bool IoFile::Matches(const IoFileDesc& desc) const
{
    return deviceIndex == desc.deviceIndex && std::strcmp(path, desc.path) == 0;
}

// 0x826CF1A8
uint32_t IoFile::Hash() const
{
    return AsyncIo_HashFileName(path);
}

// 0x826CF580
IoFile* IoFileFactory::Create(const IoFileDesc& desc, uintptr_t)
{
    return new IoFile(desc);
}

// 0x82297AD0
void IoFileFactory::Destroy(IoFile* file)
{
    delete file;
}
