#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace install
{
// One Havok 5.5 binary packfile as the Xbox's: big-endian, with 4-byte pointers that its own fixup tables fill in.
// Places are offsets from its start. It keeps track of the bytes that were asked for, so what nobody read shows.
class Packfile
{
public:
    struct Array
    {
        uint32_t at = 0;
        uint32_t count = 0;
    };

    explicit Packfile(std::span<const uint8_t> bytes_) : bytes(bytes_), seen(bytes_.size(), false) {}

    bool Parse(std::string* why);

    uint32_t Contents() const { return contents; }              // the object it's made for
    std::string_view ContentsClass() const { return contentsClass; }
    const std::map<uint32_t, std::string>& Objects() const { return objects; } // the class of each, by place
    std::string_view ClassOf(uint32_t object) const;                           // empty for none
    uint32_t EndOf(uint32_t object) const; // where the next object starts; its arrays and texts are before that

    // A place outside the file, or a pointer the tables don't have, gives zero and a problem.
    uint8_t U8(uint32_t at) { return static_cast<uint8_t>(Word(at, 1)); }
    uint16_t U16(uint32_t at) { return static_cast<uint16_t>(Word(at, 2)); }
    uint32_t U32(uint32_t at) { return Word(at, 4); }
    uint64_t U64(uint32_t at);
    float F32(uint32_t at);
    uint32_t Pointer(uint32_t at); // 0 for null
    Array List(uint32_t at);       // hkArray
    Array SimpleList(uint32_t at); // hkSimpleArray, which has no capacity
    std::optional<std::string> Text(uint32_t at); // what a pointer to text leads to, nothing for null

    void Skip(uint32_t at, uint32_t size); // bytes that are known and aren't needed
    // The first byte of the range that isn't zero and that nothing read or skipped.
    std::optional<uint32_t> Unread(uint32_t from, uint32_t to) const;

    bool Ok() const { return problem.empty(); }
    const std::string& Problem() const { return problem; }
    void Fail(std::string_view why); // the first one is kept

private:
    uint32_t Word(uint32_t at, uint32_t size);
    uint32_t Peek(uint32_t at) const; // a word of the header or the tables, 0 outside the file
    std::optional<std::string> TextAt(uint32_t at) const;
    uint32_t SectionStart(uint32_t section) const;
    bool ParseSection(uint32_t section);

    std::span<const uint8_t> bytes;
    std::vector<bool> seen;
    std::map<uint32_t, uint32_t> pointers;
    std::map<uint32_t, std::string> objects;
    uint32_t contents = 0;
    std::string contentsClass;
    uint32_t dataEnd = 0; // of the section the contents are in
    std::string problem;
};
} // namespace install
