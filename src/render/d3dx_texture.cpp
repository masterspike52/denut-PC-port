#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <vector>

#include "assets/d3d_texture.h"
#include "assets/dds.h"
#include "game/display.h"
#include "libraries/d3d.h"
#include "render/d3dx_image.h"
#include "render/d3dx_texels.h"
#include "render/formats.h"

namespace
{
using render::ImageFile;
using render::kTexelBytes;

constexpr int32_t kFail = static_cast<int32_t>(0x80004005);         // E_FAIL
constexpr int32_t kNotImplemented = static_cast<int32_t>(0x80004001); // E_NOTIMPL
constexpr int32_t kOutOfMemory = static_cast<int32_t>(0x8007000E);  // E_OUTOFMEMORY
constexpr int32_t kNotAvailable = static_cast<int32_t>(0x8876086A); // D3DERR_NOTAVAILABLE
constexpr int32_t kInvalidCall = static_cast<int32_t>(0x8876086C);  // D3DERR_INVALIDCALL
constexpr int32_t kInvalidData = static_cast<int32_t>(0x88760B59);  // D3DXERR_INVALIDDATA

constexpr uint32_t kDefault = 0xFFFFFFFF;        // D3DX_DEFAULT
constexpr uint32_t kDefaultNonPow2 = 0xFFFFFFFE; // D3DX_DEFAULT_NONPOW2
constexpr uint32_t kTypeFlat = 3;                // D3DRTYPE_TEXTURE
constexpr uint32_t kTypeVolume = 17;             // D3DRTYPE_VOLUMETEXTURE
constexpr uint32_t kTypeCube = 18;               // D3DRTYPE_CUBETEXTURE
constexpr uint32_t kLockReadOnly = 16;           // D3DLOCK_READONLY
constexpr uint32_t kDefaultEdge = 256;
constexpr uint32_t kMaxEdge = 8192;
constexpr uint32_t kMaxVolumeEdge = 2048;
constexpr uint32_t kMaxVolumeDepth = 1024;
constexpr uint32_t kMaxLevels = 14; // of kMaxEdge

// The Xbox's formats, linear, of what files hold.
constexpr uint32_t kFormatA8R8G8B8 = 0x18280086;
constexpr uint32_t kFormatX8R8G8B8 = 0x28280086;
constexpr uint32_t kFormatA8B8G8R8 = 0x1A200086;
constexpr uint32_t kFormatX8B8G8R8 = 0x2A200086;
constexpr uint32_t kFormatL8 = 0x28000002;
constexpr uint32_t kFormatA8 = 0x04900002;
constexpr uint32_t kFormatG8R8 = 0x2D20004A;
constexpr uint32_t kFormatDxt1 = 0x1A200052;
constexpr uint32_t kFormatDxt3 = 0x1A200053;
constexpr uint32_t kFormatDxt5 = 0x1A200054;
constexpr uint32_t kFormatDxn = 0x1A200071;

constexpr uint32_t kDxgiB8G8R8X8Unorm = 88;
constexpr uint32_t kDdsFlagDepth = 0x800000;
constexpr uint32_t kDdsFormatAlpha = 0x1;
constexpr uint32_t kDdsFormatAlphaOnly = 0x2;
constexpr uint32_t kDdsFormatRgb = 0x40;
constexpr uint32_t kDdsFormatLuminance = 0x20000;
constexpr uint32_t kDdsAlphaModeMask = 7;
constexpr uint32_t kDdsAlphaOpaque = 3;
constexpr size_t kDdsOldHeaderBytes = offsetof(assets::DdsHeader, dxgiFormat);

struct Size
{
    uint32_t width;
    uint32_t height;
    uint32_t depth;

