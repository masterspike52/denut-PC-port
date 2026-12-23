#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "assets/codec.h"

namespace assets
{
// Visits a record made of objects that point at each other. Each is an item of the JSON's list with its place, kind
// and count, and pointers are written as places, so what was shared or pointed into still is after loading.
class ModelCodec : public Codec
{
public:
    using ObjectVisitor = void (*)(ModelCodec& c, uint32_t at, uint32_t count);
    using ItemVisitor = void (*)(ModelCodec& c, uint32_t at);

    struct Kind
    {
        const char* name;
        ObjectVisitor visit;
        uint32_t unit; // for plain values, which several pointers may overlap: the bytes of one. Otherwise 0
    };

    // The source has region 0 alone, and the words its pointers are in hold their targets' places in it.
    ModelCodec(const RecordSource& source, std::span<const Kind> kinds, Json* out);
    ModelCodec(const Json& in, std::span<const Kind> kinds, uint32_t size, RecordBlob* out);

    // The object at 0 and all that's reached from it while reading, else each of the JSON's list.
    void VisitObjects(const char* name, const char* firstKind);
    void Skip(uint32_t at, uint32_t bytes); // what no object holds because it's converted some other way
    const std::set<uint32_t>& Slots() const { return slots; } // where the pointers visited while reading are
    uint32_t Peek(uint32_t at); // a word that belongs to another object; 0 while writing, as counts are in the JSON

    // A pointer to an object, which is visited later. It returns the object's place, or 0 for null.
    uint32_t Object(const char* name, uint32_t slot, const char* kind, uint32_t count);
    void Objects(const char* name, uint32_t at, uint32_t count, const char* kind); // a list of pointers to one each
    uint32_t Link(const char* name, uint32_t slot); // to something that another pointer has visited
    void Links(const char* name, uint32_t at, uint32_t count);
    // To text, which goes after the record, equal texts sharing a place. Gives it back, empty for null.
    std::string Name(const char* name, uint32_t slot);

    using Codec::List;
    void List(const char* name, uint32_t at, uint32_t count, uint32_t stride, ItemVisitor visit);

private:
    struct Found
    {
        const Kind* kind;
        uint32_t at;
        uint32_t count;
    };

    const Kind* FindKind(std::string_view name);
    void Reach(uint32_t at, const char* kind, uint32_t count);
    uint32_t CheckLink(const char* name, uint32_t slot);
    void Visit(const Found& object);
    void VisitPlain();
    void BuildObjects();

    std::span<const Kind> kinds;
    std::vector<Found> queue; // reading: every object found, in the order they're visited
    std::map<std::pair<uint32_t, const Kind*>, uint32_t> counts;
    std::vector<Found> plain;
    std::set<uint32_t> slots;
    std::map<std::string, uint32_t, std::less<>> texts; // writing: where each is
};
} // namespace assets
