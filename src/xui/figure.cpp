#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <vector>

#include "core/math.h"
#include "game/objects.h"
#include "xui/controls.h"
#include "xui/core.h"
#include "xui/object.h"
#include "xui/render.h"

void* g_xuiFigureClass = nullptr; // 0x82DA8F70

namespace
{
constexpr uint32_t kFillNone = 0;
constexpr uint32_t kFillSolid = 1;
constexpr uint32_t kFillLinear = 2;
constexpr uint32_t kFillRadial = 3;
constexpr uint32_t kFillTexture = 4;

constexpr uint32_t kFillBrushDirty = 1;
constexpr uint32_t kFillMatrixDirty = 2;
constexpr uint32_t kFillWrapXShift = 2;
constexpr uint32_t kFillWrapYShift = 4;
constexpr uint32_t kFillBrushFlags = 0xC0;
constexpr uint32_t kFillVersionShift = 8;
constexpr uint32_t kFillVersionMask = 0x300;

constexpr uint32_t kFigureShapeDirty = 1;
constexpr uint32_t kFigureClosed = 2;
constexpr uint32_t kFigureHasExtents = 4;

const XuiPropDef* XuiFigure_GetFillPropDefs(uint32_t* count);
const XuiPropDef* XuiFigure_GetStrokePropDefs(uint32_t* count);
const XuiPropDef* XuiFigureFill_GetGradientPropDefs(uint32_t* count);

struct FigureFill;
struct FigureGradient : XuiPropObject // 20 bytes on the Xbox
{
    std::vector<XuiGradientStop> stops;
    uint32_t flags = 0;         // 0x0C, 1 when it's radial
    FigureFill* fill = nullptr; // 0x10, the one it belongs to
};
struct FigureFill : XuiPropObject // 140 bytes on the Xbox
{
    void* figure = nullptr;                    // 0x04, the figure's handle
    void* brush = nullptr;                     // 0x08
    uint32_t colour = 0xFF0F0F80;              // 0x0C
    char16_t* texture = nullptr;               // 0x10
    FigureGradient gradient;                   // 0x14
    float translation[3] = {};                 // 0x28
    float scale[3] = {1.0f, 1.0f, 1.0f};       // 0x34
    float rotation = 0.0f;                     // 0x40, in degrees
    Matrix44 matrix = Matrix44_Scaling(1.0f, 1.0f, 1.0f); // 0x44
    uint32_t flags = kFillBrushDirty;          // 0x84
    uint32_t type = kFillSolid;                // 0x88
};
struct FigureStroke : XuiPropObject // 20 bytes on the Xbox
{
    float width = 0.0f;           // 0x04
    uint32_t colour = 0xFF0F0FEB; // 0x08
    uint32_t flags = 1;           // 0x0C, 1 when the brush has to be made again
    void* brush = nullptr;        // 0x10
};

struct FigureData // 212 bytes on the Xbox
{
    void* object = nullptr;             // 0x00, its handle
    std::vector<XuiFigurePoint> points; // 0x04
    FigureFill fill;                    // 0x14
    FigureStroke stroke;                // 0xA0
    float size[2] = {};                 // 0xB4
    float extents[2] = {};              // 0xBC, the size the points were made for
    XuiFigureShape* shape = nullptr;    // 0xC4
    uint32_t flags = kFigureShapeDirty; // 0xC8
    float scale[2] = {1.0f, 1.0f};      // 0xCC, from the points to the size

