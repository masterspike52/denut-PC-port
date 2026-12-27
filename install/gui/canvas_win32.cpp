#include "install/gui/canvas_win32.h"

#include <algorithm>
#include <iterator>

#include "install/gui/resources.h"

namespace install
{
namespace
{
using Microsoft::WRL::ComPtr;

constexpr const wchar_t* kFont = L"Comic Sans MS"; // near the game's own
constexpr float kNoLimit = 100000.0f;
constexpr int kResources[] = {kBackgroundPicture, kLogoPicture, kTopGearPicture, kMiddleGearPicture, kCornerGearPicture};

std::wstring Widen(std::string_view utf8)
{
    const int bytes = static_cast<int>(utf8.size());
    std::wstring wide(static_cast<size_t>(::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), bytes, nullptr, 0)), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), bytes, wide.data(), static_cast<int>(wide.size()));
    return wide;
}

D2D1_RECT_F Rect(const Box& box)
{
    return {box.left, box.top, box.right, box.bottom};
}
} // namespace

static_assert(std::size(kResources) == static_cast<size_t>(Picture::Count));

bool Direct2dCanvas::Open(IDWriteFactory* text_, IWICImagingFactory* images_)
{
    text = text_;
    images = images_;
    return text && images;
}

bool Direct2dCanvas::SetTarget(ID2D1RenderTarget* next)
{
    target = next;
    brush.Reset();
    for (ComPtr<ID2D1Bitmap>& picture : pictures)
        picture.Reset();
    if (!target)
        return true;
    if (FAILED(target->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &brush)))
        return false;
    for (size_t i = 0; i < kPictureCount; ++i)
    {
        if (!LoadPicture(i))
            return false;
    }
    return true;
}

bool Direct2dCanvas::LoadPicture(size_t index)
{
    const HMODULE module = ::GetModuleHandleW(nullptr);
    const HRSRC place = ::FindResourceW(module, MAKEINTRESOURCEW(kResources[index]), MAKEINTRESOURCEW(10)); // RT_RCDATA
    const HGLOBAL data = place ? ::LoadResource(module, place) : nullptr;
    if (!data)
        return false;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converted;
    return SUCCEEDED(images->CreateStream(&stream)) &&
           SUCCEEDED(stream->InitializeFromMemory(static_cast<BYTE*>(::LockResource(data)),
                                                  ::SizeofResource(module, place))) &&
           SUCCEEDED(images->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) &&
           SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(images->CreateFormatConverter(&converted)) &&
           SUCCEEDED(converted->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr,
                                           0.0, WICBitmapPaletteTypeCustom)) &&
           SUCCEEDED(target->CreateBitmapFromWicBitmap(converted.Get(), nullptr, &pictures[index]));
}

void Direct2dCanvas::Begin()
{
    const D2D1_SIZE_F size = target->GetSize();
    scale = std::max(0.01f, std::min(size.width / kFrameWidth, size.height / kFrameHeight));
    origin = {(size.width - kFrameWidth * scale) / 2.0f, (size.height - kFrameHeight * scale) / 2.0f};
    const Point first = FramePoint(0.0f, 0.0f);
    const Point last = FramePoint(size.width, size.height);
    visible = {first.x, first.y, last.x, last.y};
    target->BeginDraw();
    target->SetTransform(View());
}

HRESULT Direct2dCanvas::End()
{
    return target->EndDraw();
}

Point Direct2dCanvas::FramePoint(float x, float y) const
{
    return {(x - origin.x) / scale, (y - origin.y) / scale};
}

D2D1::Matrix3x2F Direct2dCanvas::View() const
{
    return D2D1::Matrix3x2F(scale, 0.0f, 0.0f, scale, origin.x, origin.y);
}

Box Direct2dCanvas::Visible() const
{
    return visible;
}

ID2D1Brush* Direct2dCanvas::Brush(const Colour& colour)
{
    brush->SetColor({colour.red, colour.green, colour.blue, colour.alpha});
    return brush.Get();
}

void Direct2dCanvas::Fill(const Box& box, float radius, const Colour& colour)
{
    target->FillRoundedRectangle(D2D1_ROUNDED_RECT{Rect(box), radius, radius}, Brush(colour));
}

void Direct2dCanvas::Outline(const Box& box, float radius, float width, const Colour& colour)
{
    target->DrawRoundedRectangle(D2D1_ROUNDED_RECT{Rect(box), radius, radius}, Brush(colour), width);
}

void Direct2dCanvas::Triangle(Point a, Point b, Point c, const Colour& colour)
{
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1PathGeometry> path;
    ComPtr<ID2D1GeometrySink> sink;
    target->GetFactory(&factory);
    if (FAILED(factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink)))
        return;
    sink->BeginFigure({a.x, a.y}, D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine({b.x, b.y});
    sink->AddLine({c.x, c.y});
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (SUCCEEDED(sink->Close()))
        target->FillGeometry(path.Get(), Brush(colour));
}

IDWriteTextFormat* Direct2dCanvas::Format(float size, TextPlace place)
{
    ComPtr<IDWriteTextFormat>& format = formats[{size, place}];
    if (format || FAILED(text->CreateTextFormat(kFont, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                                DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &format)))
        return format.Get();
    if (place != TextPlace::Paragraph)
    {
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (place == TextPlace::Right)
        format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    return format.Get();
}

void Direct2dCanvas::Text(std::string_view utf8, float size, const Box& box, TextPlace place, const Colour& colour)
{
    const std::wstring wide = Widen(utf8);
    IDWriteTextFormat* const format = Format(size, place);
    ComPtr<IDWriteTextLayout> layout;
    if (format && SUCCEEDED(text->CreateTextLayout(wide.c_str(), static_cast<UINT32>(wide.size()), format,
                                                   std::max(0.0f, box.right - box.left),
                                                   std::max(0.0f, box.bottom - box.top), &layout)))
        target->DrawTextLayout({box.left, box.top}, layout.Get(), Brush(colour));
}

float Direct2dCanvas::TextWidth(std::string_view utf8, float size)
{
    const std::wstring wide = Widen(utf8);
    IDWriteTextFormat* const format = Format(size, TextPlace::Left);
    ComPtr<IDWriteTextLayout> layout;
    DWRITE_TEXT_METRICS metrics{};
    if (!format || FAILED(text->CreateTextLayout(wide.c_str(), static_cast<UINT32>(wide.size()), format, kNoLimit,
                                                 kNoLimit, &layout)))
        return 0.0f;
    layout->GetMetrics(&metrics);
    return metrics.widthIncludingTrailingWhitespace;
}

void Direct2dCanvas::Draw(Picture picture, Point middle, float degrees, bool isMirroredX, bool isMirroredY)
{
    ID2D1Bitmap* const bitmap = pictures[static_cast<size_t>(picture)].Get();
    const D2D1_SIZE_U size = bitmap->GetPixelSize();
    const float right = static_cast<float>(size.width) / 2.0f;
    const float bottom = static_cast<float>(size.height) / 2.0f;
    target->SetTransform(D2D1::Matrix3x2F::Scale(isMirroredX ? -1.0f : 1.0f, isMirroredY ? -1.0f : 1.0f) *
                         D2D1::Matrix3x2F::Rotation(degrees) * D2D1::Matrix3x2F::Translation(middle.x, middle.y) * View());
    target->DrawBitmap(bitmap, D2D1_RECT_F{-right, -bottom, right, bottom});
    target->SetTransform(View());
}
} // namespace install