    bool operator==(const Size&) const = default;
};

struct FileLevel
{
    const uint8_t* data; // rows of blocks without gaps, slice after slice
    Size size;
};

struct FileImage
{
    uint32_t format; // a DXGI_FORMAT
    bool opaque;     // the texels' alpha means nothing
    ImageFile file;
    uint32_t type;
    std::vector<FileLevel> levels; // of the first face
    std::vector<uint8_t> texels;   // what the level points at when the file was compressed
};

// Four bytes a texel, blue first, without gaps.
struct Texels
{
    Size size = {};
    std::vector<uint8_t> bytes;
};

struct TextureRequest
{
    Size size;
    uint32_t levels;
    uint32_t usage;
    uint32_t format;
    uint32_t pool;
    uint32_t type;
};

constexpr uint32_t FourCc(char a, char b, char c, char d)
{
    return static_cast<uint32_t>(a) | (static_cast<uint32_t>(b) << 8) | (static_cast<uint32_t>(c) << 16) |
           (static_cast<uint32_t>(d) << 24);
}

// Whether alpha reads as 1, from the format's swizzle.
constexpr bool IsOpaqueFormat(uint32_t format)
{
    constexpr uint32_t kSwizzleOne = 5;
    return ((format >> 27) & 7) == kSwizzleOne;
}

Size LevelSize(const Size& size, uint32_t level)
{
    return {std::max(size.width >> level, 1u), std::max(size.height >> level, 1u), std::max(size.depth >> level, 1u)};
}

// A level's memory in a texture, until the end of the scope.
class LevelLock
{
public:
    LevelLock(D3DTexture* lockedTexture, uint32_t lockedLevel, uint32_t type, uint32_t flags)
        : texture(lockedTexture), level(lockedLevel)
    {
        if (type == kTypeVolume)
        {
            void* bits = nullptr;
            uint32_t row = 0;
            uint32_t slice = 0;
            uint32_t offset = 0;
            D3DTexture_LockLevel(texture, 0, level, flags, &bits, &row, &slice, &offset);
            data = static_cast<uint8_t*>(bits);
            rowPitch = row;
            slicePitch = slice;
            return;
        }
        D3DLockedRect locked = {};
        D3DTexture_LockRect(texture, level, &locked, nullptr, flags);
        data = static_cast<uint8_t*>(locked.bits);
        rowPitch = static_cast<size_t>(locked.pitch);
    }
    ~LevelLock()
    {
        if (data)
            D3DTexture_UnlockRect(texture, level);
    }
    LevelLock(const LevelLock&) = delete;
    LevelLock& operator=(const LevelLock&) = delete;

