#include "install/packfile.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <format>

#include "install/big_endian.h"

namespace install
{
namespace
{
constexpr uint32_t kMagic0 = 0x57E0E057;
constexpr uint32_t kMagic1 = 0x10C0C010;
constexpr uint32_t kFileVersion = 5;
constexpr uint32_t kXboxLayout = 0x04000001; // 4-byte pointers, big-endian, no padding reuse, empty bases taken in
constexpr std::string_view kHavokVersion = "Havok-5.5.0-r1";

// The header, then a 0x30-byte entry for each section.
constexpr uint32_t kHeaderBytes = 0x40;
constexpr uint32_t kSectionBytes = 0x30;
constexpr uint32_t kPointerBytes = 4;
constexpr uint32_t kNoEntry = 0xFFFFFFFF; // pads the tables
constexpr uint32_t kLocalFixupBytes = 8;
constexpr uint32_t kGlobalFixupBytes = 12;
} // namespace

void Packfile::Fail(std::string_view why)
{
    if (problem.empty())
        problem = why;
}

uint32_t Packfile::Peek(uint32_t at) const
{
    return at <= bytes.size() && bytes.size() - at >= 4 ? BigU32(&bytes[at]) : 0;
}

std::optional<std::string> Packfile::TextAt(uint32_t at) const
{
    if (at >= bytes.size())
        return std::nullopt;
    const auto* const start = reinterpret_cast<const char*>(&bytes[at]);
    const void* const end = std::memchr(start, 0, bytes.size() - at);
    if (!end)
        return std::nullopt;
    return std::string(start, static_cast<const char*>(end));
}

uint32_t Packfile::SectionStart(uint32_t section) const
{
    return Peek(kHeaderBytes + section * kSectionBytes + 0x14);
}

// Its pointers into itself, those into other sections, then the class names of its objects.
bool Packfile::ParseSection(uint32_t section)
{
    const uint32_t header = kHeaderBytes + section * kSectionBytes;
    const uint32_t sections = Peek(0x14);
    const uint32_t start = SectionStart(section);
    const uint64_t local = uint64_t{start} + Peek(header + 0x18);
    const uint64_t global = uint64_t{start} + Peek(header + 0x1C);
    const uint64_t classes = uint64_t{start} + Peek(header + 0x20);
    const uint64_t end = uint64_t{start} + Peek(header + 0x24);
    if (local > global || global > classes || classes > end || end > bytes.size())
        return false;

    for (auto at = static_cast<uint32_t>(local); at + kLocalFixupBytes <= global; at += kLocalFixupBytes)
    {
        if (Peek(at) != kNoEntry)
            pointers[start + Peek(at)] = start + Peek(at + 4);
    }
    for (auto at = static_cast<uint32_t>(global); at + kGlobalFixupBytes <= classes; at += kGlobalFixupBytes)
    {
        if (Peek(at) == kNoEntry)
            continue;
        if (Peek(at + 4) >= sections)
            return false;
        pointers[start + Peek(at)] = SectionStart(Peek(at + 4)) + Peek(at + 8);
    }
    const bool holdsContents = section == Peek(0x18); // the others' objects describe Havok's classes
    if (!holdsContents)
        return true;
    for (auto at = static_cast<uint32_t>(classes); at + kGlobalFixupBytes <= end; at += kGlobalFixupBytes)
    {
        if (Peek(at) == kNoEntry)
            continue;
        if (Peek(at + 4) >= sections)
            return false;
        const auto name = TextAt(SectionStart(Peek(at + 4)) + Peek(at + 8));
        if (!name)
            return false;
        objects[start + Peek(at)] = *name;
    }
    return true;
}

bool Packfile::Parse(std::string* why)
{
    *why = "not a Havok packfile of the Xbox's";
    if (bytes.size() < kHeaderBytes || Peek(0) != kMagic0 || Peek(4) != kMagic1 || Peek(0x0C) != kFileVersion ||
        Peek(0x10) != kXboxLayout || TextAt(0x28) != kHavokVersion)
        return false;
    *why = "a damaged Havok packfile";
    const uint32_t sections = Peek(0x14);
    if (sections > (bytes.size() - kHeaderBytes) / kSectionBytes || Peek(0x18) >= sections || Peek(0x20) >= sections)
        return false;
    for (uint32_t i = 0; i < sections; ++i)
    {
        if (!ParseSection(i))
            return false;
    }

    contents = SectionStart(Peek(0x18)) + Peek(0x1C);
    dataEnd = SectionStart(Peek(0x18)) + Peek(kHeaderBytes + Peek(0x18) * kSectionBytes + 0x18);
    const auto name = TextAt(SectionStart(Peek(0x20)) + Peek(0x24));
    if (!name || ClassOf(contents) != *name)
        return false;
    contentsClass = *name;
    why->clear();
    return true;
}

std::string_view Packfile::ClassOf(uint32_t object) const
{
    const auto it = objects.find(object);
    return it == objects.end() ? std::string_view() : it->second;
}

uint32_t Packfile::EndOf(uint32_t object) const
{
    const auto it = objects.upper_bound(object);
    return it == objects.end() ? dataEnd : std::min(it->first, dataEnd);
}

uint32_t Packfile::Word(uint32_t at, uint32_t size)
{
    if (at > bytes.size() || size > bytes.size() - at)
    {
        Fail(std::format("a value at 0x{:X} is outside the packfile", at));
        return 0;
    }
    Skip(at, size);
    uint32_t value = 0;
    for (uint32_t i = 0; i < size; ++i)
        value = value << 8 | bytes[at + i];
    return value;
}

uint64_t Packfile::U64(uint32_t at)
{
    const uint64_t high = U32(at);
    return high << 32 | U32(at + 4);
}

float Packfile::F32(uint32_t at)
{
    return std::bit_cast<float>(U32(at));
}

uint32_t Packfile::Pointer(uint32_t at)
{
    const uint32_t value = U32(at);
    const auto it = pointers.find(at);
    if (it != pointers.end())
        return it->second;
    if (value)
        Fail(std::format("the pointer at 0x{:X} holds a value but isn't in the packfile's tables", at));
    return 0;
}

Packfile::Array Packfile::SimpleList(uint32_t at)
{
    const Array array{Pointer(at), U32(at + kPointerBytes)};
    if (array.count > bytes.size() || (array.count && !array.at))
    {
        Fail(std::format("the array at 0x{:X} has a count of {} and no such data", at, array.count));
        return {};
    }
    return array;
}

Packfile::Array Packfile::List(uint32_t at)
{
    Skip(at + kPointerBytes * 2, 4); // its capacity and flags
    return SimpleList(at);
}

std::optional<std::string> Packfile::Text(uint32_t at)
{
    const uint32_t place = Pointer(at);
    if (!place)
        return std::nullopt;
    auto text = TextAt(place);
    if (!text)
        Fail(std::format("the text at 0x{:X} has no end", place));
    else
        Skip(place, static_cast<uint32_t>(text->size()));
    return text;
}

void Packfile::Skip(uint32_t at, uint32_t size)
{
    if (at > bytes.size() || size > bytes.size() - at)
        Fail(std::format("{} bytes at 0x{:X} run past the packfile's {}", size, at, bytes.size()));
    else
        std::fill_n(seen.begin() + at, size, true);
}

std::optional<uint32_t> Packfile::Unread(uint32_t from, uint32_t to) const
{
    for (uint32_t at = from; at < to && at < bytes.size(); ++at)
    {
        if (!seen[at] && bytes[at])
            return at;
    }
    return std::nullopt;
}
} // namespace install
