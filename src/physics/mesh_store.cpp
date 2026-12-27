#include "physics/mesh_store.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <type_traits>

#pragma warning(push, 0)
#include <Jolt/Core/StreamIn.h>
#include <Jolt/Core/StreamOut.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#pragma warning(pop)

#include "physics/built_mesh.h"

namespace physics
{
namespace
{
constexpr std::size_t kFewestTriangles = 1000; // smaller meshes take no time
constexpr std::size_t kMostKept = 128; // a town has 41, of 8 MB in all, and loads all of them before it uses one

using MeshRef = JPH::RefConst<JPH::Shape>;

// The triangles a mesh was made from. A built one starts with it.
struct MeshKey
{
    uint64_t hash;
    uint64_t count;

    bool operator==(const MeshKey&) const = default;
};

struct Kept
{
    MeshKey key;
    MeshRef mesh;
};

struct Store
{
    std::mutex lock;
    std::vector<Kept> meshes; // the last used one last
};

Store& TheStore()
{
    static Store& store = *new Store; // never destroyed, as Jolt's memory may be gone by then
    return store;
}

class Writer final : public JPH::StreamOut
{
public:
    explicit Writer(std::vector<uint8_t>* out_) : out(out_) {}
    void WriteBytes(const void* data, std::size_t size) override
    {
        const auto* const bytes = static_cast<const uint8_t*>(data);
        out->insert(out->end(), bytes, bytes + size);
    }
    bool IsFailed() const override { return false; }

private:
    std::vector<uint8_t>* out;
};

class Reader final : public JPH::StreamIn
{
public:
    explicit Reader(std::span<const uint8_t> data_) : data(data_) {}
    void ReadBytes(void* out, std::size_t size) override
    {
        if (size > data.size())
        {
            failed = true;
            std::memset(out, 0, size);
            return;
        }
        std::memcpy(out, data.data(), size);
        data = data.subspan(size);
    }
    bool IsEOF() const override { return failed; }
    bool IsFailed() const override { return failed; }

private:
    std::span<const uint8_t> data;
    bool failed = false;
};

MeshRef Make(const JPH::TriangleList& faces)
{
    JPH::MeshShapeSettings settings(faces);
    settings.mPerTriangleUserData = true;
    const JPH::ShapeSettings::ShapeResult mesh = settings.Create();
    return mesh.IsValid() ? MeshRef(mesh.Get()) : MeshRef();
}

MeshKey KeyOf(const JPH::TriangleList& faces)
{
    static_assert(std::is_trivially_copyable_v<JPH::Triangle> && sizeof(JPH::Triangle) % sizeof(uint32_t) == 0);
    uint64_t hash = 0xCBF29CE484222325; // FNV-1a, by words
    for (const JPH::Triangle& face : faces)
    {
        uint32_t words[sizeof(JPH::Triangle) / sizeof(uint32_t)];
        std::memcpy(words, &face, sizeof(words));
        for (const uint32_t word : words)
            hash = (hash ^ word) * 0x100000001B3;
    }
    return {hash, faces.size()};
}

// With the store's lock held.
MeshRef Find(Store& store, const MeshKey& key)
{
    const auto found = std::find_if(store.meshes.begin(), store.meshes.end(),
                                    [&](const Kept& kept) { return kept.key == key; });
    if (found == store.meshes.end())
        return {};
    std::rotate(found, found + 1, store.meshes.end());
    return store.meshes.back().mesh;
}
} // namespace

MeshRef MeshFor(const JPH::TriangleList& faces)
{
    if (faces.size() >= kFewestTriangles)
    {
        const MeshKey key = KeyOf(faces);
        Store& store = TheStore();
        const std::lock_guard guard(store.lock);
        if (const MeshRef kept = Find(store, key))
            return kept;
    }
    return Make(faces);
}

std::vector<uint8_t> BuildMesh(std::span<const uint8_t> indices, std::span<const uint8_t> vertices)
{
    constexpr std::size_t kTriangleBytes = 3 * sizeof(uint16_t);
    constexpr std::size_t kVertexBytes = 3 * sizeof(float);
    const std::size_t count = indices.size() / kTriangleBytes;
    if (count < kFewestTriangles)
        return {};
    JPH::RegisterDefaultAllocator(); // the installer has no other place for it
    JPH::TriangleList faces;
    for (std::size_t i = 0; i < count; ++i)
    {
        uint16_t of[3];
        std::memcpy(of, indices.data() + i * kTriangleBytes, sizeof(of));
        JPH::Vec3 corners[3];
        for (int corner = 0; corner < 3; ++corner)
        {
            float at[3];
            if ((of[corner] + std::size_t{1}) * kVertexBytes > vertices.size())
                return {};
            std::memcpy(at, vertices.data() + of[corner] * kVertexBytes, sizeof(at));
            corners[corner] = JPH::Vec3(at[0], at[1], at[2]);
        }
        if (!IsDegenerate(corners))
            faces.push_back(JPH::Triangle(corners[0], corners[1], corners[2], 0, static_cast<uint32_t>(i)));
    }
    const MeshRef mesh = Make(faces);
    if (!mesh)
        return {};
    const MeshKey key = KeyOf(faces);
    std::vector<uint8_t> out(sizeof(key));
    std::memcpy(out.data(), &key, sizeof(key));
    Writer writer(&out);
    mesh->SaveBinaryState(writer);
    return out;
}

void KeepMesh(const void* data, std::size_t size)
{
    MeshKey key;
    if (size < sizeof(key))
        return;
    std::memcpy(&key, data, sizeof(key));
    Store& store = TheStore();
    const std::lock_guard guard(store.lock);
    if (Find(store, key))
        return;
    Reader reader({static_cast<const uint8_t*>(data) + sizeof(key), size - sizeof(key)});
    const JPH::Shape::ShapeResult mesh = JPH::Shape::sRestoreFromBinaryState(reader);
    if (!mesh.IsValid())
        return;
    if (store.meshes.size() == kMostKept)
        store.meshes.erase(store.meshes.begin());
    store.meshes.push_back({key, mesh.Get()});
}
} // namespace physics