    uint8_t* data = nullptr;
    size_t rowPitch = 0;
    size_t slicePitch = 0; // of a volume

private:
    D3DTexture* texture;
    uint32_t level;
};

// The bytes of a row of blocks and the rows of a slice; false for a format that DxgiBlock doesn't know.
bool SliceLayout(uint32_t format, const Size& size, size_t* rowBytes, uint32_t* rows)
{
    uint32_t edge = 0;
    uint32_t bytes = 0;
    if (!DxgiBlock(format, &edge, &bytes))
        return false;
    *rowBytes = size_t{(size.width + edge - 1) / edge} * bytes;
    *rows = (size.height + edge - 1) / edge;
    return true;
}

// ---- Files.

bool ReadDdsFormat(const assets::DdsHeader& header, uint32_t* format, bool* opaque)
{
    constexpr uint32_t kRed = 0xFF;
    constexpr uint32_t kGreen = 0xFF00;
    constexpr uint32_t kBlue = 0xFF0000;
    *opaque = false;
    if (header.formatFlags & assets::kDdsFormatFourCc)
    {
        switch (header.fourCc)
        {
        case FourCc('D', 'X', 'T', '1'):
            *format = kDxgiBc1Unorm;
            return true;
        case FourCc('D', 'X', 'T', '2'):
        case FourCc('D', 'X', 'T', '3'):
            *format = kDxgiBc2Unorm;
            return true;
        case FourCc('D', 'X', 'T', '4'):
        case FourCc('D', 'X', 'T', '5'):
            *format = kDxgiBc3Unorm;
            return true;
        case assets::kDdsFourCcDx10:
            *opaque = header.dxgiFormat == kDxgiB8G8R8X8Unorm ||
                      (header.miscFlags2 & kDdsAlphaModeMask) == kDdsAlphaOpaque;
            *format = header.dxgiFormat == kDxgiB8G8R8X8Unorm ? kDxgiB8G8R8A8Unorm : header.dxgiFormat;
            return true;
        default:
            return false;
        }
    }

    const uint32_t bits = header.formatBits[0];
    const uint32_t red = header.formatBits[1];
    const uint32_t green = header.formatBits[2];
    const uint32_t blue = header.formatBits[3];
    if ((header.formatFlags & kDdsFormatRgb) && bits == 32 && green == kGreen)
    {
        *opaque = !(header.formatFlags & kDdsFormatAlpha);
        if (red == kBlue && blue == kRed)
            *format = kDxgiB8G8R8A8Unorm;
        else if (red == kRed && blue == kBlue)
            *format = kDxgiR8G8B8A8Unorm;
        else
            return false;
        return true;
    }
    if ((header.formatFlags & kDdsFormatLuminance) && bits == 8 && !(header.formatFlags & kDdsFormatAlpha))
    {
        *format = kDxgiR8Unorm;
        *opaque = true;
        return true;
    }
    if ((header.formatFlags & kDdsFormatAlphaOnly) && bits == 8)
    {
        *format = kDxgiA8Unorm;
        return true;
    }
    return false;
}

bool ReadDds(const uint8_t* data, size_t size, FileImage* image)
{
    assets::DdsHeader header = {};
    if (size < kDdsOldHeaderBytes)
        return false;
    std::memcpy(&header, data, kDdsOldHeaderBytes);
    const bool extended =
        (header.formatFlags & assets::kDdsFormatFourCc) && header.fourCc == assets::kDdsFourCcDx10;
    const size_t headerBytes = extended ? sizeof(header) : kDdsOldHeaderBytes;
    if (size < headerBytes)
        return false;
    std::memcpy(&header, data, headerBytes);

    const bool volume = (header.flags & kDdsFlagDepth) != 0;
    const bool cube = (header.caps2 & assets::kDdsCaps2Cube) != 0 ||
                      (extended && (header.miscFlags & assets::kDdsMiscCube) != 0);
    const Size whole = {header.width, header.height, volume ? std::max(header.depth, 1u) : 1};
    const uint32_t levels = std::max(header.levels, 1u);
    if (!ReadDdsFormat(header, &image->format, &image->opaque) || !whole.width || !whole.height ||
        whole.width > kMaxEdge || whole.height > kMaxEdge || whole.depth > kMaxVolumeEdge || levels > kMaxLevels)
        return false;
    image->file = ImageFile::Dds;
    image->type = volume ? kTypeVolume : cube ? kTypeCube : kTypeFlat;

    size_t at = headerBytes;
    for (uint32_t level = 0; level < levels; ++level)
    {
        const Size levelSize = LevelSize(whole, level);
        size_t rowBytes = 0;
        uint32_t rows = 0;
        if (!SliceLayout(image->format, levelSize, &rowBytes, &rows))
            return false;
        const size_t bytes = rowBytes * rows * levelSize.depth;
        if (bytes > size - at)
            return false;
        image->levels.push_back({data + at, levelSize});
        at += bytes;
    }
    return true;
}

// Without texels only the sizes of a compressed image are read.
bool ReadFile(const void* data, uint32_t size, bool withTexels, FileImage* image)
{
    uint32_t magic = 0;
    if (size < sizeof(magic))
        return false;
    std::memcpy(&magic, data, sizeof(magic));
    if (magic == assets::kDdsMagic)
        return ReadDds(static_cast<const uint8_t*>(data), size, image);

    render::ImageFileInfo info = {};
    if (!render::ReadImageFile(data, size, &info, withTexels ? &image->texels : nullptr))
        return false;
    image->format = kDxgiB8G8R8A8Unorm;
    image->file = info.file;
    image->type = kTypeFlat;
    image->opaque = info.file != ImageFile::Png;
    if (withTexels && !image->opaque)
    {
        image->opaque = true;
        for (size_t i = kTexelBytes - 1; i < image->texels.size() && image->opaque; i += kTexelBytes)
            image->opaque = image->texels[i] == 0xFF;
    }
    image->levels.push_back({image->texels.data(), {info.width, info.height, 1}});
    return true;
}

uint32_t FileFormat(const FileImage& image)
{
    switch (image.format)
    {
    case kDxgiBc1Unorm:
        return kFormatDxt1;
    case kDxgiBc2Unorm:
        return kFormatDxt3;
    case kDxgiBc3Unorm:
        return kFormatDxt5;
    case kDxgiBc5Unorm:
        return kFormatDxn;
    case kDxgiR8Unorm:
        return kFormatL8;
    case kDxgiA8Unorm:
        return kFormatA8;
    case kDxgiR8G8Unorm:
        return kFormatG8R8;
    case kDxgiR8G8B8A8Unorm:
        return image.opaque ? kFormatX8B8G8R8 : kFormatA8B8G8R8;
    default:
        return image.opaque ? kFormatX8R8G8B8 : kFormatA8R8G8B8;
    }
}

void FillInfo(const FileImage& image, D3DXImageInfo* info)
{
    const Size& size = image.levels.front().size;
    *info = {size.width,         size.height, size.depth, static_cast<uint32_t>(image.levels.size()),
             FileFormat(image), image.type,  static_cast<uint32_t>(image.file)};
}

// ---- Texels.

void SetOpaque(Texels* texels)
{
    for (size_t i = kTexelBytes - 1; i < texels->bytes.size(); i += kTexelBytes)
        texels->bytes[i] = 0xFF;
}

bool Decode(const FileImage& image, const FileLevel& level, Texels* out)
{
    size_t rowBytes = 0;
    uint32_t rows = 0;
    if (!SliceLayout(image.format, level.size, &rowBytes, &rows))
        return false;
    out->size = level.size;
    const size_t sliceBytes = size_t{level.size.width} * level.size.height * kTexelBytes;
    out->bytes.resize(sliceBytes * level.size.depth);
    for (uint32_t slice = 0; slice < level.size.depth; ++slice)
    {
        if (!render::DecodeTexels(image.format, level.data + rowBytes * rows * slice, rowBytes, level.size.width,
                                  level.size.height, out->bytes.data() + sliceBytes * slice))
            return false;
    }
    if (image.opaque)
        SetOpaque(out);
    return true;
}

// Stretches one direction of the values with a triangle filter, as wide as a new texel is when there are fewer of them.
// before counts the values from one texel of that direction to the next, after the lines of them.
void ResizeAxis(std::vector<float>* values, size_t before, uint32_t from, uint32_t to, size_t after)
{
    if (from == to)
        return;
    std::vector<float> out(before * to * after, 0.0f);
    const float scale = static_cast<float>(from) / static_cast<float>(to);
    const float radius = std::max(scale, 1.0f);
    const int32_t last = static_cast<int32_t>(from) - 1;
    for (uint32_t i = 0; i < to; ++i)
    {
        const float centre = (static_cast<float>(i) + 0.5f) * scale - 0.5f;
        const auto first = static_cast<int32_t>(std::ceil(centre - radius));
        const auto end = static_cast<int32_t>(std::floor(centre + radius));
        float total = 0.0f;
        for (int32_t k = first; k <= end; ++k)
            total += std::max(1.0f - std::fabs(static_cast<float>(k) - centre) / radius, 0.0f);
        for (int32_t k = first; k <= end; ++k)
        {
            const float share = std::max(1.0f - std::fabs(static_cast<float>(k) - centre) / radius, 0.0f) / total;
            const auto texel = static_cast<size_t>(std::clamp(k, 0, last));
            for (size_t line = 0; line < after; ++line)
            {
                const float* const source = values->data() + (line * from + texel) * before;
                float* const dest = out.data() + (line * to + i) * before;
                for (size_t n = 0; n < before; ++n)
                    dest[n] += source[n] * share;
            }
        }
    }
    values->swap(out);
}

void Resize(Texels* texels, const Size& size)
{
    const Size from = texels->size;
    if (from == size)
        return;
    std::vector<float> values(texels->bytes.begin(), texels->bytes.end());
    ResizeAxis(&values, kTexelBytes, from.width, size.width, size_t{from.height} * from.depth);
    ResizeAxis(&values, size_t{size.width} * kTexelBytes, from.height, size.height, from.depth);
    ResizeAxis(&values, size_t{size.width} * size.height * kTexelBytes, from.depth, size.depth, 1);
    texels->size = size;
    texels->bytes.resize(values.size());
    for (size_t i = 0; i < values.size(); ++i)
        texels->bytes[i] = static_cast<uint8_t>(std::clamp(values[i] + 0.5f, 0.0f, 255.0f));
}

// The next level: each texel the mean of the two by two by two it covers.
void Halve(Texels* texels)
{
    const Size from = texels->size;
    const Size size = LevelSize(from, 1);
    std::vector<uint8_t> out(size_t{size.width} * size.height * size.depth * kTexelBytes);
    uint8_t* dest = out.data();
    for (uint32_t z = 0; z < size.depth; ++z)
    {
        const uint32_t slices[2] = {z * 2, std::min(z * 2 + 1, from.depth - 1)};
        for (uint32_t y = 0; y < size.height; ++y)
        {
            const uint32_t rows[2] = {y * 2, std::min(y * 2 + 1, from.height - 1)};
            for (uint32_t x = 0; x < size.width; ++x)
            {
                const uint32_t columns[2] = {x * 2, std::min(x * 2 + 1, from.width - 1)};
                uint32_t sums[kTexelBytes] = {};
                for (const uint32_t slice : slices)
                {
                    for (const uint32_t row : rows)
                    {
                        for (const uint32_t column : columns)
                        {
                            const size_t at = (size_t{slice} * from.height + row) * from.width + column;
                            for (uint32_t i = 0; i < kTexelBytes; ++i)
                                sums[i] += texels->bytes[at * kTexelBytes + i];
                        }
                    }
                }
                for (const uint32_t sum : sums)
                    *dest++ = static_cast<uint8_t>((sum + 4) / 8);
            }
        }
    }
    texels->size = size;
    texels->bytes.swap(out);
}

// ---- Textures.

bool CopyLevel(const FileImage& image, const FileLevel& from, D3DTexture* texture, uint32_t level, uint32_t type)
{
    size_t rowBytes = 0;
    uint32_t rows = 0;
    const LevelLock lock(texture, level, type, 0);
    if (!lock.data || !SliceLayout(image.format, from.size, &rowBytes, &rows))
        return false;
    for (uint32_t slice = 0; slice < from.size.depth; ++slice)
    {
        for (uint32_t row = 0; row < rows; ++row)
            std::memcpy(lock.data + lock.slicePitch * slice + lock.rowPitch * row,
                        from.data + rowBytes * (size_t{rows} * slice + row), rowBytes);
    }
    return true;
}

bool WriteLevel(const Texels& texels, uint32_t format, D3DTexture* texture, uint32_t level, uint32_t type)
{
    const LevelLock lock(texture, level, type, 0);
    if (!lock.data)
        return false;
    const size_t sliceBytes = size_t{texels.size.width} * texels.size.height * kTexelBytes;
    for (uint32_t slice = 0; slice < texels.size.depth; ++slice)
    {
        if (!render::EncodeTexels(format, texels.bytes.data() + sliceBytes * slice, texels.size.width,
                                  texels.size.height, lock.data + lock.slicePitch * slice, lock.rowPitch))
            return false;
    }
    return true;
}

// 0x826FFD48, D3DX: D3DXCheckTextureRequirements, with what the Xbox's caps say. It has no need of powers of two.
bool FitRequest(TextureRequest* request, render::FormatInfo* format)
{
    if (!render::GetFormatInfo(request->format, format))
        return false;
    const bool volume = request->type == kTypeVolume;
    const uint32_t maxEdge = volume ? kMaxVolumeEdge : kMaxEdge;
    Size& size = request->size;
    if (size.width == kDefault && size.height == kDefault)
        size.width = size.height = kDefaultEdge;
    else if (size.width == kDefault)
        size.width = size.height;
    else if (size.height == kDefault)
        size.height = size.width;
    const auto fit = [](uint32_t edge, uint32_t most, uint32_t block) {
        return (std::clamp(edge, 1u, most) + block - 1) / block * block;
    };
    size.width = fit(size.width, maxEdge, format->blockWidth);
    size.height = fit(size.height, maxEdge, format->blockHeight);
    size.depth = volume && size.depth != kDefault ? std::clamp(size.depth, 1u, kMaxVolumeDepth) : 1;
    const auto full = static_cast<uint32_t>(std::bit_width(std::max({size.width, size.height, size.depth})));
    if (!request->levels || request->levels > full)
        request->levels = full;
    return true;
}

uint32_t FileEdge(uint32_t asked, uint32_t file)
{
    if (asked == kDefaultNonPow2)
        return file;
    return !asked || asked == kDefault ? std::bit_ceil(file) : asked;
}

// The levels the file has, at the texture's size and in its format, then those below them by halving the last.
bool FillTexture(const FileImage& image, const TextureRequest& request, uint32_t format, D3DTexture* texture)
{
    uint32_t edge = 0;
    uint32_t blockBytes = 0;
    if (!DxgiBlock(format, &edge, &blockBytes))
        return false;
    const bool opaque = image.opaque || IsOpaqueFormat(request.format);
    const bool sameTexels = image.format == format && (!opaque || edge > 1);
    Texels texels; // the last level written, or empty after one that was copied
    for (uint32_t level = 0; level < request.levels; ++level)
    {
        const Size size = LevelSize(request.size, level);
        if (level < image.levels.size())
        {
            const FileLevel& from = image.levels[level];
            if (sameTexels && from.size == size)
            {
                texels.bytes.clear();
                if (!CopyLevel(image, from, texture, level, request.type))
                    return false;
                continue;
            }
            if (!Decode(image, from, &texels))
                return false;
            Resize(&texels, size);
        }
        else
        {
            if (texels.bytes.empty() && !Decode(image, image.levels.back(), &texels))
                return false;
            Halve(&texels);
        }
        if (opaque)
            SetOpaque(&texels);
        if (!WriteLevel(texels, format, texture, level, request.type))
            return false;
    }
    return true;
}

// 0x82700F68, D3DX: what all the functions that make a texture from a file in memory call.
int32_t CreateFromFile(const D3DDevice* device, const void* data, uint32_t size, TextureRequest request,
                       D3DXImageInfo* info, D3DTexture** out)
{
    if (!device || !data || !size || !out)
        return kInvalidCall;
    FileImage image = {};
    if (!ReadFile(data, size, true, &image))
        return kInvalidData;
    if (info)
        FillInfo(image, info);

    const Size& file = image.levels.front().size;
    request.size = {FileEdge(request.size.width, file.width), FileEdge(request.size.height, file.height),
                    FileEdge(request.size.depth, file.depth)};
    if (request.format == kDefault)
        request.format = FileFormat(image);
    render::FormatInfo format = {};
    if (!FitRequest(&request, &format))
        return kNotAvailable;

    D3DTexture* const texture =
        D3DDevice_CreateTexture(request.size.width, request.size.height, request.size.depth, request.levels,
                                request.usage, request.format, request.pool, request.type);
    if (!texture)
        return kOutOfMemory;
    if (!FillTexture(image, request, format.dxgi, texture))
    {
        D3DResource_Release(texture);
        return kFail;
    }
    *out = texture;
    return 0;
}

// ---- Saving.

bool HasAlpha(D3DTexture* texture)
{
    constexpr uint8_t kComponentOne = 5;
    XGTextureDesc desc = {};
    D3DTexture_WriteLevel(texture, 0, &desc);
    return texture->components[3] != kComponentOne && !IsOpaqueFormat(desc.format);
}

bool SaveImage(D3DTexture* texture, ImageFile file, std::vector<uint8_t>* out)
{
    const uint32_t width = texture->width;
    const uint32_t height = texture->height;
    std::vector<uint8_t> texels(size_t{width} * height * kTexelBytes);
    {
        const LevelLock lock(texture, 0, kTypeFlat, kLockReadOnly);
        if (!lock.data ||
            !render::DecodeTexels(texture->format, lock.data, lock.rowPitch, width, height, texels.data()))
            return false;
    }
    return render::WriteImageFile(file, texels, width, height, HasAlpha(texture), out);
}

// Up to the first level that isn't loaded, with a DX10 header, which has all the formats.
bool SaveDds(D3DTexture* texture, std::vector<uint8_t>* out)
{
    const Size whole = {texture->width, texture->height, 1};
    out->resize(sizeof(assets::DdsHeader));
    uint32_t levels = 0;
    for (; levels < std::max<uint32_t>(texture->levels, 1); ++levels)
    {
        size_t rowBytes = 0;
        uint32_t rows = 0;
        if (!SliceLayout(texture->format, LevelSize(whole, levels), &rowBytes, &rows))
            return false;
        const LevelLock lock(texture, levels, kTypeFlat, kLockReadOnly);
        if (!lock.data)
            break;
        const size_t at = out->size();
        out->resize(at + rowBytes * rows);
        for (uint32_t row = 0; row < rows; ++row)
            std::memcpy(out->data() + at + rowBytes * row, lock.data + lock.rowPitch * row, rowBytes);
    }
    size_t rowBytes = 0;
    uint32_t rows = 0;
    if (!levels || !SliceLayout(texture->format, whole, &rowBytes, &rows))
        return false;

    const bool blocks = rows != whole.height;
    assets::DdsHeader header = {};
    header.magic = assets::kDdsMagic;
    header.size = assets::kDdsHeaderBytes;
    header.flags = assets::kDdsNeeded | assets::kDdsMipCount | (blocks ? assets::kDdsLinearSize : assets::kDdsPitch);
    header.height = whole.height;
    header.width = whole.width;
    header.pitch = static_cast<uint32_t>(blocks ? rowBytes * rows : rowBytes);
    header.levels = levels;
    header.formatSize = assets::kDdsFormatBytes;
    header.formatFlags = assets::kDdsFormatFourCc;
    header.fourCc = assets::kDdsFourCcDx10;
    header.caps = assets::kDdsCapsTexture | (levels > 1 ? assets::kDdsCapsMips : 0);
    header.dxgiFormat = texture->format;
    header.dimension = assets::kDdsDimension2d;
    header.arraySize = 1;
    header.miscFlags2 = HasAlpha(texture) ? 0 : kDdsAlphaOpaque;
    std::memcpy(out->data(), &header, sizeof(header));
    return true;
}
} // namespace

