#pragma once

#include <cstdint>

struct DrawContext;
struct RenderGraphDrawItem;
struct RenderGraphInstance;

namespace render
{
struct DeviceImpl;
struct KeptDraw;
struct KeptModel;
struct StreamState;
} // namespace render

struct KeptItem;

// Draws the items of a render graph's pass as models that the graphics card keeps, which is most of them.
class KeptPass
{
public:
    KeptPass(DrawContext* context, const RenderGraphInstance* graph, int32_t pass);
    ~KeptPass();
    KeptPass(const KeptPass&) = delete;
    KeptPass& operator=(const KeptPass&) = delete;

    // False, with nothing done, for an item that has to be drawn with all it needs instead.
    bool Draw(const RenderGraphDrawItem& item);

    static void ForgetPlaces(); // the context has other matrices now

private:
    render::KeptModel* Choose(KeptItem& item);
    void AddMaterial(const KeptItem& item, render::KeptDraw* draw);
    void NoteForRays(const render::KeptDraw& draw, uint32_t copies, bool castsShadow);
    bool IsHidden(const KeptItem& item, uint32_t first, uint32_t copies) const;
    void NoteOccluder(const KeptItem& item, uint32_t first, uint32_t copies);

    DrawContext* const m_context;
    const RenderGraphInstance* const m_graph;
    const bool m_isFur;
    const bool m_isOnlyForRays; // nothing of the pass is drawn kept
    render::DeviceImpl* m_device = nullptr; // null when nothing can be kept
    uint64_t m_frame = 0;
    uint64_t m_samplers = 0; // the states that items don't set themselves
    const render::StreamState* m_bones = nullptr;
    bool m_isSame = false; // nothing was done with the device since the last kept draw
};
