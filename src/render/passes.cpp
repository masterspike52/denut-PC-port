#include "render/passes.h"

namespace render
{
namespace
{
// D3D11's numbers.
constexpr uint8_t kTriangleList = 4;
constexpr uint8_t kFillSolid = 3;
constexpr uint8_t kCullNone = 1;
constexpr uint8_t kCompareAlways = 8;
constexpr uint8_t kStencilKeep = 1;
} // namespace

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