// 0x82700178, D3DX: D3DXCreateTexture
int32_t D3DXCreateTexture(D3DDevice* device, uint32_t width, uint32_t height, uint32_t levels, uint32_t usage,
                      uint32_t format, uint32_t pool, D3DTexture** out)
{
    if (!device || !out)
        return kInvalidCall;
    TextureRequest request = {{width, height, 1},
                              levels,
                              usage == kDefault ? 0 : usage,
                              format == kDefault ? kFormatA8R8G8B8 : format,
                              pool,
                              kTypeFlat};
    render::FormatInfo info = {};
    if (!FitRequest(&request, &info))
        return kNotAvailable;
    *out = D3DDevice_CreateTexture(request.size.width, request.size.height, 1, request.levels, request.usage,
                                   request.format, request.pool, request.type);
    return *out ? 0 : kOutOfMemory;
}

// 0x826FE628, D3DX: D3DXGetImageInfoFromFileInMemory
int32_t D3DXGetImageInfoFromFileInMemory(const void* data, uint32_t size, D3DXImageInfo* info)
{
    if (!data || !size)
        return kInvalidCall;
    if (!info)
        return 0;
    FileImage image = {};
    if (!ReadFile(data, size, false, &image))
        return kInvalidData;
    FillInfo(image, info);
    return 0;
}

