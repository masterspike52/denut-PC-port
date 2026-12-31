#include <algorithm>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "xui/render.h"
#include "xui/render_dc.h"

using namespace xui;

namespace
{
class TextureObject final : public XuiD3DTexture // vtable 0x82001460
{
public:
    explicit TextureObject(D3DTexture* texture) : m_texture(texture)
    {
        D3DResource_AddRef(m_texture);
    }
    uint32_t AddRef() override
    {
        return ++m_references;
    }
    uint32_t Release() override
    {
        const uint32_t left = --m_references;
        if (!left)
        {
            D3DResource_Release(m_texture);
            delete this;
        }
        return left;
    }
    D3DTexture* GetBaseTexture() override
    {
        return m_texture;
    }

private:
    std::atomic<uint32_t> m_references = 1;
    D3DTexture* m_texture; // 0x08
};

struct CachedTexture // a texture several brushes share, by its name or its gradient's stops
{
    int32_t references;
    XuiD3DTexture* texture;
    XuiTextureInfo info;
    std::vector<XuiGradientStop> stops;
};

// The Xbox can also limit the unused textures' size, which this game never asks for.
class TextureCache
{
public:
    // The entry with a reference more for the caller, and its texture with one, or null.
    CachedTexture* Find(const char16_t* name, XuiD3DTexture** texture, XuiTextureInfo* info)
    {
        const std::scoped_lock lock(m_mutex);
        const auto found = m_named.find(Folded(name));
        if (found == m_named.end())
            return nullptr;
        *info = found->second->info;
        return Use(found->second.get(), texture);
    }

    CachedTexture* FindGradient(const XuiGradientStop* stops, int32_t count, XuiD3DTexture** texture)
    {
        const std::scoped_lock lock(m_mutex);
        for (const auto& gradient : m_gradients)
        {
            if (std::equal(gradient->stops.begin(), gradient->stops.end(), stops, stops + count,
                           [](const XuiGradientStop& a, const XuiGradientStop& b)
                           { return a.colour == b.colour && a.position == b.position; }))
                return Use(gradient.get(), texture);
        }
        return nullptr;
    }

    // 1 when the name is there already; the entry gets a reference either way.
    int32_t Add(const char16_t* name, XuiD3DTexture* texture, const XuiTextureInfo& info, CachedTexture** entry)
    {
        if (!name || !*name)
            return kXuiErrorArgument;
        const std::scoped_lock lock(m_mutex);
        std::unique_ptr<CachedTexture>& place = m_named[Folded(name)];
        const bool isNew = !place;
        if (isNew)
        {
            place.reset(new CachedTexture{0, texture, info, {}});
            texture->AddRef();
        }
        ++place->references;
        *entry = place.get();
        return isNew ? 0 : 1;
    }

    CachedTexture* AddGradient(const XuiGradientStop* stops, int32_t count, XuiD3DTexture* texture)
    {
        const std::scoped_lock lock(m_mutex);
        m_gradients.emplace_back(new CachedTexture{1, texture, {}, {stops, stops + count}});
        texture->AddRef();
        return m_gradients.back().get();
    }

    // With free set, one that nothing uses any more goes at once.
    void Release(const void* handle, bool free)
    {
        const std::scoped_lock lock(m_mutex);
        const auto named = std::find_if(m_named.begin(), m_named.end(),
                                        [handle](const auto& entry) { return entry.second.get() == handle; });
        if (named != m_named.end())
        {
            if (Unuse(*named->second) && free)
            {
                named->second->texture->Release();
                m_named.erase(named);
            }
            return;
        }
        const auto gradient = std::find_if(m_gradients.begin(), m_gradients.end(),
                                           [handle](const auto& entry) { return entry.get() == handle; });
        if (gradient != m_gradients.end() && Unuse(**gradient) && free)
        {
            (*gradient)->texture->Release();
            m_gradients.erase(gradient);
        }
    }

    void FreeUnused()
    {
        const std::scoped_lock lock(m_mutex);
        for (auto i = m_named.begin(); i != m_named.end();)
        {
            if (i->second->references > 0)
            {
                ++i;
                continue;
            }
            i->second->texture->Release();
            i = m_named.erase(i);
        }
        for (auto i = m_gradients.begin(); i != m_gradients.end();)
        {
            if ((*i)->references > 0)
            {
                ++i;
                continue;
            }
            (*i)->texture->Release();
            i = m_gradients.erase(i);
        }
    }

private:
    static std::u16string Folded(const char16_t* name)
    {
        std::u16string folded(name);
        for (char16_t& c : folded)
        {
            if (c >= u'A' && c <= u'Z')
                c = static_cast<char16_t>(c + (u'a' - u'A'));
        }
        return folded;
    }
    static CachedTexture* Use(CachedTexture* entry, XuiD3DTexture** texture)
    {
        ++entry->references;
        entry->texture->AddRef();
        *texture = entry->texture;
        return entry;
    }
    static bool Unuse(CachedTexture& entry)
    {
        if (entry.references > 0)
            --entry.references;
        return !entry.references;
    }

