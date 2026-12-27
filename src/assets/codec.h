#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "assets/json.h"

namespace assets
{
// One symbol of a Caff, as its relocation table links it to others.
class RecordSource
{
public:
    struct Target
    {
        uint32_t region;
        uint32_t offset;
    };

    virtual ~RecordSource() = default;
    // Region 0 is the asset's own .data; the others are what its pointers reach.
    virtual std::span<const uint8_t> Region(uint32_t region) const = 0;
    // False when the slot isn't in the relocation table, which is a null pointer.
    virtual bool Pointer(uint32_t region, uint32_t offset, Target* out) const = 0;
};

// A shader reference of a record, whose program is only looked up once the record is placed.
struct ShaderSlot
{
    enum class Found : uint32_t
    {
        ByName,
        ByMaterial, // the render::MaterialData after the reference
        ByVertexAsset,
        ByPixelAsset,
    };

    uint32_t at = 0; // where its render::ShaderReference is
    Found found = Found::ByName;
    uint32_t asset = 0;
    std::string name;
};

// A record built from its JSON. The words at the pointer offsets hold offsets into bytes until it has an address.
struct RecordBlob
{
    std::vector<uint8_t> bytes;
    std::vector<uint32_t> pointers;
    std::vector<uint32_t> revisions; // the words that get a number of their own each time it's placed
    std::vector<ShaderSlot> shaders;
};

// Visits an asset's fields once per direction: the installer reads the Xbox's bytes into JSON, and the game writes
// JSON into a record of the same layout in PC byte order. Every call returns the field's value in both directions.
class Codec
{
public:
    using Visitor = void (*)(Codec& c, uint32_t at);

    Codec(const RecordSource& source, Json* out, uint32_t id = 0);
    Codec(const Json& in, uint32_t size, RecordBlob* out, uint32_t id = 0);

    bool Reading() const { return source != nullptr; }
    uint32_t Id() const { return id; } // the asset's id: a "misc" asset's fields go by it
    uint32_t Size() const { return size; } // the bytes of the asset's own .data
    bool Ok() const { return problem.empty(); }
    const std::string& Problem() const { return problem; }
    void Fail(std::string_view why); // the first one is kept, and every later call gives 0

    uint8_t U8(const char* name, uint32_t at);
    int8_t I8(const char* name, uint32_t at);
    uint16_t U16(const char* name, uint32_t at);
    int16_t I16(const char* name, uint32_t at);
    uint32_t U32(const char* name, uint32_t at);
    int32_t I32(const char* name, uint32_t at);
    float F32(const char* name, uint32_t at);
    uint32_t Aid(const char* name, uint32_t at); // an asset id, written in hex; 0 is null
    // Some bits of a 32-bit word, from the low end. Visit all of a word's: those left out are lost without notice.
    uint32_t Bits(const char* name, uint32_t at, uint32_t shift, uint32_t count);
    std::string Text(const char* name, uint32_t at, uint32_t bytes); // a char array, with or without its zero
    void Bytes(const char* name, uint32_t at, uint32_t bytes);       // kept as they are, in hex

    void U8s(const char* name, uint32_t at, uint32_t count);
    void I8s(const char* name, uint32_t at, uint32_t count);
    void U16s(const char* name, uint32_t at, uint32_t count);
    void I16s(const char* name, uint32_t at, uint32_t count);
    void U32s(const char* name, uint32_t at, uint32_t count);
    void I32s(const char* name, uint32_t at, uint32_t count);
    void F32s(const char* name, uint32_t at, uint32_t count);
    void Aids(const char* name, uint32_t at, uint32_t count);

    void Record(const char* name, uint32_t at, Visitor visit);
    void List(const char* name, uint32_t at, uint32_t count, uint32_t stride, Visitor visit);

    // For elements of differing sizes: BeginList, then BeginItem and EndItem around each, then EndList.
    void BeginRecord(const char* name);
    void EndRecord();
    void BeginList(const char* name);
    void BeginItem();
    void EndItem();
    void EndList();

    // Relocated pointers. The game's side puts each target after the record, 16-byte aligned.
    void PointerRecord(const char* name, uint32_t slot, uint32_t bytes, Visitor visit);
    void PointerList(const char* name, uint32_t slot, uint32_t count, uint32_t stride, Visitor visit);
    void PointerU8s(const char* name, uint32_t slot, uint32_t count);
    void PointerU16s(const char* name, uint32_t slot, uint32_t count);
    void PointerU32s(const char* name, uint32_t slot, uint32_t count);
    void PointerF32s(const char* name, uint32_t slot, uint32_t count);
    void PointerAids(const char* name, uint32_t slot, uint32_t count);
    void PointerText(const char* name, uint32_t slot); // up to and with its zero
    // For a target the calls above don't fit: gives where it is, or 0 for null. Its value, under the same name, and
    // everything inside the bytes are then the caller's to visit.
    uint32_t BeginPointer(const char* name, uint32_t slot, uint32_t bytes);

    // The installer's last check: a byte of the asset that isn't zero and that nothing visited is a problem.
    void CheckCoverage();

protected: // ModelCodec adds to it
    enum class Word : uint8_t
    {
        Unsigned,
        Signed,
        Float,
        Aid,
    };

    struct Level
    {
        Json* out;      // reading
        const Json* in; // writing
        size_t next;    // the next item of a list, or where to look for the next member
    };

    const uint8_t* Input(uint32_t at, uint32_t bytes);
    uint8_t* Output(uint32_t at, uint32_t bytes);
    const Json* Member(const char* name);
    Json LoadWord(uint32_t at, uint32_t bytes, Word word, uint32_t* value);
    bool StoreWord(const Json& json, uint32_t at, uint32_t bytes, Word word, uint32_t* value);
    uint32_t Scalar(const char* name, uint32_t at, uint32_t bytes, Word word);
    void Scalars(const char* name, uint32_t at, uint32_t count, uint32_t bytes, Word word);
    void PointerScalars(const char* name, uint32_t slot, uint32_t count, uint32_t bytes, Word word);

    const RecordSource* source = nullptr;
    RecordBlob* blob = nullptr;
    uint32_t size = 0;
    uint32_t id = 0;
    std::vector<Level> levels;
    std::vector<bool> visited;
    std::string problem;
};
} // namespace assets