// 0x82701740, D3DX: D3DXCreateTextureFromFileInMemoryEx. The filters, the colour key and the palette aren't used: other
// sizes always go through a triangle filter and missing levels through a box, and the game has no key or palette.
int32_t D3DXCreateTextureFromFileInMemoryEx(D3DDevice* device, const void* data, uint32_t size, uint32_t width, uint32_t height,
                                    uint32_t mipLevels, uint32_t usage, uint32_t format, uint32_t pool, uint32_t,
                                    uint32_t, uint32_t, D3DXImageInfo* info, void*, D3DTexture** out)
{
    return CreateFromFile(device, data, size, {{width, height, 1}, mipLevels, usage, format, pool, kTypeFlat}, info,
                          out);
}

// 0x827018E0, D3DX: D3DXCreateTextureFromFileInMemory
int32_t D3DXCreateTextureFromFileInMemory(D3DDevice* device, const void* data, uint32_t size, D3DTexture** out)
{
    return CreateFromFile(device, data, size, {{kDefault, kDefault, 1}, kDefault, 0, kDefault, 0, kTypeFlat}, nullptr,
                          out);
}

// 0x82701950, D3DX: D3DXCreateVolumeTextureFromFileInMemory
int32_t D3DXCreateVolumeTextureFromFileInMemory(D3DDevice* device, const void* data, uint32_t size, D3DTexture** out)
{
    return CreateFromFile(device, data, size,
                          {{kDefault, kDefault, kDefault}, kDefault, 0, kDefault, 0, kTypeVolume}, nullptr, out);
}