    std::mutex m_mutex;
    std::unordered_map<std::u16string, std::unique_ptr<CachedTexture>> m_named;
    std::vector<std::unique_ptr<CachedTexture>> m_gradients;
};

TextureCache& Cache()
{
    static TextureCache cache;
    return cache;
}

constexpr uint32_t kBrushConstants = 9; // of the fill's vertex shader: the offset, then two rows

class Brush
{
public:
    Brush() = default;
    Brush(const Brush&) = delete;
    Brush& operator=(const Brush&) = delete;
    virtual ~Brush() = default;
    // vf2. The matrix is transposed, as is the brush's own.
    virtual int32_t Select(DeviceContext& dc, uint32_t flags, const Matrix44& matrix) = 0;
    virtual void GetSize(uint32_t* width, uint32_t* height) const // vf5
    {
        *width = 1;
        *height = 1;
    }

    Matrix44 matrix = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
};

void SetBrushMatrix(DeviceContext& dc, const Matrix44& matrix, float centre)
{
    const float constants[3][4] = {
        {matrix.r[0].w - centre, matrix.r[1].w - centre, matrix.r[2].w, 0.0f},
        {matrix.r[0].x, matrix.r[0].y, matrix.r[0].z, 0.0f},
        {matrix.r[1].x, matrix.r[1].y, matrix.r[1].z, 0.0f},
    };
    D3DDevice_SetVertexShaderConstantF(dc.device, kBrushConstants, constants[0], 3, 0);
}

class SolidBrush final : public Brush // vtable 0x820683B0
{
public:
    explicit SolidBrush(uint32_t colour) : m_colour(colour)
    {
    }
    int32_t Select(DeviceContext& dc, uint32_t, const Matrix44&) override
    {
        float colour[4];
        ColourOf(m_colour, colour);
        SetPixelShader(dc, kSolidPixelShader);
        D3DDevice_SetPixelShaderConstantF(dc.device, 0, colour, 1, 0);
        return 0;
    }

private:
    uint32_t m_colour;
};

class TextureBrush : public Brush // vtable 0x82068394
{
public:
    ~TextureBrush() override
    {
        if (m_texture)
            m_texture->Release();
        if (m_entry)
            Cache().Release(m_entry, true);
    }

    // 0x82A52218
    int32_t Load(DeviceContext& dc, const char16_t* path)
    {
        XuiTextureInfo info = {};
        m_entry = Cache().Find(path, &m_texture, &info);
        if (!m_entry)
        {
            const int32_t loaded = LoadTexture(dc, path, &info, &m_texture);
            if (loaded < 0)
                return loaded;
            const int32_t added = Cache().Add(path, m_texture, info, &m_entry);
            if (added < 0)
                return added;
            if (added == 1) // another thread was first
            {
                m_texture->Release();
                m_texture = m_entry->texture;
                m_texture->AddRef();
                info = m_entry->info;
            }
        }
        m_width = info.width;
        m_height = info.height;
        return 0;
    }

    // 0x82A548A8
    int32_t Wrap(D3DTexture* texture, uint32_t width, uint32_t height)
    {
        m_texture = WrapTexture(texture);
        if (!m_texture)
            return kXuiErrorMemory;
        m_width = width;
        m_height = height;
        if (texture && !width)
        {
            D3DSurfaceDesc desc;
            D3DTexture_GetLevelDesc(texture, 0, &desc);
            m_width = desc.width;
            m_height = desc.height;
        }
        return 0;
    }

    int32_t Select(DeviceContext& dc, uint32_t flags, const Matrix44& transform) override
    {
        SelectTexture(dc, flags, kTexturePixelShader, transform, 0.0f);
        return 0;
    }
    void GetSize(uint32_t* width, uint32_t* height) const override
    {
        *width = m_width;
        *height = m_height;
    }

protected:
    void SelectTexture(DeviceContext& dc, uint32_t flags, int32_t pixelShader, const Matrix44& transform, float centre)
    {
        SetSamplerFlags(dc, flags);
        SetPixelShader(dc, pixelShader);
        SetVertexShader(dc, kFillVertexShader);
        SetBrushMatrix(dc, transform, centre);
        SetTexture(dc, m_texture ? m_texture->GetBaseTexture() : nullptr);
    }

