#include "guide/drawing.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <vector>

#include "imgui.h"

namespace guide
{
namespace
{
using render::Rect;
using render::Stage;
using render::TextureId;

constexpr render::Format kPixelFormat = 28; // R8G8B8A8_UNORM
constexpr render::Format kPlaceFormat = 16; // R32G32_FLOAT
constexpr render::BlendTarget kBlendOver = {1, 5, 6, 1, 2, 6, 1, 0xF};
constexpr uint8_t kFilterLinearNoMips = 0x14;
constexpr uint8_t kAddressClamp = 3;
constexpr uint64_t kBlurredPicture = ~uint64_t{0};
constexpr float kBlurredHeight = 540.0f; // what's enough to blur, as nothing small is left of it
constexpr int32_t kTaps = 8; // to each side, as in shaders/guide.hlsl
constexpr float kReach = 3.0f; // of the blur, in sigmas

struct Constants // b0 of shaders/guide.hlsl, for both stages
{
    float origin[2];
    float perPixel[2];
    float reach[2];
    float falloff;
    float unused;
};

render::SamplerBinding Smooth()
{
    render::SamplerState state{};
    state.filter = kFilterLinearNoMips;
    std::fill(std::begin(state.address), std::end(state.address), kAddressClamp);
    return {Stage::Pixel, 0, state};
}

// Fills an area of a target with what the shader makes of the textures.
void DrawWhole(const render::OverlayTarget& target, const char* shader, TextureId into, const Rect& area,
               const Constants& constants, TextureId source)
{
    render::DrawCall draw = render::MakePass(area);
    draw.pipeline.vertex = target.shaders.Get("guide.Whole");
    draw.pipeline.pixel = target.shaders.Get(shader);
    draw.pipeline.targets[0] = render::kBackBufferFormat;
    draw.pipeline.blend[0].writeMask = 0xF;
    draw.targets[0] = into;
    draw.waits = false; // it's there for long enough
    render::SetPassConstants(target.backend, &constants, sizeof(constants), &draw);
    const render::TextureBinding textures[] = {{Stage::Pixel, render::ViewKind::Flat, 0, 0, source},
                                               {Stage::Pixel, render::ViewKind::Flat, 1, 0, target.ramp}};
    const render::SamplerBinding samplers[] = {Smooth()};
    draw.textures = textures;
    draw.samplers = samplers;
    target.backend.Draw(draw);
}
} // namespace

uint64_t Drawing::MakeTexture(uint32_t width, uint32_t height, const uint8_t* pixels)
{
    const TextureId texture =
        m_backend.CreateTexture({kPixelFormat, render::TextureKind::Flat, width, height, 1, 1, 1, false});
    if (texture != TextureId::None && pixels)
        m_backend.WriteTexture(texture, 0, 0, pixels, width * 4, width * 4 * height);
    return static_cast<uint64_t>(texture);
}

void Drawing::DropTexture(uint64_t texture)
{
    if (texture && texture != kBlurredPicture)
        m_backend.DestroyTexture(static_cast<TextureId>(texture));
}

uint64_t Drawing::BlurredPicture(float sigma)
{
    m_blur = sigma;
    return kBlurredPicture;
}

void Drawing::Update(ImTextureData& texture)
{
    if (texture.Status == ImTextureStatus_WantDestroy)
    {
        DropTexture(texture.GetTexID());
        texture.SetTexID(ImTextureID_Invalid);
        texture.SetStatus(ImTextureStatus_Destroyed);
        return;
    }
    const auto width = static_cast<uint32_t>(texture.Width);
    const auto height = static_cast<uint32_t>(texture.Height);
    if (texture.Status == ImTextureStatus_WantCreate)
        texture.SetTexID(MakeTexture(width, height, texture.Pixels));
    else if (texture.Status == ImTextureStatus_WantUpdates)
        m_backend.WriteTexture(static_cast<TextureId>(texture.GetTexID()), 0, 0, texture.Pixels, width * 4,
                               width * 4 * height);
    texture.SetStatus(ImTextureStatus_OK);
}

// It's made smaller first, so that a few taps across and as many down are enough.
TextureId Drawing::Blur(const render::OverlayTarget& target)
{
    const float shrunk = std::clamp(kBlurredHeight / static_cast<float>(target.height), 0.25f, 1.0f);
    const auto scaled = [shrunk](auto length) { return static_cast<int32_t>(static_cast<float>(length) * shrunk); };
    const int32_t width = std::max(scaled(target.width), 1);
    const int32_t height = std::max(scaled(target.height), 1);
    TextureId images[kImageCount];
    for (uint32_t i = 0; i < kImageCount; ++i)
    {
        images[i] = m_images.Get(i, render::kBackBufferFormat, static_cast<uint32_t>(width),
                                 static_cast<uint32_t>(height));
        if (images[i] == TextureId::None)
            return TextureId::None;
    }

    constexpr float kBlack[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    m_backend.ClearColor(images[0], kBlack);
    const Rect shown = {scaled(target.shown.left), scaled(target.shown.top), scaled(target.shown.right),
                        scaled(target.shown.bottom)};
    if (target.picture != TextureId::None && shown.right > shown.left && shown.bottom > shown.top)
    {
        const float across = 1.0f / static_cast<float>(shown.right - shown.left);
        const float down = 1.0f / static_cast<float>(shown.bottom - shown.top);
        DrawWhole(target, "guide.Shrink", images[0], shown,
                  {{static_cast<float>(shown.left), static_cast<float>(shown.top)},
                   {across, down},
                   {across * 0.25f, down * 0.25f},
                   0.0f,
                   0.0f},
                  target.picture);
    }

    const Rect whole = {0, 0, width, height};
    const float sigma = std::max(*m_blur * shrunk, 0.01f);
    const float step = std::max(sigma * kReach / kTaps, 0.01f);
    Constants constants{{}, {1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height)}, {}, 0.0f, 0.0f};
    constants.falloff = 0.5f * step * step / (sigma * sigma);
    constants.reach[0] = step * constants.perPixel[0];
    DrawWhole(target, "guide.Blur", images[1], whole, constants, images[0]);
    constants.reach[0] = 0.0f;
    constants.reach[1] = step * constants.perPixel[1];
    DrawWhole(target, "guide.Blur", images[2], whole, constants, images[1]);
    return images[2];
}

void Drawing::Draw(const ImDrawData& data, const render::OverlayTarget& target)
{
    if (data.Textures)
    {
        for (ImTextureData* const texture : *data.Textures)
        {
            if (texture->Status != ImTextureStatus_OK && texture->Status != ImTextureStatus_Destroyed)
                Update(*texture);
        }
    }
    const bool isSeen = data.TotalIdxCount && target.window != TextureId::None && target.width && target.height;
    const TextureId blurred = m_blur && isSeen ? Blur(target) : TextureId::None;
    m_blur.reset();
    m_images.EndFrame(true);
    if (!isSeen)
        return;

    render::DrawCall draw = render::MakePass({0, 0, static_cast<int32_t>(target.width), static_cast<int32_t>(target.height)});
    draw.pipeline.vertex = target.shaders.Get("guide.Shape");
    draw.pipeline.pixel = target.shaders.Get("guide.Picture");
    draw.pipeline.layout = target.shaders.Layout({{"POSITION", 0, kPlaceFormat, 0, offsetof(ImDrawVert, pos)},
                                                  {"TEXCOORD", 0, kPlaceFormat, 0, offsetof(ImDrawVert, uv)},
                                                  {"COLOR", 0, kPixelFormat, 0, offsetof(ImDrawVert, col)}},
                                                 draw.pipeline.vertex);
    draw.pipeline.targets[0] = render::kBackBufferFormat;
    draw.pipeline.blend[0] = kBlendOver;
    draw.targets[0] = target.window;
    draw.waits = false;
    draw.indexSize = sizeof(ImDrawIdx);
    const Constants constants{
        {}, {2.0f / static_cast<float>(target.width), 2.0f / static_cast<float>(target.height)}, {}, 0.0f, 0.0f};
    render::SetPassConstants(m_backend, &constants, sizeof(constants), &draw);
    const render::SamplerBinding samplers[] = {Smooth()};
    draw.samplers = samplers;

    for (const ImDrawList* const list : data.CmdLists)
    {
        if (list->IdxBuffer.empty())
            continue;
        const render::VertexBufferBinding vertices[] = {
            {0,
             m_backend.Upload(render::UploadKind::Geometry, list->VtxBuffer.Data,
                              static_cast<uint32_t>(list->VtxBuffer.size_in_bytes())),
             sizeof(ImDrawVert)}};
        draw.indices = m_backend.Upload(render::UploadKind::Geometry, list->IdxBuffer.Data,
                                        static_cast<uint32_t>(list->IdxBuffer.size_in_bytes()));
        draw.vertexBuffers = vertices;
        for (const ImDrawCmd& command : list->CmdBuffer)
        {
            const uint64_t id = command.GetTexID();
            const render::TextureBinding textures[] = {
                {Stage::Pixel, render::ViewKind::Flat, 0, 0, id == kBlurredPicture ? blurred : static_cast<TextureId>(id)}};
            draw.scissor = {std::max(static_cast<int32_t>(command.ClipRect.x), 0),
                            std::max(static_cast<int32_t>(command.ClipRect.y), 0),
                            std::min(static_cast<int32_t>(command.ClipRect.z), static_cast<int32_t>(target.width)),
                            std::min(static_cast<int32_t>(command.ClipRect.w), static_cast<int32_t>(target.height))};
            if (!command.ElemCount || command.UserCallback || draw.scissor.right <= draw.scissor.left ||
                draw.scissor.bottom <= draw.scissor.top)
                continue;
            draw.textures = textures;
            draw.count = command.ElemCount;
            draw.first = command.IdxOffset;
            draw.baseVertex = static_cast<int32_t>(command.VtxOffset);
            m_backend.Draw(draw);
        }
    }
}
} // namespace guide