    FigureData()
    {
        fill.getDefinitions = XuiFigure_GetFillPropDefs;
        fill.gradient.getDefinitions = XuiFigureFill_GetGradientPropDefs;
        fill.gradient.fill = &fill;
        stroke.getDefinitions = XuiFigure_GetStrokePropDefs;
    }
    FigureData(const FigureData&) = delete;
    FigureData& operator=(const FigureData&) = delete;
    ~FigureData()
    {
        if (fill.brush)
            XuiBrush_Delete(fill.brush);
        if (stroke.brush)
            XuiBrush_Delete(stroke.brush);
        if (shape)
            XuiFigure_shared_82A54E18(shape);
        XuiFree(fill.texture);
    }
};

// The property objects' setters; the object is the property object itself.
template <typename Object, typename Set>
int32_t SetValue(void* object, const XUIElementPropVal* value, uint32_t type, Set set)
{
    if (!object || !value || value->type != type)
        return kXuiErrorArgument;
    return set(static_cast<Object*>(object));
}

// 0x82A161B0
int32_t XuiFigureFill_SetFillType(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureFill>(object, value, kXuiValueUnsigned,
                                [value](FigureFill* fill)
                                {
                                    const uint32_t type = XuiValue_Number(value);
                                    if (type == fill->type)
                                        return kXuiOk;
                                    fill->type = type;
                                    if (type == kFillLinear)
                                        fill->gradient.flags &= ~1u;
                                    else if (type == kFillRadial)
                                        fill->gradient.flags |= 1;
                                    fill->flags |= kFillBrushDirty | kFillMatrixDirty;
                                    return kXuiOk;
                                });
}

// 0x82A14AD8
int32_t XuiFigureFill_SetFillColor(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureFill>(object, value, kXuiValueColor,
                                [value](FigureFill* fill)
                                {
                                    fill->colour = XuiValue_Number(value);
                                    fill->flags |= kFillBrushDirty;
                                    return kXuiOk;
                                });
}

int32_t SetTexture(FigureFill* fill, const char16_t* path)
{
    fill->flags |= kFillBrushDirty;
    return XuiClass_XuiCopyString(&fill->texture, path);
}

// 0x82A160D0
int32_t XuiFigureFill_SetTextureFileName(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureFill>(object, value, kXuiValueString,
                                [value](FigureFill* fill) { return SetTexture(fill, XuiValue_String(value)); });
}

// 0x82A16110
int32_t XuiFigureFill_SetTranslation(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureFill>(object, value, kXuiValueVector,
                                [value](FigureFill* fill)
                                {
                                    std::copy_n(XuiValue_Floats(value), 3, fill->translation);
                                    fill->flags |= kFillMatrixDirty;
                                    return kXuiOk;
                                });
}

// 0x82A16160
int32_t XuiFigureFill_SetScale(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureFill>(object, value, kXuiValueVector,
                                [value](FigureFill* fill)
                                {
                                    std::copy_n(XuiValue_Floats(value), 3, fill->scale);
                                    fill->flags |= kFillMatrixDirty;
                                    return kXuiOk;
                                });
}

// 0x82A14B18
int32_t XuiFigureFill_SetRotation(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureFill>(object, value, kXuiValueFloat,
                                [value](FigureFill* fill)
                                {
                                    fill->rotation = XuiValue_Float(value);
                                    fill->flags |= kFillMatrixDirty;
                                    return kXuiOk;
                                });
}

int32_t SetWrap(void* object, const XUIElementPropVal* value, uint32_t shift)
{
    return SetValue<FigureFill>(object, value, kXuiValueUnsigned,
                                [value, shift](FigureFill* fill)
                                {
                                    const uint32_t wrap = XuiValue_Number(value);
                                    if (wrap > 3)
                                        return kXuiErrorArgument;
                                    fill->flags = (fill->flags & ~(3u << shift)) | (wrap << shift);
                                    return kXuiOk;
                                });
}

int32_t GetFillBits(void* object, XUIElementPropVal* value, uint32_t shift, uint32_t mask)
{
    if (!object || !value)
        return kXuiErrorArgument;
    XUIElementPropVal_SetUint(value, (static_cast<const FigureFill*>(object)->flags >> shift) & mask);
    return kXuiOk;
}

// 0x82A14B58
int32_t XuiFigureFill_SetWrapX(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetWrap(object, value, kFillWrapXShift);
}

// 0x82A16240
int32_t XuiFigureFill_GetWrapX(uint32_t, void* object, XUIElementPropVal* value)
{
    return GetFillBits(object, value, kFillWrapXShift, 3);
}

// 0x82A14BA0
int32_t XuiFigureFill_SetWrapY(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetWrap(object, value, kFillWrapYShift);
}

// 0x82A16290
int32_t XuiFigureFill_GetWrapY(uint32_t, void* object, XUIElementPropVal* value)
{
    return GetFillBits(object, value, kFillWrapYShift, 3);
}

// 0x82A14BE8
int32_t XuiFigureFill_SetBrushFlags(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureFill>(object, value, kXuiValueUnsigned,
                                [value](FigureFill* fill)
                                {
                                    const uint32_t flags = (XuiValue_Number(value) << 2) & kFillBrushFlags;
                                    fill->flags = (fill->flags & ~kFillBrushFlags) | flags;
                                    return kXuiOk;
                                });
}

// 0x82A162E0
int32_t XuiFigureFill_GetBrushFlags(uint32_t, void* object, XUIElementPropVal* value)
{
    return GetFillBits(object, value, 2, 0x30);
}

// 0x82A14C28
int32_t XuiFigureFill_SetTransformVersion(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureFill>(object, value, kXuiValueUnsigned,
                                [value](FigureFill* fill)
                                {
                                    const uint32_t version =
                                        (XuiValue_Number(value) << kFillVersionShift) & kFillVersionMask;
                                    fill->flags = (fill->flags & ~kFillVersionMask) | version | kFillMatrixDirty;
                                    return kXuiOk;
                                });
}

// 0x82A16330
int32_t XuiFigureFill_GetTransformVersion(uint32_t, void* object, XUIElementPropVal* value)
{
    return GetFillBits(object, value, kFillVersionShift, 3);
}

// 0x82A15DB0
int32_t XuiFigureFillGradient_SetRadial(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureGradient>(object, value, kXuiValueBool,
                                    [value](FigureGradient* gradient)
                                    {
                                        const uint32_t radial = XuiValue_Number(value) != 0;
                                        if ((gradient->flags & 1) != radial)
                                        {
                                            gradient->flags ^= 1;
                                            gradient->fill->flags |= kFillBrushDirty;
                                        }
                                        return kXuiOk;
                                    });
}

// 0x82A19BE8 with 0x82A15FC8
int32_t XuiFigureFillGradient_SetNumStops(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureGradient>(object, value, kXuiValueInteger,
                                    [value](FigureGradient* gradient)
                                    {
                                        const auto count = static_cast<int32_t>(XuiValue_Number(value));
                                        gradient->stops.resize(static_cast<size_t>(std::max(count, 0)));
                                        gradient->fill->flags |= kFillBrushDirty;
                                        return kXuiOk;
                                    });
}

// 0x82A14AB0
int32_t XuiFigureFillGradient_GetStopColorCount(void* object, uint32_t* count)
{
    if (!object || !count)
        return kXuiErrorArgument;
    *count = static_cast<uint32_t>(static_cast<const FigureGradient*>(object)->stops.size());
    return kXuiOk;
}

// 0x82A15E10
int32_t XuiFigureFillGradient_SetStopColor(uint32_t index, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureGradient>(object, value, kXuiValueColor,
                                    [value, index](FigureGradient* gradient)
                                    {
                                        if (index >= gradient->stops.size())
                                            return kXuiErrorPropertyIndex;
                                        uint32_t& colour = gradient->stops[index].colour;
                                        if (colour != XuiValue_Number(value))
                                        {
                                            colour = XuiValue_Number(value);
                                            gradient->fill->flags |= kFillBrushDirty;
                                        }
                                        return kXuiOk;
                                    });
}

// 0x82A15EF8
int32_t XuiFigureFillGradient_GetStopColor(uint32_t index, void* object, XUIElementPropVal* value)
{
    if (!object || !value)
        return kXuiErrorArgument;
    const auto* const gradient = static_cast<const FigureGradient*>(object);
    if (index >= gradient->stops.size())
        return kXuiErrorPropertyIndex;
    XUIElementPropVal_SetColor(value, gradient->stops[index].colour);
    return kXuiOk;
}

// 0x82A15E80
int32_t XuiFigureFillGradient_SetStopPos(uint32_t index, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureGradient>(object, value, kXuiValueFloat,
                                    [value, index](FigureGradient* gradient)
                                    {
                                        if (index >= gradient->stops.size())
                                            return kXuiErrorPropertyIndex;
                                        float& position = gradient->stops[index].position;
                                        if (position != XuiValue_Float(value))
                                        {
                                            position = XuiValue_Float(value);
                                            gradient->fill->flags |= kFillBrushDirty;
                                        }
                                        return kXuiOk;
                                    });
}

// 0x82A15F60
int32_t XuiFigureFillGradient_GetStopPos(uint32_t index, void* object, XUIElementPropVal* value)
{
    if (!object || !value)
        return kXuiErrorArgument;
    const auto* const gradient = static_cast<const FigureGradient*>(object);
    if (index >= gradient->stops.size())
        return kXuiErrorPropertyIndex;
    XUIElementPropVal_SetFloat(value, gradient->stops[index].position);
    return kXuiOk;
}

// 0x82A14A30
int32_t XuiFigureStroke_SetStrokeWidth(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureStroke>(object, value, kXuiValueFloat,
                                  [value](FigureStroke* stroke)
                                  {
                                      stroke->width = XuiValue_Float(value);
                                      stroke->flags |= 1;
                                      return kXuiOk;
                                  });
}

// 0x82A14A70
int32_t XuiFigureStroke_SetStrokeColor(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue<FigureStroke>(object, value, kXuiValueColor,
                                  [value](FigureStroke* stroke)
                                  {
                                      stroke->colour = XuiValue_Number(value);
                                      stroke->flags |= 1;
                                      return kXuiOk;
                                  });
}

XuiPropDef MakeObjectProp(const char16_t* name, size_t offset, uint32_t flags,
                          const XuiPropDef* (*definitions)(uint32_t* count))
{
    XuiPropDef property = XuiMakeProp(name, kXuiValueObject, offset, nullptr, flags);
    property.getDefinitions = definitions;
    return property;
}

XuiPropDef MakeStopProp(const char16_t* name, uint32_t type, XuiPropSetter setter, XuiPropGetter getter)
{
    XuiPropDef property =
        XuiMakeProp(name, type, offsetof(FigureGradient, stops), nullptr, kXuiPropIndexed, setter, getter);
    property.getValueCount = XuiFigureFillGradient_GetStopColorCount;
    return property;
}

// 0x82A1A248
const XuiPropDef* XuiFigure_GetFillPropDefs(uint32_t* count)
{
    static const XuiPropDef properties[] = {
        XuiMakeProp(u"FillType", kXuiValueUnsigned, offsetof(FigureFill, type), XuiDefault_Unsigned(kFillSolid), 2,
                    XuiFigureFill_SetFillType),
        XuiMakeProp(u"FillColor", kXuiValueColor, offsetof(FigureFill, colour), XuiDefault_Color(0xFF0F0F80), 2,
                    XuiFigureFill_SetFillColor),
        XuiMakeProp(u"TextureFileName", kXuiValueString, offsetof(FigureFill, texture), XuiDefault_EmptyString(), 2,
                    XuiFigureFill_SetTextureFileName),
        MakeObjectProp(u"Gradient", offsetof(FigureFill, gradient), 2, XuiFigureFill_GetGradientPropDefs),
        XuiMakeProp(u"Translation", kXuiValueVector, offsetof(FigureFill, translation),
                    XuiDefault_Vector(0.0f, 0.0f, 0.0f), 0, XuiFigureFill_SetTranslation),
        XuiMakeProp(u"Scale", kXuiValueVector, offsetof(FigureFill, scale), XuiDefault_Vector(1.0f, 1.0f, 1.0f), 0,
                    XuiFigureFill_SetScale),
        XuiMakeProp(u"Rotation", kXuiValueFloat, offsetof(FigureFill, rotation), XuiDefault_Float(0.0f), 0,
                    XuiFigureFill_SetRotation),
        XuiMakeProp(u"WrapX", kXuiValueUnsigned, offsetof(FigureFill, flags), XuiDefault_Unsigned(0), 0,
                    XuiFigureFill_SetWrapX, XuiFigureFill_GetWrapX),
        XuiMakeProp(u"WrapY", kXuiValueUnsigned, offsetof(FigureFill, flags), XuiDefault_Unsigned(0), 0,
                    XuiFigureFill_SetWrapY, XuiFigureFill_GetWrapY),
        XuiMakeProp(u"BrushFlags", kXuiValueUnsigned, offsetof(FigureFill, flags), XuiDefault_Unsigned(0), 0,
                    XuiFigureFill_SetBrushFlags, XuiFigureFill_GetBrushFlags),
        XuiMakeProp(u"TransformVersion", kXuiValueUnsigned, offsetof(FigureFill, flags), XuiDefault_Unsigned(0), 0xA,
                    XuiFigureFill_SetTransformVersion, XuiFigureFill_GetTransformVersion),
    };
    *count = static_cast<uint32_t>(std::size(properties));
    return properties;
}

// 0x82A19D00
const XuiPropDef* XuiFigureFill_GetGradientPropDefs(uint32_t* count)
{
    static const XuiPropDef properties[] = {
        XuiMakeBoolProp(u"Radial", offsetof(FigureGradient, flags), 1, XuiDefault_False(),
                        XuiFigureFillGradient_SetRadial),
        XuiMakeProp(u"NumStops", kXuiValueInteger, offsetof(FigureGradient, stops), XuiDefault_Integer(0), 0xA,
                    XuiFigureFillGradient_SetNumStops,
                    [](uint32_t, void* object, XUIElementPropVal* value)
                    {
                        uint32_t stops = 0;
                        const int32_t result = XuiFigureFillGradient_GetStopColorCount(object, &stops);
                        if (result >= 0)
                            XUIElementPropVal_SetInt(value, static_cast<int32_t>(stops));
                        return result;
                    }),
        MakeStopProp(u"StopColor", kXuiValueColor, XuiFigureFillGradient_SetStopColor,
                     XuiFigureFillGradient_GetStopColor),
        MakeStopProp(u"StopPos", kXuiValueFloat, XuiFigureFillGradient_SetStopPos, XuiFigureFillGradient_GetStopPos),
    };
    *count = static_cast<uint32_t>(std::size(properties));
    return properties;
}

// 0x82A19AE8
const XuiPropDef* XuiFigure_GetStrokePropDefs(uint32_t* count)
{
    static const XuiPropDef properties[] = {
        XuiMakeProp(u"StrokeWidth", kXuiValueFloat, offsetof(FigureStroke, width), XuiDefault_Float(0.0f), 0,
                    XuiFigureStroke_SetStrokeWidth),
        XuiMakeProp(u"StrokeColor", kXuiValueColor, offsetof(FigureStroke, colour), XuiDefault_Color(0xFF0F0FEB), 0,
                    XuiFigureStroke_SetStrokeColor),
    };
    *count = static_cast<uint32_t>(std::size(properties));
    return properties;
}

// The outline.

struct FigurePoint
{
    float x, y;
};

float DistanceToLineSquared(const FigurePoint& start, const FigurePoint& direction, const FigurePoint& point)
{
    const float x = point.x - start.x;
    const float y = point.y - start.y;
    const float along = x * direction.x + y * direction.y;
    const float offX = x - along * direction.x;
    const float offY = y - along * direction.y;
    return offX * offX + offY * offY;
}

// 0x82A30300
bool XuiFigure_IsCubicBezierFlat(const FigurePoint (&curve)[4], float tolerance)
{
    const float x = curve[3].x - curve[0].x;
    const float y = curve[3].y - curve[0].y;
    const float lengthSquared = x * x + y * y;
    if (lengthSquared < tolerance)
        return true;
    const float length = std::sqrt(lengthSquared);
    const FigurePoint direction{x / length, y / length};
    return std::max(DistanceToLineSquared(curve[0], direction, curve[1]),
                    DistanceToLineSquared(curve[0], direction, curve[2])) < tolerance;
}

// 0x82A307D8. Adds the ends of the straight pieces the curve is cut into.
void XuiFigure_FlattenCubicBezier(const FigurePoint (&curve)[4], std::vector<FigurePoint>* points, int32_t depth)
{
    constexpr int32_t kMaxDepth = 16;
    if (depth >= kMaxDepth || XuiFigure_IsCubicBezierFlat(curve, 0.5f))
    {
        points->push_back(curve[3]);
        return;
    }
    const auto middle = [](const FigurePoint& a, const FigurePoint& b)
    { return FigurePoint{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f}; };
    const FigurePoint a = middle(curve[0], curve[1]);
    const FigurePoint b = middle(curve[1], curve[2]);
    const FigurePoint c = middle(curve[2], curve[3]);
    const FigurePoint ab = middle(a, b);
    const FigurePoint bc = middle(b, c);
    const FigurePoint centre = middle(ab, bc);
    XuiFigure_FlattenCubicBezier({curve[0], a, ab, centre}, points, depth + 1);
    XuiFigure_FlattenCubicBezier({centre, bc, c, curve[3]}, points, depth + 1);
}

// 0x82A36E70
std::vector<FigurePoint> XuiFigurePoints_Flatten(const FigureData* figure)
{
    std::vector<FigurePoint> points;
    for (size_t i = 0; i < figure->points.size(); ++i)
    {
        const XuiFigurePoint& from = figure->points[i];
        const XuiFigurePoint& to = figure->points[i + 1 < figure->points.size() ? i + 1 : 0];
        XuiFigure_FlattenCubicBezier(
            {{from.x, from.y}, {from.control1X, from.control1Y}, {from.control2X, from.control2Y}, {to.x, to.y}},
            &points, 0);
    }
    return points;
}

// 0x82A36F20
void XuiFigurePoints_ComputeExtents(FigureData* figure)
{
    figure->extents[0] = 0.0f;
    figure->extents[1] = 0.0f;
    if (figure->points.empty())
        return;
    figure->scale[0] = 1.0f;
    figure->scale[1] = 1.0f;
    FigurePoint low{};
    FigurePoint high{};
    for (const FigurePoint& point : XuiFigurePoints_Flatten(figure))
    {
        low = {std::min(low.x, point.x), std::min(low.y, point.y)};
        high = {std::max(high.x, point.x), std::max(high.y, point.y)};
    }
    figure->extents[0] = high.x - low.x;
    figure->extents[1] = high.y - low.y;
    figure->flags |= kFigureHasExtents;
}

// 0x82A311A0
bool XuiFigure_PointInPolygon(const std::vector<FigurePoint>& polygon, const FigurePoint& point)
{
    bool inside = false;
    for (size_t i = 0; i < polygon.size(); ++i)
    {
        const FigurePoint& a = polygon[i];
        const FigurePoint& b = polygon[i ? i - 1 : polygon.size() - 1];
        if ((a.y <= point.y) == (b.y <= point.y))
            continue;
        if (point.x < (point.y - a.y) * (b.x - a.x) / (b.y - a.y) + a.x)
            inside = !inside;
    }
    return inside;
}

// 0x82A3CC40
int32_t XuiFigure_ObjectProc_helper_82A3CC40(FigureData* figure, XuiFigureShape** shape)
{
    *shape = figure->shape;
    if ((figure->flags & kFigureShapeDirty) == 0)
        return kXuiOk;
    if (figure->shape)
    {
        XuiFigure_shared_82A54E18(figure->shape);
        figure->shape = nullptr;
    }
    if ((figure->flags & kFigureHasExtents) == 0)
        XuiFigurePoints_ComputeExtents(figure);
    for (size_t i = 0; i < 2; ++i)
        figure->scale[i] = figure->extents[i] == 0.0f ? 1.0f : figure->size[i] / figure->extents[i];
    const int32_t result = XuiFigure_ObjectProc_helper_82A55BE8(
        figure->points.data(), static_cast<int32_t>(figure->points.size()), figure->scale, &figure->shape);
    *shape = figure->shape;
    figure->flags &= ~kFigureShapeDirty;
    return result;
}

// The fill's brush.

Matrix44 Translation(float x, float y, float z)
{
    Matrix44 matrix = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
    matrix.r[3] = {x, y, z, 1.0f};
    return matrix;
}

Matrix44 RotationZ(float degrees)
{
    const float angle = degrees * 0.017453292f;
    const float sine = std::sin(angle);
    const float cosine = std::cos(angle);
    return Matrix44{
        {{cosine, sine, 0.0f, 0.0f}, {-sine, cosine, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}}};
}

// 0x82A312C8. A texture is scaled and turned about the figure's middle, in pixels.
void XuiFigure_ObjectProc_helper_82A312C8(FigureFill* fill, float width, float height)
{
    if ((fill->flags & kFillMatrixDirty) == 0)
        return;
    Matrix44 matrix = Matrix44_Multiply(Translation(width * -0.5f, height * -0.5f, 0.0f),
                                        Matrix44_Scaling(fill->scale[0], fill->scale[1], fill->scale[2]));
    matrix = Matrix44_Multiply(matrix, RotationZ(fill->rotation));
    fill->matrix = Matrix44_Multiply(matrix, Translation(width * 0.5f, height * 0.5f, 0.0f));
    fill->flags &= ~kFillMatrixDirty;
}

// 0x82A313D8. A gradient's the same with the figure as one unit.
void XuiFigure_ObjectProc_helper_82A313D8(FigureFill* fill, float width, float height)
{
    if ((fill->flags & kFillMatrixDirty) == 0)
        return;
    Matrix44 matrix =
        Matrix44_Multiply(Matrix44_Scaling(1.0f / width, 1.0f / height, 1.0f), Translation(-0.5f, -0.5f, 0.0f));
    matrix = Matrix44_Multiply(matrix, Matrix44_Scaling(fill->scale[0], fill->scale[1], fill->scale[2]));
    matrix = Matrix44_Multiply(matrix, RotationZ(fill->rotation));
    fill->matrix = Matrix44_Multiply(matrix, Translation(0.5f, 0.5f, 0.0f));
    fill->flags &= ~kFillMatrixDirty;
}

// 0x821C2B20. Version 1: turned and scaled at the corner, then moved so that the middles meet.
void XuiFigure_ObjectProc_helper_821C2B20(FigureFill* fill, float width, float height, float brushWidth,
                                          float brushHeight)
{
    if ((fill->flags & kFillMatrixDirty) == 0)
        return;
    Matrix44 matrix = Matrix44_Multiply(
        RotationZ(fill->rotation), Matrix44_Scaling(fill->scale[0] / brushWidth, fill->scale[1] / brushHeight, 0.0f));
    const FigurePoint right{width * matrix.r[0].x, width * matrix.r[0].y};
    const FigurePoint bottom{height * matrix.r[1].x, height * matrix.r[1].y};
    const FigurePoint corner{right.x + bottom.x, right.y + bottom.y};
    matrix.r[3].x =
        bottom.x * fill->translation[1] + right.x * fill->translation[0] + (0.5f - corner.x * 0.5f);
    matrix.r[3].y =
        bottom.y * fill->translation[1] + right.y * fill->translation[0] + (0.5f - corner.y * 0.5f);
    fill->matrix = matrix;
    fill->flags &= ~kFillMatrixDirty;
}

// 0x821C1580. From the figure's coordinates to the brush's.
Matrix44 XuiFigure_ObjectProc_helper_821C1580(FigureFill* fill, float width, float height)
{
    uint32_t textureWidth = 1;
    uint32_t textureHeight = 1;
    if (fill->type == kFillTexture && fill->brush)
        XuiNineGrid_util(fill->brush, &textureWidth, &textureHeight);
    if ((fill->flags & kFillVersionMask) != 0)
    {
        float brushWidth = width;
        float brushHeight = height;
        if (fill->type == kFillTexture)
        {
            brushWidth = static_cast<float>(textureWidth);
            brushHeight = static_cast<float>(textureHeight);
        }
        else if (fill->type == kFillLinear)
        {
            brushWidth = brushHeight = std::min(width, height);
        }
        else if (fill->type == kFillRadial)
        {
            brushWidth = brushHeight = std::max(width, height);
        }
        XuiFigure_ObjectProc_helper_821C2B20(fill, width, height, brushWidth, brushHeight);
        return fill->matrix;
    }
    Matrix44 matrix = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
    if (fill->type == kFillTexture)
    {
        XuiFigure_ObjectProc_helper_82A312C8(fill, width, height);
        matrix = Matrix44_Multiply(fill->matrix, Matrix44_Scaling(1.0f / static_cast<float>(textureWidth),
                                                                  1.0f / static_cast<float>(textureHeight), 1.0f));
    }
    else if (fill->type == kFillLinear || fill->type == kFillRadial)
    {
        XuiFigure_ObjectProc_helper_82A313D8(fill, width, height);
        matrix = fill->matrix;
    }
    return Matrix44_Multiply(matrix, Translation(fill->translation[0], fill->translation[1], fill->translation[2]));
}

int32_t MakeFillBrush(FigureFill* fill)
{
    switch (fill->type)
    {
    case kFillSolid:
        return Class820683B0_Create(fill->colour, &fill->brush);
    case kFillLinear:
    case kFillRadial:
    {
        const FigureGradient& gradient = fill->gradient;
        const int32_t count = static_cast<int32_t>(gradient.stops.size());
        if (count < 2)
            return kXuiOk;
        return (gradient.flags & 1) != 0 ? Class820683E8_Create(gradient.stops.data(), count, &fill->brush)
                                         : Class820683CC_Create(gradient.stops.data(), count, &fill->brush);
    }
    case kFillTexture:
    {
        if (!fill->texture)
            return kXuiOk;
        char16_t* path = nullptr;
        int32_t result = XuiImage_ComposePath(&path, fill->figure, fill->texture);
        if (result < 0)
            return result;
        result = XuiTexture_Create(path, &fill->brush);
        XuiFree(path);
        return result;
    }
    default:
        return kXuiOk;
    }
}

// 0x821C30B8
int32_t XuiFigure_ObjectProc_helper_821C30B8(FigureFill* fill, float width, float height, void** brush)
{
    *brush = nullptr;
    if ((fill->flags & kFillBrushDirty) != 0)
    {
        fill->flags |= kFillMatrixDirty;
        if (fill->brush)
        {
            XuiBrush_Delete(fill->brush);
            fill->brush = nullptr;
        }
        const int32_t result = MakeFillBrush(fill);
        if (result < 0)
            return result;
    }
    if ((fill->flags & kFillMatrixDirty) != 0)
    {
        const Matrix44 matrix = XuiFigure_ObjectProc_helper_821C1580(fill, width, height);
        if (fill->brush)
            XuiFigure_util_822709B8(fill->brush, &matrix);
        fill->flags &= ~kFillBrushDirty;
    }
    *brush = fill->brush;
    return kXuiOk;
}

// 0x82A2DD60
int32_t XuiFigure_ObjectProc_helper_82A2DD60(FigureStroke* stroke, void** brush)
{
    if ((stroke->flags & 1) != 0)
    {
        if (stroke->brush)
        {
            XuiBrush_Delete(stroke->brush);
            stroke->brush = nullptr;
        }
        const int32_t result = Class820683B0_Create(stroke->colour, &stroke->brush);
        if (result < 0)
            return result;
        stroke->flags &= ~1u;
    }
    *brush = stroke->brush;
    return kXuiOk;
}

// The messages.

int32_t DrawFigure(FigureData* figure, void* dc)
{
    XuiFigureShape* shape = nullptr;
    int32_t result = XuiFigure_ObjectProc_helper_82A3CC40(figure, &shape);
    if (result < 0 || !shape)
        return result;
    if (figure->fill.type != kFillNone)
    {
        void* brush = nullptr;
        result = XuiFigure_ObjectProc_helper_821C30B8(&figure->fill, figure->size[0], figure->size[1], &brush);
        if (result < 0)
            return result;
        if (brush)
        {
            ComObject_CallVf8(dc, brush, (figure->fill.flags & 0xFF) >> 2);
            ComObject_CallVf11(dc, shape);
        }
    }
    if (figure->stroke.width >= 1.0f)
    {
        void* brush = nullptr;
        result = XuiFigure_ObjectProc_helper_82A2DD60(&figure->stroke, &brush);
        if (result < 0)
            return result;
        Common_util_82A54A80(dc, brush);
        result = XuiFigure_ObjectProc_helper_82A52CE8(dc, shape, figure->stroke.width,
                                                      (figure->flags & kFigureClosed) != 0);
    }
    return result;
}

int32_t RenderFigure(FigureData* figure, XuiMessage* message)
{
    message->isHandled = 1;
    if (figure->points.empty())
        return kXuiOk;
    auto* const data = static_cast<XuiRenderData*>(message->payload);
    XuiRenderSavedState saved;
    int32_t result = Common_util_8223F9D8(figure->object, data, &saved);
    if (result < 0)
        return result;
    result = DrawFigure(figure, data->deviceContext);
    XuiImagePresenter_Forward8222AFF8(figure->object, data, &saved);
    return result;
}

// 0x82A3C8C0
int32_t XuiFigure_ObjectProc_helper_82A3C8C0(FigureData* figure, XuiMessage* message)
{
    auto* const data = static_cast<XuiHitTestData*>(message->payload);
    message->isHandled = 1;
    void* base = nullptr;
    int32_t result = XuiGetBaseObject(figure->object, &base);
    if (result < 0)
        return result;
    XuiHitTestData inBounds;
    XuiMessage boundsMessage;
    XuiObject_XuiMessage_82A661E0(&boundsMessage, kXmHitTest);
    XuiObject_XuiMessageSetData(&boundsMessage, &inBounds, sizeof(inBounds));
    inBounds = {data->x, data->y, 0};
    result = XuiSendMessage(base, &boundsMessage);
    if (result < 0 || !inBounds.isInside)
        return result < 0 ? result : kXuiOk;
    Matrix44 toRoot;
    XuiComboBox_util_82A250C8(figure->object, &toRoot);
    const Matrix44 fromRoot = Matrix_Inverse(toRoot);
    const float x = static_cast<float>(data->x);
    const float y = static_cast<float>(data->y);
    const float w = x * fromRoot.r[0].w + y * fromRoot.r[1].w + fromRoot.r[3].w;
    const FigurePoint point{(x * fromRoot.r[0].x + y * fromRoot.r[1].x + fromRoot.r[3].x) / w / figure->scale[0],
                            (x * fromRoot.r[0].y + y * fromRoot.r[1].y + fromRoot.r[3].y) / w / figure->scale[1]};
    if (XuiFigure_PointInPolygon(XuiFigurePoints_Flatten(figure), point))
        data->isInside = 1;
    return kXuiOk;
}

// 0x821D8848. Messages 1000 to 1007 edit the points and are only for design tools.
int32_t XuiFigure_ObjectProc_helper(void*, XuiMessage* message, void* instance)
{
    auto* const figure = static_cast<FigureData*>(instance);
    switch (message->id)
    {
    case kXmRender:
        return RenderFigure(figure, message);
    case kXmHitTest:
        return XuiFigure_ObjectProc_helper_82A3C8C0(figure, message);
    case kXmSize:
    {
        const auto* const data = static_cast<const XuiSizeData*>(message->payload);
        figure->size[0] = data->newWidth;
        figure->size[1] = data->newHeight;
        figure->fill.flags |= kFillMatrixDirty;
        figure->flags |= kFigureShapeDirty;
        message->isHandled = 1;
        return kXuiOk;
    }
    case kXmDiscardResources:
        if ((*static_cast<const uint32_t*>(message->payload) & 1) != 0)
        {
            if (figure->fill.brush)
            {
                XuiBrush_Delete(figure->fill.brush);
                figure->fill.brush = nullptr;
            }
            figure->fill.flags |= kFillBrushDirty;
        }
        return kXuiOk;
    case kXmInitResources:
    {
        XuiFigureShape* shape = nullptr;
        void* brush = nullptr;
        XuiFigure_ObjectProc_helper_82A3CC40(figure, &shape);
        XuiFigure_ObjectProc_helper_821C30B8(&figure->fill, figure->size[0], figure->size[1], &brush);
        return kXuiOk;
    }
    default:
        return kXuiOk;
    }
}

// 0x82A22AD8
int32_t XuiFigure_CreateInstance(void* object, void** instance)
{
    const int32_t result = XuiInstance_Create<FigureData>(object, instance);
    if (result >= 0)
        static_cast<FigureData*>(*instance)->fill.figure = object;
    return result;
}

FigureData* FigureOf(void* object)
{
    void* const figure = XuiGetClassObject(object, g_xuiFigureClass);
    void* instance = nullptr;
    if (figure)
        XuiCpp_InstanceFromHandle(figure, &instance);
    return static_cast<FigureData*>(instance);
}

// 0x82A26238
int32_t ReplaySaving_util_helper_82A26238(FigureFill* fill, uint32_t type, uint32_t colour,
                                          const XuiGradientStop* stops, int32_t count, float angle, const float* scale,
                                          const float* offset)
{
    fill->flags |= kFillBrushDirty | kFillMatrixDirty;
    if (type >= kFillTexture)
    {
        fill->type = kFillNone;
        return kXuiErrorArgument;
    }
    if (type == kFillSolid)
        fill->colour = colour;
    if (type == kFillLinear || type == kFillRadial)
    {
        fill->gradient.stops.clear();
        if (stops && count > 0)
            fill->gradient.stops.assign(stops, stops + count);
        fill->gradient.flags = (fill->gradient.flags & ~1u) | (type == kFillRadial ? 1u : 0u);
    }
    fill->rotation = angle;
    fill->type = type;
    fill->scale[0] = scale[0];
    fill->scale[1] = scale[1];
    fill->translation[0] = offset[0];
    fill->translation[1] = offset[1];
    return kXuiOk;
}
} // namespace