// 0x827017B0, D3DX: D3DXCreateVolumeTextureFromFileInMemoryEx, which leaves out what the flat one does.
int32_t D3DXCreateVolumeTextureFromFileInMemoryEx(D3DDevice* device, const void* data, uint32_t size, uint32_t width,
                                        uint32_t height, uint32_t depth, uint32_t mipLevels, uint32_t usage,
                                        uint32_t format, uint32_t pool, uint32_t, uint32_t, uint32_t, void* info,
                                        void*, void** out)
{
    D3DTexture* texture = nullptr;
    const int32_t result =
        CreateFromFile(device, data, size, {{width, height, depth}, mipLevels, usage, format, pool, kTypeVolume},
                       static_cast<D3DXImageInfo*>(info), out ? &texture : nullptr);
    if (result >= 0)
        *out = texture;
    return result;
}

// 0x82700B38, D3DX: D3DXSaveTextureToFileInMemory, for flat textures as JPEG, PNG or DDS.
int32_t D3DXSaveTextureToFileInMemory(D3DXBuffer** out, uint32_t format, D3DTexture* texture, const void*)
{
    if (!out || !texture || texture->kind != D3DTexture::Kind::Flat || !texture->width || !texture->height)
        return kInvalidCall;
    const auto file = static_cast<ImageFile>(format);
    std::vector<uint8_t> bytes;
    if (file == ImageFile::Dds)
    {
        if (!SaveDds(texture, &bytes))
            return kFail;
    }
    else if (file != ImageFile::Jpeg && file != ImageFile::Png)
    {
        return kInvalidCall;
    }
    else if (!SaveImage(texture, file, &bytes))
    {
        return kFail;
    }

    D3DXBuffer* buffer = nullptr;
    const int32_t result = D3DXCreateBuffer(static_cast<uint32_t>(bytes.size()), &buffer);
    if (result < 0)
        return result;
    std::memcpy(buffer->GetBufferPointer(), bytes.data(), bytes.size());
    *out = buffer;
    return 0;
}

