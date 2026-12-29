#include "render/ray_scene.h"

#include <algorithm>
#include <cstring>

namespace render
{
void RayScene::Build()
{
    m_instances.clear();
    m_places.clear();
    const StreamState* lastBones = nullptr;
    BufferSlice bones{};
    for (const RayNote& note : m_notes)
    {
        const ModelId id = m_models.Get(*note.model);
        if (id == ModelId::None)
            continue;
        if (note.bones && note.bones != lastBones)
        {
            lastBones = note.bones;
            const Memory memory{note.bones->buffer.data, note.bones->buffer.size, note.bones->buffer.revision};
            bones = m_geometry.Slice(m_backend, memory, note.bones->offset, UINT32_MAX, UploadKind::Raw);
        }
        const ModelVertexData& data = note.model->vertexData.data;
        RayInstance instance{};
        instance.model = id;
        instance.count = note.indexCount;
        if (note.bones)
        {
            if (bones.buffer == BufferId::None)
                continue;
            instance.bones = bones;
            instance.boneNumbers = data.bones;
            instance.boneWeights = data.weights;
        }
        instance.firstPlace = static_cast<uint32_t>(m_places.size());
        instance.placeCount = std::max(note.copies, 1u);
        instance.mask = note.mask;
        instance.cull = note.cull;
        instance.isOpaque = note.alphaReference <= 0.0f;
        instance.surface = *note.surface;
        instance.surface.alphaReference = note.alphaReference;
        if (data.batched)
            instance.surface.copies = static_cast<uint32_t>(std::max(-note.place[kKeptBatchRow][1], 1.0f));
        const uint32_t first = note.copies ? static_cast<uint32_t>(note.place[kKeptBatchRow][2]) : 0;
        for (uint32_t i = 0; i < instance.placeCount; ++i)
        {
            RayPlace place;
            std::memcpy(place.toWorld, note.place + first + size_t{i} * 3, sizeof(place.toWorld));
            m_places.push_back(place);
        }
        m_instances.push_back(instance);
    }
    m_notes.clear();
    m_backend.BuildRayScene(m_instances, m_places);
}
} // namespace render
