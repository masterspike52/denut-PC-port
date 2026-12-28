#include "render/surfaces.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include "render/formats.h"
#include "render/passes.h"

namespace render
{
namespace
{
constexpr uint64_t kSweepFrames = 120;
constexpr uint64_t kUnusedFrames = 600;
constexpr uint32_t kClearColors = 0xF;
constexpr uint32_t kClearDepth = 0x10;
constexpr uint32_t kClearStencil = 0x20;
constexpr uint32_t kResolveSourceMask = 7;
constexpr uint32_t kResolveDepthSource = 4;
constexpr uint32_t kResolveClearColor = 0x100;
constexpr uint32_t kResolveClearDepth = 0x200;
constexpr uint32_t kResolveBriefWords = 0x80000000; // these as in libraries/d3d.h
constexpr uint32_t kResolveRare = 0x40000000;
constexpr uint32_t kShadowDepthFormat = 0x2D200196; // no texture reads these as anything but depth
constexpr uint32_t kPackedDepthFormat = 0x18280186;
constexpr uint32_t kScratchAlignment = 256;
constexpr Format kRampFormat = 11; // R16G16B16A16_UNORM
constexpr uint32_t kRampEntries = 256;
constexpr int32_t kMostFrameRate = 9999;
constexpr double kMostMilliseconds = 999.9;
constexpr int32_t kDotRows = 270; // the height of the picture in the dots of the text over it
constexpr uint32_t kTextLines = 4;
constexpr uint32_t kTextColumns = 16;

// D3D11's numbers.
constexpr uint8_t kCompareAlways = 8;
constexpr uint8_t kStencilReplace = 3;
constexpr uint8_t kFilterLinearNoMips = 0x14;
constexpr uint8_t kAddressClamp = 3;
constexpr BlendTarget kBlendOver = {1, 2, 6, 1, 2, 6, 1, 0xF}; // colours that are multiplied by their alpha already

// b0 of shaders/surfaces.hlsl, for both stages.
struct PassConstants
{
    float color[4]; // for Show, the picture's left, its top, and one over its width and height
    int32_t offset[4];
    float fullDepth;
    int32_t dotSize; // these for Show only: the size of the text's dots in pixels
    int32_t lines;   // of the text, or 0 for none
    int32_t columns; // that any of them has
    uint16_t text[kTextLines][kTextColumns]; // the dots of each letter
};

// 3 dots across and 5 down, from the top left in the highest of 15 bits.
constexpr uint16_t LetterDots(char letter)
{
    switch (letter)
    {
    case '0': return 0b111'101'101'101'111;
    case '1': return 0b010'110'010'010'111;
    case '2': return 0b111'001'111'100'111;
    case '3': return 0b111'001'111'001'111;
    case '4': return 0b101'101'111'001'001;
    case '5': return 0b111'100'111'001'111;
    case '6': return 0b111'100'111'101'111;
    case '7': return 0b111'001'001'001'001;
    case '8': return 0b111'101'111'101'111;
    case '9': return 0b111'101'111'001'111;
    case 'A': return 0b010'101'111'101'101;
    case 'C': return 0b111'100'100'100'111;
    case 'D': return 0b110'101'101'101'110;
    case 'E': return 0b111'100'110'100'111;
    case 'F': return 0b111'100'110'100'100;
    case 'G': return 0b111'100'101'101'111;
    case 'H': return 0b101'101'111'101'101;
    case 'M': return 0b101'111'111'101'101;
    case 'P': return 0b111'101'111'100'100;
    case 'R': return 0b110'101'110'101'101;
    case 'S': return 0b011'100'010'001'110;
    case 'U': return 0b101'101'101'101'111;
    case '.': return 0b000'000'000'000'010;
    case '-': return 0b000'000'111'000'000;
    default: return 0;
    }
}

void AddLine(PassConstants& constants, const char* text)
{
    uint16_t (&line)[kTextColumns] = constants.text[constants.lines++];
    int32_t column = 0;
    for (; column < static_cast<int32_t>(kTextColumns) && text[column]; ++column)
        line[column] = LetterDots(text[column]);
    constants.columns = std::max(constants.columns, column);
}

void AddTimes(PassConstants& constants, const FrameTimes& times)
{
    char text[kTextColumns + 1];
    std::snprintf(text, sizeof(text), "%d FPS", std::min(times.rate, kMostFrameRate));
    AddLine(constants, text);
    const std::pair<const char*, double> parts[] = {
        {"CPU", times.processor}, {"GPU", times.card}, {"SHADERS", times.shaders}};
    for (const auto& [name, milliseconds] : parts)
    {
        if (milliseconds > 0.0)
            std::snprintf(text, sizeof(text), "%-8s%4.1f MS", name, std::min(milliseconds, kMostMilliseconds));
        else
            std::snprintf(text, sizeof(text), "%-8s   -", name);
        AddLine(constants, text);
    }
}

void SetConstants(Backend& backend, const PassConstants& constants, DrawCall* draw)
{
    SetPassConstants(backend, &constants, sizeof(constants), draw);
}

bool IsEmpty(const Rect& rect)
{
    return rect.left >= rect.right || rect.top >= rect.bottom;
}

Rect Clip(const D3DRect& rect, uint32_t width, uint32_t height)
{
    return {std::max(rect.x1, 0), std::max(rect.y1, 0), std::min(rect.x2, static_cast<int32_t>(width)),
            std::min(rect.y2, static_cast<int32_t>(height))};
}

bool Covers(const Rect& rect, uint32_t width, uint32_t height)
{
    return rect.left <= 0 && rect.top <= 0 && rect.right >= static_cast<int32_t>(width) &&
           rect.bottom >= static_cast<int32_t>(height);
}

bool IsDirect(const TextureCache::Place& place) // whether it can be drawn to as it is
{
    return place.desc.target && !place.level && !place.slice;
}

std::string_view CopyShaderOf(const Loan& source)
{
    const bool isSampled = source.samples > 1;
    switch (source.kind)
    {
    case LoanKind::Average: return isSampled ? "surfaces.Average" : "surfaces.Copy";
    case LoanKind::Depth: return isSampled ? "surfaces.FirstSample" : "surfaces.Copy";
    case LoanKind::Words: return isSampled ? "surfaces.PackFirstDepth" : "surfaces.PackDepth";
    default: return "surfaces.Copy";
    }
}
} // namespace

Surfaces::Key Surfaces::KeyOf(const SurfaceInfo& info)
{
    const Format format = IsDepthFormat(info.format) ? kDepthFormat : TargetFormat(info.format);
    return {info.base, info.width, info.height, format, info.samples};
}

Surfaces::Surface* Surfaces::Find(const SurfaceInfo& info)
{
    const Key key = KeyOf(info);
    if (!info.width || !info.height || !key.format)
        return nullptr;
    Surface& surface = m_surfaces[key];
    surface.frame = m_frame;
    if (surface.texture == TextureId::None)
        m_allowance.Use([&] { Grow(key, surface, info.width, info.height); });
    return surface.texture == TextureId::None ? nullptr : &surface;
}

// What a multisampled or a depth surface had is lost, since those can only be copied to one of the same size.
void Surfaces::Grow(const Key& key, Surface& surface, uint32_t width, uint32_t height)
{
    width = std::max(width, surface.width);
    height = std::max(height, surface.height);
    if (surface.texture != TextureId::None && width == surface.width && height == surface.height)
        return;
    const TextureDesc desc{key.format, TextureKind::Flat, width, height, 1, 1, key.samples, true};
    const TextureId texture = m_backend.CreateTexture(desc);
    if (surface.texture != TextureId::None)
    {
        m_textures.Settle(surface.texture, true);
        const Rect old{0, 0, static_cast<int32_t>(surface.width), static_cast<int32_t>(surface.height)};
        if (key.samples == 1 && key.format != kDepthFormat && texture != TextureId::None)
            m_backend.CopyTexture(texture, 0, 0, 0, 0, surface.texture, 0, 0, old);
        m_backend.DestroyTexture(surface.texture);
    }
    surface.texture = texture;
    surface.width = width;
    surface.height = height;
}

bool Surfaces::Bind(const TargetStates& targets, uint32_t writes, BoundTargets* bound)
{
    static_assert(std::has_unique_object_representations_v<SurfaceInfo>);
    if (m_lastBind.set && m_lastBind.writes == writes &&
        !std::memcmp(m_lastBind.targets.colors, targets.colors, sizeof(targets.colors)) &&
        !std::memcmp(&m_lastBind.targets.depth, &targets.depth, sizeof(targets.depth)))
    {
        *bound = m_lastBind.bound;
        return true;
    }
    m_lastBind.set = false;
    *bound = {};
    Surface* surfaces[kMaxTargets + 1] = {};
    const SurfaceInfo* infos[kMaxTargets + 1] = {};
    const uint32_t leftOut = m_allowance.LeftOut();
    for (uint32_t i = 0; i <= kMaxTargets; ++i)
    {
        infos[i] = i < kMaxTargets ? &targets.colors[i] : &targets.depth;
        surfaces[i] = Find(*infos[i]);
        if (!surfaces[i])
            continue;
        if (!bound->samples)
            bound->samples = infos[i]->samples;
        else if (bound->samples != infos[i]->samples) // the first surface's decide
            surfaces[i] = nullptr;
    }
    for (const Surface* const surface : surfaces)
    {
        if (!surface)
            continue;
        bound->width = std::max(bound->width, surface->width);
        bound->height = std::max(bound->height, surface->height);
    }
    if (!bound->width || m_allowance.LeftOut() != leftOut)
        return false;

    for (uint32_t i = 0; i <= kMaxTargets; ++i)
    {
        if (!surfaces[i])
            continue;
        const Key key = KeyOf(*infos[i]);
        Grow(key, *surfaces[i], bound->width, bound->height); // so that they're all of one size
        if (writes & (1u << i))
            m_textures.Settle(surfaces[i]->texture);
        if (i == kMaxTargets)
        {
            bound->depth = surfaces[i]->texture;
            bound->depthFormat = key.format;
            continue;
        }
        bound->colors[i] = surfaces[i]->texture;
        bound->formats[i] = key.format;
        const auto last = m_lastUses.find(key.base);
        if (last != m_lastUses.end() && last->second.cleared && last->second.key != key)
        {
            m_textures.Settle(surfaces[i]->texture);
            m_backend.ClearColor(surfaces[i]->texture, last->second.color);
            last->second.key = key;
        }
        if (writes & (1u << i))
            m_lastUses[key.base] = {key, false, {}};
    }
    bound->isTiled = IsTiled(targets);
    m_lastBind = {true, targets, writes, *bound};
    return true;
}

bool Surfaces::SettleReads(const BoundTargets& bound, std::span<const TextureBinding> textures)
{
    bool isAny = false;
    for (const TextureBinding& binding : textures)
    {
        if (binding.texture == TextureId::None ||
            std::ranges::find(bound.colors, binding.texture) == std::end(bound.colors))
            continue;
        m_textures.Settle(binding.texture);
        isAny = true;
    }
    return isAny;
}

void Surfaces::DepthDrawn(const D3DTexture& texture, const BoundTargets& bound)
{
    m_textures.Relend(texture, bound.depth);
    m_lastBind.set = false;
}

void Surfaces::PrepareToShare(const BoundTargets& bound)
{
    for (const TextureId colour : bound.colors)
    {
        if (colour != TextureId::None)
            m_textures.Settle(colour);
    }
    if (bound.depth != TextureId::None)
        m_textures.Settle(bound.depth);
}

TextureId Surfaces::Trade(const Key& key, const Surface& surface)
{
    return m_textures.Trade(surface.texture, {key.format, TextureKind::Flat, surface.width, surface.height, 1, 1,
                                              key.samples, true});
}

void Surfaces::SetFrameSize(const TargetStates& targets, uint32_t width, uint32_t height)
{
    m_lastBind.set = false;
    for (const SurfaceInfo* const info : {&targets.colors[0], &targets.depth})
    {
        Surface* const surface = Find(*info);
        if (!surface)
            continue;
        surface->tiled = true;
        Grow(KeyOf(*info), *surface, width, height);
    }
}

bool Surfaces::IsTiled(const TargetStates& targets) const
{
    const SurfaceInfo& info = targets.colors[0].width ? targets.colors[0] : targets.depth;
    const auto found = m_surfaces.find(KeyOf(info));
    return found != m_surfaces.end() && found->second.tiled;
}

void Surfaces::ClearColor(const SurfaceInfo& info, const float (&color)[4], std::span<const Rect> rects)
{
    Surface* const surface = Find(info);
    if (!surface)
        return;
    const Key key = KeyOf(info);
    // It counts as whole when it covers the part of the surface that the game knows about.
    LastUse& last = m_lastUses[key.base];
    last = {key, rects.empty() || Covers(rects.front(), info.width, info.height), {}};
    std::copy(std::begin(color), std::end(color), last.color);
    if (rects.empty() || Covers(rects.front(), surface->width, surface->height))
    {
        surface->texture = Trade(key, *surface);
        m_backend.ClearColor(surface->texture, color);
        return;
    }

    m_textures.Settle(surface->texture);
    PassConstants constants{};
    std::copy(std::begin(color), std::end(color), constants.color);
    for (const Rect& rect : rects)
    {
        if (IsEmpty(rect))
            continue;
        DrawCall draw = MakePass(rect);
        draw.pipeline.vertex = m_shaders.Get("surfaces.FullVertex");
        draw.pipeline.pixel = m_shaders.Get("surfaces.Fill");
        draw.pipeline.targets[0] = key.format;
        draw.pipeline.blend[0].writeMask = 0xF;
        draw.pipeline.samples = key.samples;
        draw.targets[0] = surface->texture;
        SetConstants(m_backend, constants, &draw);
        m_backend.Draw(draw);
    }
}

void Surfaces::ClearDepth(const SurfaceInfo& info, bool depth, bool stencil, float z, uint8_t value,
                          std::span<const Rect> rects)
{
    Surface* const surface = Find(info);
    if (!surface || (!depth && !stencil))
        return;
    m_textures.Settle(surface->texture);
    z = std::clamp(z, 0.0f, 1.0f);
    if (rects.empty() || Covers(rects.front(), surface->width, surface->height))
    {
        m_backend.ClearDepth(surface->texture, depth, stencil, z, value);
        return;
    }
    for (const Rect& rect : rects)
    {
        if (IsEmpty(rect))
            continue;
        DrawCall draw = MakePass(rect);
        draw.pipeline.vertex = m_shaders.Get("surfaces.FullVertex");
        draw.pipeline.depthTarget = kDepthFormat;
        draw.pipeline.samples = info.samples;
        draw.pipeline.depthEnable = depth;
        draw.pipeline.depthWrite = depth;
        draw.pipeline.stencilEnable = stencil;
        draw.pipeline.stencilReadMask = 0xFF;
        draw.pipeline.stencilWriteMask = 0xFF;
        draw.pipeline.front = {kStencilReplace, kStencilReplace, kStencilReplace, kCompareAlways};
        draw.pipeline.back = draw.pipeline.front;
        draw.depthTarget = surface->texture;
        draw.stencilRef = value;
        SetConstants(m_backend, {.fullDepth = z}, &draw);
        m_backend.Draw(draw);
    }
}

void Surfaces::Clear(const ClearCommand& clear)
{
    m_lastBind.set = false;
    if (clear.discards)
    {
        const auto discard = [&](const SurfaceInfo& info)
        {
            if (Surface* const surface = Find(info))
            {
                surface->texture = Trade(KeyOf(info), *surface);
                m_backend.Discard(surface->texture);
            }
        };
        for (uint32_t i = 0; i < kMaxTargets; ++i)
        {
            if (clear.flags & kClearColors & (1u << i))
                discard(clear.targets.colors[i]);
        }
        if (clear.flags & kClearDepth)
            discard(clear.targets.depth);
        return;
    }
    std::vector<Rect> rects;
    for (const D3DRect& rect : clear.rects)
        rects.push_back(Clip(rect, INT32_MAX, INT32_MAX));
    const auto within = [&](const SurfaceInfo& info)
    {
        std::vector<Rect> clipped = rects;
        const Surface* const surface = Find(info);
        for (Rect& rect : clipped)
        {
            rect.right = std::min(rect.right, surface ? static_cast<int32_t>(surface->width) : 0);
            rect.bottom = std::min(rect.bottom, surface ? static_cast<int32_t>(surface->height) : 0);
        }
        return clipped;
    };
    for (uint32_t i = 0; i < kMaxTargets; ++i)
    {
        if (clear.flags & kClearColors & (1u << i))
            ClearColor(clear.targets.colors[i], clear.color, within(clear.targets.colors[i]));
    }
    if (clear.flags & (kClearDepth | kClearStencil))
        ClearDepth(clear.targets.depth, (clear.flags & kClearDepth) != 0, (clear.flags & kClearStencil) != 0,
                   clear.depth, static_cast<uint8_t>(clear.stencil), within(clear.targets.depth));
}

// Kept for copies to what can't be drawn to: a cube's faces, slices and lower levels.
TextureId Surfaces::Scratch(Format format, uint32_t width, uint32_t height)
{
    const auto round = [](uint32_t size) { return (size + kScratchAlignment - 1) & ~(kScratchAlignment - 1); };
    width = round(width);
    height = round(height);
    ScratchTexture& scratch = m_scratch[{format, uint64_t{width} << 32 | height}];
    scratch.frame = m_frame;
    if (scratch.texture == TextureId::None)
        scratch.texture = m_backend.CreateTexture({format, TextureKind::Flat, width, height, 1, 1, 1, true});
    return scratch.texture;
}

void Surfaces::DrawInto(const TextureCache::Place& place, const Rect& rect, const Loan& source, int32_t offsetX,
                        int32_t offsetY)
{
    const bool direct = IsDirect(place);
    const Rect area = direct ? rect : Rect{0, 0, rect.right - rect.left, rect.bottom - rect.top};
    const TextureId target =
        direct ? place.texture
               : Scratch(place.desc.format, static_cast<uint32_t>(area.right), static_cast<uint32_t>(area.bottom));
    if (!direct)
    {
        offsetX += rect.left;
        offsetY += rect.top;
    }

    DrawCall draw = MakePass(area);
    draw.pipeline.vertex = m_shaders.Get("surfaces.FullVertex");
    draw.pipeline.pixel = m_shaders.Get(CopyShaderOf(source));
    draw.pipeline.targets[0] = place.desc.format;
    draw.pipeline.blend[0].writeMask = 0xF;
    draw.targets[0] = target;
    if (!direct || Covers(rect, place.desc.width, place.desc.height))
        m_backend.Discard(target);
    SetConstants(m_backend, {.offset = {offsetX, offsetY, source.isFloat ? 1 : 0}}, &draw);
    const bool isSampled = source.samples > 1;
    const TextureBinding bindings[] = {
        {Stage::Pixel, isSampled ? ViewKind::Multisample : ViewKind::Flat, 0, 0, source.surface},
        {Stage::Pixel, isSampled ? ViewKind::StencilMultisample : ViewKind::Stencil, 1, 0, source.surface},
    };
    draw.textures = std::span(bindings, source.kind == LoanKind::Words ? 2 : 1);
    m_backend.Draw(draw);
    if (!direct)
        m_backend.CopyTexture(place.texture, place.slice, place.level, static_cast<uint32_t>(rect.left),
                              static_cast<uint32_t>(rect.top), target, 0, 0, area);
}

void Surfaces::MakeCopy(const Loan& loan, TextureId to, const TextureDesc& desc)
{
    if (loan.kind == LoanKind::Average)
        m_backend.ResolveTexture(to, loan.surface);
    else
        DrawInto({to, 0, 0, desc}, {0, 0, static_cast<int32_t>(desc.width), static_cast<int32_t>(desc.height)}, loan, 0, 0);
}

void Surfaces::ResolveColor(const ResolveCommand& resolve, const SurfaceInfo& info, const Rect& source)
{
    const Surface* const surface = Find(info);
    const Rect dest{resolve.destX, resolve.destY, resolve.destX + source.right - source.left,
                    resolve.destY + source.bottom - source.top};
    const int32_t levelWidth = std::max(resolve.dest.width >> resolve.destLevel, 1);
    const int32_t levelHeight = std::max(resolve.dest.height >> resolve.destLevel, 1);
    const bool whole = !dest.left && !dest.top && dest.right == levelWidth && dest.bottom == levelHeight;
    const Key key = KeyOf(info);
    Loan loan{surface->texture, key.samples, key.samples > 1 ? LoanKind::Average : LoanKind::Same};
    loan.isRare = (resolve.flags & kResolveRare) != 0;
    const TextureDesc desc{key.format, TextureKind::Flat, surface->width, surface->height, 1, 1, key.samples, true};
    TextureCache::Place place = {};
    if (!whole || source.left || source.top || !m_textures.Lend(resolve.dest, loan, desc))
    {
        if (!m_textures.FindPlace(resolve.dest, resolve.destSlice, resolve.destLevel, !whole, &place))
            return;
        if (key.format == place.desc.format && key.samples == 1)
            m_backend.CopyTexture(place.texture, place.slice, place.level, static_cast<uint32_t>(dest.left),
                                  static_cast<uint32_t>(dest.top), surface->texture, 0, 0, source);
        else if (TargetFormat(resolve.dest.d3dFormat))
            DrawInto(place, dest, loan, source.left - dest.left, source.top - dest.top);
        else
            return;
    }
    m_textures.Drawn({&resolve.dest, 1}, resolve.destSlice, resolve.destLevel);
}

// Textures of depth formats hold the depth alone. The words the Xbox has there go to a second one, for the game's
// headers of a colour format at the same address.
void Surfaces::ResolveDepth(const ResolveCommand& resolve, const SurfaceInfo& info, const Rect& source)
{
    const Surface* const surface = Find(info);
    const Rect dest{resolve.destX, resolve.destY, resolve.destX + source.right - source.left,
                    resolve.destY + source.bottom - source.top};
    const int32_t levelWidth = std::max(resolve.dest.width >> resolve.destLevel, 1);
    const int32_t levelHeight = std::max(resolve.dest.height >> resolve.destLevel, 1);
    const bool whole = !dest.left && !dest.top && dest.right == levelWidth && dest.bottom == levelHeight;
    const bool isShadow = resolve.dest.d3dFormat == kShadowDepthFormat; // each goes over the one before
    const bool canLend = whole && !source.left && !source.top && !isShadow;
    const TextureDesc desc{kDepthFormat, TextureKind::Flat, surface->width, surface->height, 1, 1, info.samples, true};

    // What ends a loan has the lock that making a shader takes, so those it needs are made before.
    if (canLend)
    {
        for (const char* const shader : {"surfaces.FullVertex", "surfaces.Copy", "surfaces.FirstSample",
                                         "surfaces.PackDepth", "surfaces.PackFirstDepth"})
            m_shaders.Get(shader);
    }

    D3DTexture headers[2] = {};
    uint32_t count = 0;
    const auto give = [&](const D3DTexture& header, const Loan& loan)
    {
        TextureCache::Place place = {};
        if (!canLend || !m_textures.Lend(header, loan, desc))
        {
            if (!m_textures.FindPlace(header, resolve.destSlice, resolve.destLevel, !whole, &place))
                return;
            DrawInto(place, dest, loan, source.left - dest.left, source.top - dest.top);
        }
        headers[count++] = header;
    };
    FormatInfo packed = {};
    GetFormatInfo(kPackedDepthFormat, &packed);
    if (resolve.dest.format != packed.dxgi)
        give(resolve.dest, {surface->texture, info.samples, LoanKind::Depth});
    if (!isShadow)
    {
        D3DTexture header = resolve.dest;
        header.d3dFormat = kPackedDepthFormat;
        header.format = packed.dxgi;
        const bool isBrief = count && resolve.flags & kResolveBriefWords;
        give(header, {surface->texture, info.samples, LoanKind::Words, IsFloatDepthFormat(info.format), isBrief});
    }
    m_textures.Drawn(std::span(headers, count), resolve.destSlice, resolve.destLevel);
}

void Surfaces::Resolve(const ResolveCommand& resolve)
{
    m_lastBind.set = false;
    const uint32_t from = resolve.flags & kResolveSourceMask;
    const bool isDepth = from == kResolveDepthSource;
    const SurfaceInfo& info = isDepth ? resolve.targets.depth : resolve.targets.colors[from & 3];
    if (const Surface* const surface = Find(info))
    {
        const int32_t width = std::max(resolve.dest.width >> resolve.destLevel, 1);
        const int32_t height = std::max(resolve.dest.height >> resolve.destLevel, 1);
        const D3DRect asked = resolve.hasSource ? resolve.source : D3DRect{0, 0, width, height};
        Rect source = Clip(asked, surface->width, surface->height);
        source.left = std::max(source.left, asked.x1 - std::min(resolve.destX, 0));
        source.top = std::max(source.top, asked.y1 - std::min(resolve.destY, 0));
        source.right = std::min(source.right, asked.x1 + width - resolve.destX);
        source.bottom = std::min(source.bottom, asked.y1 + height - resolve.destY);
        if (!IsEmpty(source))
        {
            ResolveCommand clipped = resolve;
            clipped.destX += source.left - asked.x1;
            clipped.destY += source.top - asked.y1;
            if (isDepth)
                ResolveDepth(clipped, info, source);
            else
                ResolveColor(clipped, info, source);
        }
        if (resolve.flags & kResolveClearColor)
        {
            const Rect cleared = Clip(asked, surface->width, surface->height);
            const SurfaceInfo& color = resolve.targets.colors[isDepth ? 0 : from & 3];
            ClearColor(color, resolve.clearColor, {&cleared, 1});
        }
        if (resolve.flags & kResolveClearDepth)
        {
            const Rect cleared = Clip(asked, surface->width, surface->height);
            ClearDepth(resolve.targets.depth, true, true, resolve.clearDepth,
                       static_cast<uint8_t>(resolve.clearStencil), {&cleared, 1});
        }
    }
}

void Surfaces::Show(TextureId texture, uint32_t width, uint32_t height, const uint16_t (&ramp)[256][4],
                    uint32_t rampVersion, const FrameTimes* times)
{
    const TextureId window = m_backend.BackBuffer();
    if (window == TextureId::None)
        return;
    const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    m_backend.ClearColor(window, black);
    uint32_t windowWidth = 0;
    uint32_t windowHeight = 0;
    m_backend.BackBufferSize(&windowWidth, &windowHeight);
    if (texture == TextureId::None || !windowWidth || !windowHeight)
        return;

    if (m_ramp == TextureId::None)
        m_ramp = m_backend.CreateTexture({kRampFormat, TextureKind::Flat, kRampEntries, 1, 1, 1, 1, false});
    if (m_rampVersion != rampVersion)
    {
        m_backend.WriteTexture(m_ramp, 0, 0, ramp, sizeof(ramp), sizeof(ramp));
        m_rampVersion = rampVersion;
    }

    // The picture's shape is the window's but for a rounding, which mustn't leave lines at the edges.
    constexpr float kSameShape = 1.01f;
    const float across = static_cast<float>(windowWidth) / static_cast<float>(width);
    const float down = static_cast<float>(windowHeight) / static_cast<float>(height);
    const float scale = std::min(across, down);
    const bool fills = std::max(across, down) < scale * kSameShape;
    const auto shownWidth = static_cast<int32_t>(static_cast<float>(width) * (fills ? across : scale) + 0.5f);
    const auto shownHeight = static_cast<int32_t>(static_cast<float>(height) * (fills ? down : scale) + 0.5f);
    const int32_t left = (static_cast<int32_t>(windowWidth) - shownWidth) / 2;
    const int32_t top = (static_cast<int32_t>(windowHeight) - shownHeight) / 2;
    DrawCall draw = MakePass({left, top, left + shownWidth, top + shownHeight});
    draw.pipeline.vertex = m_shaders.Get("surfaces.FullVertex");
    draw.pipeline.pixel = m_shaders.Get("surfaces.Show");
    draw.pipeline.targets[0] = kBackBufferFormat;
    draw.pipeline.blend[0].writeMask = 0xF;
    draw.targets[0] = window;
    PassConstants constants{.color = {static_cast<float>(left), static_cast<float>(top),
                                      1.0f / static_cast<float>(shownWidth), 1.0f / static_cast<float>(shownHeight)},
                            .dotSize = std::max(shownHeight / kDotRows, 1)};
    if (times)
        AddTimes(constants, *times);
    SetConstants(m_backend, constants, &draw);
    const TextureBinding textures[] = {{Stage::Pixel, ViewKind::Flat, 0, 0, texture},
                                       {Stage::Pixel, ViewKind::Flat, 1, 0, m_ramp}};
    SamplerState smooth{};
    smooth.filter = kFilterLinearNoMips;
    std::fill(std::begin(smooth.address), std::end(smooth.address), kAddressClamp);
    const SamplerBinding samplers[] = {{Stage::Pixel, 0, smooth}};
    draw.textures = textures;
    draw.samplers = samplers;
    m_backend.Draw(draw);
    for (uint32_t i = 0; i < static_cast<uint32_t>(PanelPlace::Count); ++i)
        ShowPanel(static_cast<PanelPlace>(i), window, windowWidth, windowHeight);
}

void Surfaces::ShowPanel(PanelPlace place, TextureId window, uint32_t windowWidth, uint32_t windowHeight)
{
    PanelTexture& shown = m_panels[static_cast<size_t>(place)];
    std::shared_ptr<const Panel> panel = ShownPanel(place);
    if (!panel && !shown.panel)
        return;
    const bool isSameSize =
        panel && shown.panel && panel->width == shown.panel->width && panel->height == shown.panel->height;
    if (!isSameSize && shown.texture != TextureId::None)
        m_backend.DestroyTexture(std::exchange(shown.texture, TextureId::None));
    const bool isNew = panel != shown.panel;
    shown.panel = panel;
    if (!panel)
        return;
    if (shown.texture == TextureId::None)
        shown.texture = m_backend.CreateTexture(
            {kBackBufferFormat, TextureKind::Flat, panel->width, panel->height, 1, 1, 1, false});
    const auto pitch = static_cast<uint32_t>(panel->width * sizeof(uint32_t));
    if (isNew)
        m_backend.WriteTexture(shown.texture, 0, 0, panel->pixels.data(), pitch, pitch * panel->height);

    const Rect area = Clip({panel->left, panel->top, panel->left + static_cast<int32_t>(panel->width),
                            panel->top + static_cast<int32_t>(panel->height)},
                           windowWidth, windowHeight);
    if (IsEmpty(area))
        return;
    DrawCall draw = MakePass(area);
    draw.pipeline.vertex = m_shaders.Get("surfaces.FullVertex");
    draw.pipeline.pixel = m_shaders.Get("surfaces.Copy");
    draw.pipeline.targets[0] = kBackBufferFormat;
    draw.pipeline.blend[0] = kBlendOver;
    draw.targets[0] = window;
    draw.waits = false; // it's there for long enough
    SetConstants(m_backend, {.offset = {-panel->left, -panel->top}}, &draw);
    const TextureBinding textures[] = {{Stage::Pixel, ViewKind::Flat, 0, 0, shown.texture}};
    draw.textures = textures;
    m_backend.Draw(draw);
}

void Surfaces::EndFrame(bool ages)
{
    m_lastBind.set = false;
    if (!ages || ++m_frame % kSweepFrames)
        return;
    const auto isOver = [&](const auto& entry)
    {
        if (m_frame - entry.second.frame < kUnusedFrames)
            return false;
        m_backend.DestroyTexture(entry.second.texture);
        return true;
    };
    for (const auto& [key, surface] : m_surfaces)
    {
        if (m_frame - surface.frame >= kUnusedFrames)
            m_textures.Settle(surface.texture, true);
    }
    std::erase_if(m_surfaces, isOver);
    std::erase_if(m_scratch, isOver);
}
} // namespace render