    XuiD3DTexture* m_texture = nullptr;
    CachedTexture* m_entry = nullptr;

private:
    uint32_t m_width = 0;  // 0x58
    uint32_t m_height = 0; // 0x5C
};

// vf61. The colours along the stops, from 0 to 1.
void WriteGradient(uint32_t* texels, uint32_t width, const XuiGradientStop* stops, int32_t count)
{
    int32_t previous = 0;
    int32_t current = 1;
    for (uint32_t i = 0; i < width; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(width - 1);
        if (t > stops[current].position)
        {
            previous = current;
            if (current + 1 < count)
                ++current;
        }
        const XuiGradientStop& from = stops[previous];
        const XuiGradientStop& to = stops[current];
        const float length = to.position - from.position;
        if (length < 0.0001f)
        {
            texels[i] = to.colour;
            continue;
        }
        if (t < from.position)
        {
            texels[i] = from.colour;
            continue;
        }
        const float part = std::min((t - from.position) / length, 1.0f);
        uint32_t colour = 0;
        for (uint32_t shift = 0; shift < 32; shift += 8)
        {
            const float a = static_cast<float>((from.colour >> shift) & 0xFF);
            const float b = static_cast<float>((to.colour >> shift) & 0xFF);
            colour |= static_cast<uint32_t>(a + (b - a) * part) << shift;
        }
        texels[i] = colour;
    }
}

// vf54
int32_t MakeGradientTexture(const XuiGradientStop* stops, int32_t count, XuiD3DTexture** texture)
{
    constexpr uint32_t kWidth = 128;
    constexpr uint32_t kFormatA8R8G8B8 = 0x18280086;
    constexpr uint32_t kTypeTexture = 3; // D3DRTYPE_TEXTURE
    if (!stops || count < 2)
        return kXuiErrorArgument;
    D3DTexture* const made = D3DDevice_CreateTexture(kWidth, 1, 1, 1, 0, kFormatA8R8G8B8, 0, kTypeTexture);
    if (!made)
        return kXuiErrorMemory;
    D3DLockedRect locked = {};
    D3DTexture_LockRect(made, 0, &locked, nullptr, 0);
    if (locked.bits)
        WriteGradient(static_cast<uint32_t*>(locked.bits), kWidth, stops, count);
    D3DTexture_UnlockRect(made, 0);
    *texture = WrapTexture(made);
    D3DResource_Release(made);
    return *texture ? 0 : kXuiErrorMemory;
}

class GradientBrush final : public TextureBrush // vtables 0x820683CC, linear, and 0x820683E8, radial
{
public:
    explicit GradientBrush(bool radial) : m_radial(radial)
    {
    }

    // 0x82A52438
    int32_t Make(const XuiGradientStop* stops, int32_t count)
    {
        if (stops && count > 0)
            m_entry = Cache().FindGradient(stops, count, &m_texture);
        if (m_entry)
            return 0;
        const int32_t result = MakeGradientTexture(stops, count, &m_texture);
        if (result >= 0)
            m_entry = Cache().AddGradient(stops, count, m_texture);
        return result;
    }

    int32_t Select(DeviceContext& dc, uint32_t, const Matrix44& transform) override
    {
        constexpr uint32_t kClampBoth = 10;
        SelectTexture(dc, kClampBoth, m_radial ? kRadialPixelShader : kTexturePixelShader, transform,
                      m_radial ? 0.5f : 0.0f);
        return 0;
    }
    void GetSize(uint32_t* width, uint32_t* height) const override
    {
        Brush::GetSize(width, height);
    }

private:
    bool m_radial;
};

// Gives the brush out, or deletes it when making it failed.
int32_t Finish(std::unique_ptr<Brush> made, int32_t result, void** brush)
{
    if (result < 0)
        return result;
    *brush = made.release();
    return 0;
}

int32_t MakeGradient(const XuiGradientStop* stops, int32_t count, bool radial, void** brush)
{
    *brush = nullptr;
    if (!SharedContext())
        return kXuiErrorUnexpected;
    auto made = std::make_unique<GradientBrush>(radial);
    const int32_t result = made->Make(stops, count);
    return Finish(std::move(made), result, brush);
}

Brush* BrushOf(void* brush)
{
    return static_cast<Brush*>(brush);
}
} // namespace

