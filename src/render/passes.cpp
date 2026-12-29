#include "render/passes.h"

namespace render
{
namespace
{
// D3D11's numbers.
constexpr uint8_t kTriangleList = 4;
constexpr uint8_t kFillSolid = 3;
constexpr uint8_t kCompareAlways = 8;
constexpr uint8_t kStencilKeep = 1;

constexpr uint64_t kUnusedFrames = 60;
} // namespace

TextureId PassImages::Get(uint32_t image, Format format, uint32_t width, uint32_t height, uint32_t samples)
{
    Image& kept = m_images[image];
    if (kept.texture == TextureId::None || kept.format != format || kept.width != width || kept.height != height ||
        kept.samples != samples)
    {
        if (kept.texture != TextureId::None)
            m_backend.DestroyTexture(kept.texture);
        kept = {m_backend.CreateTexture({format, TextureKind::Flat, width, height, 1, 1, samples, true}), width, height,
                format, samples, 0};
    }
    kept.frame = m_frame;
    if (kept.texture != TextureId::None)
        m_backend.Discard(kept.texture);
    return kept.texture;
}

void PassImages::EndFrame(bool ages)
{
    if (!ages)
        return;
    ++m_frame;
    for (Image& image : m_images)
    {
        if (image.texture == TextureId::None || m_frame - image.frame < kUnusedFrames)
            continue;
        m_backend.DestroyTexture(image.texture);
        image = {};
    }
}

DrawCall MakePass(const Rect& area)
{
    DrawCall draw{};
    draw.pipeline.samples = 1;
    draw.pipeline.topology = kTriangleList;
    draw.pipeline.fill = kFillSolid;
    draw.pipeline.cull = kCullNone;
    draw.pipeline.depthFunc = kCompareAlways;
    draw.pipeline.front = {kStencilKeep, kStencilKeep, kStencilKeep, kCompareAlways};
    draw.pipeline.back = draw.pipeline.front;
    draw.viewport = {static_cast<float>(area.left), static_cast<float>(area.top),
                     static_cast<float>(area.right - area.left), static_cast<float>(area.bottom - area.top), 0.0f, 1.0f};
    draw.scissor = area;
    draw.count = 3;
    draw.waits = true;
    return draw;
}

void SetPassConstants(Backend& backend, const void* data, uint32_t size, DrawCall* draw)
{
    const BufferSlice slice = backend.Upload(UploadKind::Constants, data, size);
    draw->constants[static_cast<uint32_t>(Stage::Vertex)][0] = slice;
    draw->constants[static_cast<uint32_t>(Stage::Pixel)][0] = slice;
}
} // namespace render