// 0x827E7260, XGraphics: XGCopySurface, between formats with the same texels. The game copies between equal ones only.
int32_t XGCopySurface(void* dest, uint32_t rowPitch, uint32_t width, uint32_t height, uint32_t format,
                                    const void* point, const void* source, uint32_t sourcePitch, uint32_t sourceFormat,
                                    const D3DRect* sourceRect, uint32_t, float)
{
    render::FormatInfo to = {};
    render::FormatInfo from = {};
    if (!render::GetFormatInfo(format, &to) || !render::GetFormatInfo(sourceFormat, &from) || to.dxgi != from.dxgi)
        return kNotImplemented;
    int32_t at[2] = {}; // a D3DPOINT
    if (point)
        std::memcpy(at, point, sizeof(at));
    const D3DRect rect =
        sourceRect ? *sourceRect : D3DRect{0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height)};
    if (rect.x2 <= rect.x1 || rect.y2 <= rect.y1)
        return 0;

    const auto blocks = [](int32_t texels, uint32_t edge) { return static_cast<uint32_t>(texels) / edge; };
    const uint32_t rows = (static_cast<uint32_t>(rect.y2 - rect.y1) + to.blockHeight - 1) / to.blockHeight;
    const uint32_t columns = (static_cast<uint32_t>(rect.x2 - rect.x1) + to.blockWidth - 1) / to.blockWidth;
    const size_t rowBytes = size_t{columns} * to.bytesPerBlock;
    uint8_t* destRow = static_cast<uint8_t*>(dest) + size_t{blocks(at[1], to.blockHeight)} * rowPitch +
                       size_t{blocks(at[0], to.blockWidth)} * to.bytesPerBlock;
    const uint8_t* sourceRow = static_cast<const uint8_t*>(source) +
                               size_t{blocks(rect.y1, to.blockHeight)} * sourcePitch +
                               size_t{blocks(rect.x1, to.blockWidth)} * to.bytesPerBlock;
    const bool fillsAlpha = (to.dxgi == kDxgiB8G8R8A8Unorm || to.dxgi == kDxgiR8G8B8A8Unorm) &&
                            IsOpaqueFormat(sourceFormat) && !IsOpaqueFormat(format);
    for (uint32_t row = 0; row < rows; ++row)
    {
        std::memcpy(destRow, sourceRow, rowBytes);
        if (fillsAlpha)
        {
            for (size_t i = kTexelBytes - 1; i < rowBytes; i += kTexelBytes)
                destRow[i] = 0xFF;
        }
        destRow += rowPitch;
        sourceRow += sourcePitch;
    }
    return 0;
}
