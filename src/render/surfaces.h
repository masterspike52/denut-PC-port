#pragma once

#include <compare>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

#include "render/backend.h"
#include "render/copy_allowance.h"
#include "render/draw_state.h"
#include "render/panels.h"
#include "render/shader_library.h"
#include "render/texture_cache.h"

namespace render
{
struct BoundTargets
{
    TextureId colors[kMaxTargets];
    TextureId depth;
    Format formats[kMaxTargets]; // 0 for none
    Format depthFormat;
    uint32_t samples;
    uint32_t width; // that all of them have
    uint32_t height;
    bool isTiled; // they hold the whole screen, which the game renders a tile at a time
};

// The frame rate, and the milliseconds that a frame takes the processor and a picture the graphics card.
struct FrameTimes
{
    int32_t rate = 0;
    double processor = 0.0;
    double card = 0.0; // 0 while it isn't known, as with the next
    double shaders = 0.0; // what the draws are of that
};

// The Xbox's EDRAM: a texture of its own for each surface that's drawn to, and what the game does with whole ones.
class Surfaces : LoanEnder
{
public:
    Surfaces(Backend& backend, CopyAllowance& allowance, ShaderObjects& shaders, TextureCache& textures)
        : m_backend(backend), m_allowance(allowance), m_shaders(shaders), m_textures(textures)
    {
        textures.SetLoanEnder(this);
    }

    // False when there's nothing to draw to. writes says which colours and the depth, in bit 4, the draw will change.
    bool Bind(const TargetStates& targets, uint32_t writes, BoundTargets* bound);
    // Whether any of the textures was one of the colours themselves, which the backend doesn't read in place as it does a
    // depth that isn't written. If so, they have to be found again.
    bool SettleReads(const BoundTargets& bound, std::span<const TextureBinding> textures);
    void DepthDrawn(const D3DTexture& texture, const BoundTargets& bound); // the whole of what the texture has
    // Before several threads draw to what Bind gave, and may each find that a texture has yet to be copied.
    void PrepareToShare(const BoundTargets& bound);

    // The game renders the screen a tile at a time into surfaces of a tile's size, which hold the whole of it here.
    void SetFrameSize(const TargetStates& targets, uint32_t width, uint32_t height);

    void Clear(const ClearCommand& clear);
    void Resolve(const ResolveCommand& resolve);

    // Shows a texture in the window, with its shape kept, and the times over it unless they're null.
    // ramp has 256 entries of a value for red, green and blue.
    void Show(TextureId texture, uint32_t width, uint32_t height, const uint16_t (&ramp)[256][4], uint32_t rampVersion,
              const FrameTimes* times);

    void EndFrame(bool ages); // what isn't used gets older only when ages is set

private:
    struct Key
    {
        uint32_t base;
        uint32_t width;
        uint32_t height;
        Format format;
        uint32_t samples;

        auto operator<=>(const Key&) const = default;
    };

    struct Surface
    {
        TextureId texture = TextureId::None;
        uint32_t width = 0; // at least the key's
        uint32_t height = 0;
        bool tiled = false;
        uint64_t frame = 0;
    };

    struct ScratchTexture
    {
        TextureId texture = TextureId::None;
        uint64_t frame = 0;
    };

    struct PanelTexture
    {
        TextureId texture = TextureId::None;
        std::shared_ptr<const Panel> panel; // what's in it
    };

    // What last happened at a place in EDRAM. A clear shows in the other surfaces there, which the game counts on.
    struct LastUse
    {
        Key key;
        bool cleared;
        float color[4];
    };

    // What Bind last gave. It's the same for the same targets until something else happens to the surfaces.
    struct LastBind
    {
        bool set = false;
        TargetStates targets;
        uint32_t writes;
        BoundTargets bound;
    };

    static Key KeyOf(const SurfaceInfo& info);
    Surface* Find(const SurfaceInfo& info);
    bool IsTiled(const TargetStates& targets) const;
    void Grow(const Key& key, Surface& surface, uint32_t width, uint32_t height);
    void ClearColor(const SurfaceInfo& info, const float (&color)[4], std::span<const Rect> rects);
    void ClearDepth(const SurfaceInfo& info, bool depth, bool stencil, float z, uint8_t value,
                    std::span<const Rect> rects);
    void MakeCopy(const Loan& loan, TextureId to, const TextureDesc& desc) override;
    TextureId Trade(const Key& key, const Surface& surface); // see TextureCache's
    // The offset is from the place's pixels to the source's.
    void DrawInto(const TextureCache::Place& place, const Rect& rect, const Loan& source, int32_t offsetX,
                  int32_t offsetY);
    void ResolveColor(const ResolveCommand& resolve, const SurfaceInfo& info, const Rect& source);
    void ResolveDepth(const ResolveCommand& resolve, const SurfaceInfo& info, const Rect& source);
    TextureId Scratch(Format format, uint32_t width, uint32_t height);
    void ShowPanel(PanelPlace place, TextureId window, uint32_t windowWidth, uint32_t windowHeight);

    Backend& m_backend;
    CopyAllowance& m_allowance;
    ShaderObjects& m_shaders;
    TextureCache& m_textures;
    std::map<Key, Surface> m_surfaces;
    std::map<uint32_t, LastUse> m_lastUses; // of colours, by the tile they start at
    LastBind m_lastBind{};
    std::map<std::pair<Format, uint64_t>, ScratchTexture> m_scratch;
    TextureId m_ramp = TextureId::None;
    uint32_t m_rampVersion = 0;
    PanelTexture m_panels[static_cast<size_t>(PanelPlace::Count)];
    uint64_t m_frame = 0;
};
} // namespace render