namespace xui
{
XuiD3DTexture* WrapTexture(D3DTexture* texture)
{
    return new TextureObject(texture);
}
} // namespace xui

// 0x82A54AA8
int32_t XuiSolidBrush_Create(uint32_t colour, void** brush)
{
    *brush = nullptr;
    if (!SharedContext())
        return kXuiErrorUnexpected;
    return Finish(std::make_unique<SolidBrush>(colour), 0, brush);
}

// 0x82A54B48
int32_t XuiTexture_Create(const char16_t* path, void** brush)
{
    *brush = nullptr;
    if (!SharedContext())
        return kXuiErrorUnexpected;
    if (!path)
        return kXuiErrorArgument;
    auto made = std::make_unique<TextureBrush>();
    const int32_t result = made->Load(*SharedContext(), path);
    return Finish(std::move(made), result, brush);
}

// 0x82A54BF8
int32_t XuiTexture_CreateFromD3DTexture(D3DTexture* texture, void** brush, uint32_t width, uint32_t height)
{
    *brush = nullptr;
    if (!SharedContext())
        return kXuiErrorUnexpected;
    auto made = std::make_unique<TextureBrush>();
    const int32_t result = made->Wrap(texture, width, height);
    return Finish(std::move(made), result, brush);
}

// 0x82A54CA8
int32_t XuiLinearGradientBrush_Create(const XuiGradientStop* stops, int32_t count, void** brush)
{
    return MakeGradient(stops, count, false, brush);
}

// 0x82A54D60
int32_t XuiRadialGradientBrush_Create(const XuiGradientStop* stops, int32_t count, void** brush)
{
    return MakeGradient(stops, count, true, brush);
}

// 0x82A53120
void XuiBrush_Delete(void* brush)
{
    delete BrushOf(brush);
}

// 0x822709B8
int32_t XuiBrush_SetTransform(void* brush, const Matrix44* matrix)
{
    if (!brush)
        return kXuiErrorArgument;
    BrushOf(brush)->matrix = Matrix44_Transpose(*matrix);
    return 0;
}

// 0x821B7DA8
int32_t XuiBrush_GetSize(void* brush, uint32_t* width, uint32_t* height)
{
    if (!brush)
        return kXuiErrorArgument;
    BrushOf(brush)->GetSize(width, height);
    return 0;
}

// 0x821DA688
int32_t ComObject_CallVf8(void* dc, void* brush, uint32_t flags)
{
    if (!dc)
        return kXuiErrorArgument;
    if (brush)
        return BrushOf(brush)->Select(*ContextOf(dc), flags, BrushOf(brush)->matrix);
    SetTexture(*ContextOf(dc), nullptr);
    return 0;
}

// 0x821C0198
int32_t ComObject_CallVf9(void* dc, void* brush, uint32_t flags, const Matrix44* matrix)
{
    if (!dc)
        return 0;
    if (brush)
        return BrushOf(brush)->Select(*ContextOf(dc), flags, *matrix);
    SetTexture(*ContextOf(dc), nullptr);
    return 0;
}

// 0x82A54A80
int32_t XuiRender_SelectBrushWithoutFlags(void* dc, void* brush)
{
    return ComObject_CallVf8(dc, brush, 0);
}

// 0x82A54F70
int32_t XuiD3DTexture_Create(void* device, D3DTexture* texture, void** out)
{
    if (!out)
        return kXuiErrorArgument;
    *out = nullptr;
    if (!device || !texture)
        return kXuiErrorArgument;
    if (!XuiRenderer_IsReady())
        return kErrorNotReady;
    *out = WrapTexture(texture);
    return 0;
}

// 0x82A54E68. 1 when a texture has the name already, which the handle is of then.
int32_t XuiTextureCache_Add(const char16_t* name, D3DTexture* texture, const XuiTextureInfo* info, void** handle)
{
    if (!SharedContext())
        return kXuiErrorUnexpected;
    if (!XuiRenderer_IsReady())
        return kErrorNotReady;
    XuiD3DTexture* const object = WrapTexture(texture);
    CachedTexture* entry = nullptr;
    const int32_t result = Cache().Add(name, object, *info, &entry);
    if (entry)
        *handle = entry;
    object->Release();
    return result;
}

// 0x82A53258
void XuiTextureCache_Release(void* texture, int32_t freeIfUnused)
{
    if (SharedContext() && texture)
        Cache().Release(texture, freeIfUnused != 0);
}

// 0x82A532E0
int32_t XuiTextureCache_FreeUnused(uint32_t)
{
    if (SharedContext())
        Cache().FreeUnused();
    return 0;
}
