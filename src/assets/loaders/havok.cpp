#include <cstring>
#include <span>
#include <string>
#include <string_view>

#include "assets/loader.h"
#include "assets/types/havok_record.h"
#include "physics/built_mesh.h"

namespace assets
{
namespace
{
constexpr uint32_t kAlignment = 16;
constexpr uint32_t kIndexBytes = 2;
constexpr uint32_t kVertexBytes = 12;

uint32_t WordAt(std::span<const uint8_t> bytes, size_t at)
{
    uint32_t value = 0;
    if (at <= bytes.size() && sizeof(value) <= bytes.size() - at)
        std::memcpy(&value, bytes.data() + at, sizeof(value));
    return value;
}

// The triangles of the .glb the converter wrote: one primitive of 16-bit indices and positions.
class MeshFile
{
public:
    bool Read(const InstalledFile& installed)
    {
        constexpr uint32_t kMagic = 0x46546C67; // "glTF"
        constexpr uint32_t kChunkJson = 0x4E4F534A;
        constexpr size_t kTextAt = 20; // after the file's header and its first chunk's
        constexpr size_t kChunkHeaderBytes = 8;
        if (!installed.ReadCompanion(".glb", &file) || WordAt(file, 0) != kMagic || WordAt(file, 16) != kChunkJson)
            return false;
        const size_t length = WordAt(file, 12);
        if (file.size() < kTextAt + kChunkHeaderBytes || length > file.size() - kTextAt - kChunkHeaderBytes)
            return false;
        std::string why;
        if (!Json::Parse({reinterpret_cast<const char*>(file.data()) + kTextAt, length}, &document, &why))
            return false;
        binary = std::span<const uint8_t>(file).subspan(kTextAt + length + kChunkHeaderBytes);

        constexpr uint32_t kComponentU16 = 5123;
        constexpr uint32_t kComponentF32 = 5126;
        const Json* const primitive = First(First(&document, "meshes"), "primitives");
        const Json* const attributes = primitive ? primitive->Find("attributes") : nullptr;
        return attributes && View(primitive->Find("indices"), kComponentU16, kIndexBytes, &indices) &&
               View(attributes->Find("POSITION"), kComponentF32, kVertexBytes, &vertices);
    }

    std::span<const uint8_t> Indices() const { return indices; }
    std::span<const uint8_t> Vertices() const { return vertices; }

private:
    static const Json* First(const Json* from, std::string_view name)
    {
        const Json* const list = from ? from->Find(name) : nullptr;
        return list && list->GetKind() == Json::Kind::Array && list->Count() ? &list->At(0) : nullptr;
    }

    static bool Number(const Json* json, uint64_t* out) { return json && json->GetUnsigned(out); }

    // An entry of one of the document's lists, by a number that may be missing.
    const Json* Entry(std::string_view name, const Json* index) const
    {
        const Json* const list = document.Find(name);
        uint64_t at = 0;
        return list && list->GetKind() == Json::Kind::Array && Number(index, &at) && at < list->Count()
                   ? &list->At(static_cast<size_t>(at))
                   : nullptr;
    }

    bool View(const Json* index, uint32_t type, uint32_t bytes, std::span<const uint8_t>* out) const
    {
        const Json* const accessor = Entry("accessors", index);
        const Json* const view = accessor ? Entry("bufferViews", accessor->Find("bufferView")) : nullptr;
        uint64_t found = 0;
        uint64_t count = 0;
        uint64_t at = 0;
        if (!view || !Number(accessor->Find("componentType"), &found) || found != type ||
            !Number(accessor->Find("count"), &count) || !Number(view->Find("byteOffset"), &at) || at > binary.size() ||
            count > (binary.size() - at) / bytes)
            return false;
        *out = binary.subspan(static_cast<size_t>(at), static_cast<size_t>(count) * bytes);
        return true;
    }

    std::vector<uint8_t> file;
    Json document;
    std::span<const uint8_t> binary;
    std::span<const uint8_t> indices;
    std::span<const uint8_t> vertices;
};

// Puts what the visitor leaves out into a built record: its objects' descriptions and its mesh.
class Filler
{
public:
    Filler(const InstalledFile& file_, const Json& physics_, RecordBlob* blob_)
        : file(file_), physics(physics_), blob(*blob_)
    {
    }

    bool Run()
    {
        constexpr uint32_t kChunkEntryBytes = 8; // HavokAssetChunk
        const uint32_t table = Word(0);
        const uint32_t count = Word(4);
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t entry = table + i * kChunkEntryBytes;
            if (!Chunk(Word(entry), Word(entry + 4)))
                return false;
        }
        return next == physics.Count();
    }

private:
    bool Chunk(uint32_t type, uint32_t at)
    {
        if (!at)
            return false;
        switch (type)
        {
        case 0:
        case 1:
            return Describe(type, at) && Mesh(at);
        case 3:
            return Shapes(type, at);
        case 4:
        case 5:
            return Describe(type, at);
        case 6:
            return Describe(type, at) && Describe(type, at + 8);
        default:
            return true;
        }
    }