int32_t XuiFigure_Register()
{
    static const XuiPropDef properties[] = {
        MakeObjectProp(u"Stroke", offsetof(FigureData, stroke), 2, XuiFigure_GetStrokePropDefs),
        MakeObjectProp(u"Fill", offsetof(FigureData, fill), 0, XuiFigure_GetFillPropDefs),
        XuiMakeBoolProp(u"Closed", offsetof(FigureData, flags), kFigureClosed, nullptr, nullptr, 2),
        XuiMakeProp(u"Points", kXuiValueCustom, offsetof(FigureData, points), nullptr, 2),
    };
    return XuiClass_Register(u"XuiFigure", u"XuiElement", XuiFigure_ObjectProc_helper, XuiFigure_CreateInstance,
                             XuiInstance_Delete<FigureData>, properties, static_cast<uint32_t>(std::size(properties)),
                             &g_xuiFigureClass);
}

int32_t XuiFigure_SetPoints(void* figure, const float* size, const XuiFigurePoint* points, size_t count)
{
    FigureData* const data = FigureOf(figure);
    if (!data)
        return kXuiErrorNoElement;
    data->points.assign(points, points + count);
    data->extents[0] = size[0];
    data->extents[1] = size[1];
    data->flags |= kFigureHasExtents | kFigureShapeDirty;
    return kXuiOk;
}

// 0x82A27270
void ReplaySaving_util_82A27270(void* element, int32_t type, uint32_t colour, const XuiGradientStop* stops,
                                int32_t count, float angle, const float* scale, const float* offset)
{
    if (FigureData* const figure = FigureOf(element))
        ReplaySaving_util_helper_82A26238(&figure->fill, static_cast<uint32_t>(type), colour, stops, count, angle,
                                          scale, offset);
}

// 0x82A256B0
int32_t Class82155C60_util_82A256B0(void* image, const char16_t* path)
{
    FigureData* const figure = FigureOf(image);
    return figure ? SetTexture(&figure->fill, path) : kXuiErrorNoElement;
}
