#pragma once

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <map>
#include <string>
#include <utility>

#include "install/gui/canvas.h"

namespace install
{
// The canvas on a Direct2D target of any kind.
class Direct2dCanvas : public Canvas
{
public:
    bool Open(IDWriteFactory* text, IWICImagingFactory* images);
    bool SetTarget(ID2D1RenderTarget* next); // null lets go of the old one and its pictures
    void Begin();                            // fits the frame into the target
    HRESULT End();
    Point FramePoint(float x, float y) const; // of a pixel, as of the last Begin

    Box Visible() const override;
    void Fill(const Box& box, float radius, const Colour& colour) override;
    void Outline(const Box& box, float radius, float width, const Colour& colour) override;
    void Triangle(Point a, Point b, Point c, const Colour& colour) override;
    void Text(std::string_view utf8, float size, const Box& box, TextPlace place, const Colour& colour) override;
    float TextWidth(std::string_view utf8, float size) override;
    void Draw(Picture picture, Point middle, float degrees, bool isMirroredX, bool isMirroredY) override;

private:
    static constexpr size_t kPictureCount = static_cast<size_t>(Picture::Count);

    bool LoadPicture(size_t index);
    IDWriteTextFormat* Format(float size, TextPlace place);
    ID2D1Brush* Brush(const Colour& colour);
    D2D1::Matrix3x2F View() const;

    Microsoft::WRL::ComPtr<IDWriteFactory> text;
    Microsoft::WRL::ComPtr<IWICImagingFactory> images;
    std::map<std::pair<float, TextPlace>, Microsoft::WRL::ComPtr<IDWriteTextFormat>> formats;

    Microsoft::WRL::ComPtr<ID2D1RenderTarget> target;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> pictures[kPictureCount];
    float scale = 1.0f;
    Point origin; // the frame's top left, in pixels
    Box visible;
};
} // namespace install