    // The next packfile's objects as text, which has to be of that chunk.
    bool Next(uint32_t type, std::string* out)
    {
        if (physics.GetKind() != Json::Kind::Array || next >= physics.Count())
            return false;
        const Json& part = physics.At(next++);
        const Json* const chunk = part.Find("chunk");
        const Json* const objects = part.Find("objects");
        uint64_t found = 0;
        if (!chunk || !objects || !chunk->GetUnsigned(&found) || found != type)
            return false;
        *out = objects->Dump();
        return true;
    }

    bool Describe(uint32_t type, uint32_t slot)
    {
        std::string text;
        if (!Next(type, &text))
            return false;
        Point(slot, Append(text.data(), text.size()));
        SetWord(slot + 4, static_cast<uint32_t>(text.size()));
        return true;
    }

    // HavokShapesChunk: offsets from the first, and sizes.
    bool Shapes(uint32_t type, uint32_t at)
    {
        const uint32_t count = Word(at + 0x0C);
        std::vector<uint32_t> places;
        std::vector<uint32_t> sizes;
        for (uint32_t i = 0; i < count; ++i)
        {
            std::string text;
            if (!Next(type, &text))
                return false;
            places.push_back(Append(text.data(), text.size()));
            sizes.push_back(static_cast<uint32_t>(text.size()));
        }
        if (places.empty())
            return false;
        const uint32_t first = places.front();
        Point(at, first);
        SetWord(at + 4, places.back() + sizes.back() - first);
        for (uint32_t& place : places)
            place -= first;
        Point(at + 0x10, Append(places.data(), places.size() * sizeof(uint32_t)));
        Point(at + 0x14, Append(sizes.data(), sizes.size() * sizeof(uint32_t)));
        return true;
    }

    // HavokMeshChunk, whose counts the record has.
    bool Mesh(uint32_t at)
    {
        const size_t indexBytes = size_t{Word(at + 0x0C)} * kIndexBytes;
        const size_t vertexBytes = size_t{Word(at + 0x14)} * kVertexBytes;
        if (!indexBytes)
            return true;
        MeshFile mesh;
        if (!mesh.Read(file) || mesh.Indices().size() != indexBytes || mesh.Vertices().size() != vertexBytes)
            return false;
        Point(at + 0x08, Append(mesh.Indices().data(), indexBytes));
        Point(at + 0x10, Append(mesh.Vertices().data(), vertexBytes));
        const std::vector<uint8_t> built = ::physics::BuildMesh(mesh.Indices(), mesh.Vertices());
        if (!built.empty())
        {
            Point(at + 0x24, Append(built.data(), built.size()));
            SetWord(at + 0x28, static_cast<uint32_t>(built.size()));
        }
        return true;
    }

    uint32_t Word(uint32_t at) const { return WordAt(blob.bytes, at); }
    void SetWord(uint32_t at, uint32_t value) { std::memcpy(blob.bytes.data() + at, &value, sizeof(value)); }

    uint32_t Append(const void* data, size_t bytes)
    {
        const size_t at = (blob.bytes.size() + kAlignment - 1) & ~size_t{kAlignment - 1};
        blob.bytes.resize(at + bytes);
        std::memcpy(blob.bytes.data() + at, data, bytes);
        return static_cast<uint32_t>(at);
    }

    void Point(uint32_t slot, uint32_t target)
    {
        SetWord(slot, target);
        blob.pointers.push_back(slot);
    }

    const InstalledFile& file;
    const Json& physics;
    RecordBlob& blob;
    size_t next = 0;
};
} // namespace

// The Xbox's record in PC byte order. Where it had Havok packfiles there are the JSON texts of what they held, which
// physics::BuildObjects reads, with their own sizes.
bool BuildHavok(const InstalledFile& file, BuiltAsset* out)
{
    Json document;
    if (!file.ReadJson(&document))
        return false;
    const Json* const size = document.Find("size");
    const Json* const data = document.Find("data");
    const Json* const physics = document.Find("physics");
    uint64_t bytes = 0;
    if (!size || !data || !physics || !size->GetUnsigned(&bytes) || bytes > UINT32_MAX)
        return false;

    Codec codec(*data, kHavokRecordBytes, &out->blob, file.Row().id);
    VisitHavok(codec, 0);
    out->size = static_cast<uint32_t>(bytes);
    return codec.Ok() && Filler(file, *physics, &out->blob).Run();
}
} // namespace assets
