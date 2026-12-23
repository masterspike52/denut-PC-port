#include "render/d3dx_image.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <ole2.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace render
{
namespace
{
using Microsoft::WRL::ComPtr;

constexpr uint32_t kTexelBytes = 4;
constexpr uint32_t kMaxEdge = 8192;
constexpr float kJpegQuality = 0.75f; // libjpeg's default, which D3DX keeps

// COM for the calling thread while it's in scope; a thread that has another kind of it already can use that.
class ComScope
{
public:
    ComScope() : result(CoInitializeEx(nullptr, COINIT_MULTITHREADED))
    {
    }
    ~ComScope()
    {
        if (SUCCEEDED(result))
            CoUninitialize();
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

private:
    HRESULT result;
};

ComPtr<IWICImagingFactory> CreateFactory()
{
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return nullptr;
    return factory;
}

bool FileKind(const GUID& container, ImageFile* file)
{
    if (IsEqualGUID(container, GUID_ContainerFormatJpeg))
        *file = ImageFile::Jpeg;
    else if (IsEqualGUID(container, GUID_ContainerFormatPng))
        *file = ImageFile::Png;
    else if (IsEqualGUID(container, GUID_ContainerFormatBmp))
        *file = ImageFile::Bmp;
    else
        return false;
    return true;
}

bool SetJpegQuality(IPropertyBag2* options)
{
    wchar_t name[] = L"ImageQuality";
    PROPBAG2 option = {};
    option.pstrName = name;
    VARIANT value = {};
    value.vt = VT_R4;
    value.fltVal = kJpegQuality;
    return SUCCEEDED(options->Write(1, &option, &value));
}

bool ReadStream(IStream* stream, std::vector<uint8_t>* out)
{
    STATSTG stat = {};
    const LARGE_INTEGER start = {};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.HighPart || !stat.cbSize.LowPart ||
        FAILED(stream->Seek(start, STREAM_SEEK_SET, nullptr)))
        return false;
    out->resize(stat.cbSize.LowPart);
    ULONG read = 0;
    return SUCCEEDED(stream->Read(out->data(), stat.cbSize.LowPart, &read)) && read == stat.cbSize.LowPart;
}
} // namespace

bool ReadImageFile(const void* data, uint32_t size, ImageFileInfo* info, std::vector<uint8_t>* texels)
{
    const ComScope com;
    const ComPtr<IWICImagingFactory> factory = CreateFactory();
    ComPtr<IWICStream> stream;
    // The stream only reads, though it takes a pointer to memory it could write.
    auto* const bytes = static_cast<BYTE*>(const_cast<void*>(data));
    if (!factory || FAILED(factory->CreateStream(&stream)) || FAILED(stream->InitializeFromMemory(bytes, size)))
        return false;

    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    GUID container = {};
    UINT width = 0;
    UINT height = 0;
    if (FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetContainerFormat(&container)) || !FileKind(container, &info->file) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&width, &height)) || !width || !height ||
        width > kMaxEdge || height > kMaxEdge)
        return false;
    info->width = width;
    info->height = height;
    if (!texels)
        return true;

    ComPtr<IWICBitmapSource> converted;
    if (FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA, frame.Get(), &converted)))
        return false;
    const UINT pitch = width * kTexelBytes;
    texels->resize(size_t{pitch} * height);
    return SUCCEEDED(converted->CopyPixels(nullptr, pitch, pitch * height, texels->data()));
}

bool WriteImageFile(ImageFile file, const std::vector<uint8_t>& texels, uint32_t width, uint32_t height, bool alpha,
                    std::vector<uint8_t>* out)
{
    const bool jpeg = file == ImageFile::Jpeg;
    if (!jpeg && file != ImageFile::Png)
        return false;
    const bool keepsAlpha = alpha && !jpeg;
    const ComScope com;
    const ComPtr<IWICImagingFactory> factory = CreateFactory();
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> options;
    if (!factory || FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) ||
        FAILED(factory->CreateEncoder(jpeg ? GUID_ContainerFormatJpeg : GUID_ContainerFormatPng, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&frame, &options)) || (jpeg && !SetJpegQuality(options.Get())) ||
        FAILED(frame->Initialize(options.Get())) || FAILED(frame->SetSize(width, height)))
        return false;

    const UINT pitch = width * kTexelBytes;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<IWICBitmapSource> converted;
    // The encoder may change the format to one it has, so the texels are converted to what it answers.
    WICPixelFormatGUID format = keepsAlpha ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat24bppBGR;
    if (FAILED(frame->SetPixelFormat(&format)) ||
        FAILED(factory->CreateBitmapFromMemory(
            width, height, keepsAlpha ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat32bppBGR, pitch,
            pitch * height, const_cast<BYTE*>(texels.data()), &bitmap)) ||
        FAILED(WICConvertBitmapSource(format, bitmap.Get(), &converted)) ||
        FAILED(frame->WriteSource(converted.Get(), nullptr)) || FAILED(frame->Commit()) || FAILED(encoder->Commit()))
        return false;
    return ReadStream(stream.Get(), out);
}
} // namespace render
