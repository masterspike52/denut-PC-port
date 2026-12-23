#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

#include "xui/render.h"
#include "xui/render_dc.h"

using namespace xui;

namespace
{
struct Point
{
    float x;
    float y;
};

bool operator==(const Point& a, const Point& b)
{
    return a.x == b.x && a.y == b.y;
}

struct Cubic
{
    Point from;
    Point control1;
    Point control2;
    Point to;
};
} // namespace

struct XuiFigureShape // 60 bytes on the Xbox, where the figure's extent follows
{
    std::vector<Point> points;     // 0x04, the last one is the first one again
    std::vector<uint16_t> indices; // 0x0C, triangles, when it can't be drawn as a fan
    std::vector<Point> stroke;     // 0x14, a strip
    float strokeWidth = 0.0f;      // 0x20
    int32_t primitives = 0;        // 0x24
    int32_t openPoints = 0;        // 0x38, those before the line back to the first point
};

namespace
{
constexpr float kFlatness = 0.5f;

// 0x82A566E0, but a vector without length stays without.
Point Normalized(const Point& v)
{
    const float length = std::sqrt(v.x * v.x + v.y * v.y);
    return length > 0.0f ? Point{v.x / length, v.y / length} : Point{0.0f, 0.0f};
}

// 0x8206824C's class: the figure's outline, which also finds out whether it's convex.
struct Outline
{
    std::vector<Point> points;
    bool convex = true;
    float turn = 0.0f; // the first corner's

    // 0x82A50E18
    void Add(const Point& point)
    {
        points.push_back(point);
        if (points.size() < 3 || !convex)
            return;
        const Point& last = points[points.size() - 2];
        const Point& before = points[points.size() - 3];
        const Point along = Normalized({point.x - last.x, point.y - last.y});
        const Point across = Normalized({-(last.y - before.y), last.x - before.x});
        const float side = along.x * across.x + along.y * across.y;
        if (std::fabs(side) < 0.0001f)
            return;
        if (turn == 0.0f)
            turn = side;
        else if (turn * side < 0.0f)
            convex = false;
    }
};

float DistanceSquaredToLine(const Point& start, const Point& direction, const Point& point)
{
    const Point offset{point.x - start.x, point.y - start.y};
    const float along = (offset.x * direction.x + offset.y * direction.y) /
                        (direction.x * direction.x + direction.y * direction.y);
    const float x = offset.x - direction.x * along;
    const float y = offset.y - direction.y * along;
    return x * x + y * y;
}

// 0x82A30300
bool IsFlat(const Cubic& cubic)
{
    const Point chord{cubic.to.x - cubic.from.x, cubic.to.y - cubic.from.y};
    if (chord.x * chord.x + chord.y * chord.y < kFlatness)
        return true;
    const Point direction = Normalized(chord);
    return std::max(DistanceSquaredToLine(cubic.from, direction, cubic.control1),
                    DistanceSquaredToLine(cubic.from, direction, cubic.control2)) < kFlatness;
}

Point Middle(const Point& a, const Point& b)
{
    return {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
}

// 0x82A307D8. The Xbox has no limit, which only a broken figure reaches.
void Flatten(Outline* outline, const Cubic& cubic, int32_t depth)
{
    constexpr int32_t kMostHalvings = 16;
    if (depth >= kMostHalvings || IsFlat(cubic))
    {
        outline->Add(cubic.to);
        return;
    }
    const Point a = Middle(cubic.from, cubic.control1);
    const Point b = Middle(cubic.control1, cubic.control2);
    const Point c = Middle(cubic.control2, cubic.to);
    const Point ab = Middle(a, b);
    const Point bc = Middle(b, c);
    const Point middle = Middle(ab, bc);
    Flatten(outline, {cubic.from, a, ab, middle}, depth + 1);
    Flatten(outline, {middle, bc, c, cubic.to}, depth + 1);
}

// Cuts a polygon into triangles by its ears, in O'Rourke's way.
class Polygon
{
public:
    // 0x82A505A0 for each point, then 0x82A53BC8
    explicit Polygon(const std::vector<Point>& points)
        : m_points(points), m_previous(points.size()), m_next(points.size()), m_ears(points.size()),
          m_count(static_cast<int32_t>(points.size()))
    {
        int32_t lowest = 0;
        for (int32_t i = 0; i < m_count; ++i)
        {
            m_previous[i] = i ? i - 1 : m_count - 1;
            m_next[i] = i + 1 < m_count ? i + 1 : 0;
            if (points[i].y < points[lowest].y)
                lowest = i;
        }
        const int32_t previous = lowest ? m_previous[lowest] : m_previous[m_previous[0]];
        m_reversed = Side(lowest, m_next[lowest], previous) <= 0;
        if (m_points[0] == m_points[m_previous[0]])
            Unlink(m_previous[0]);
    }

    // 0x82A53C70
    void Triangulate(std::vector<uint16_t>* indices, size_t most)
    {
        ForEach([this](int32_t i) { m_ears[i] = IsDiagonal(m_previous[i], m_next[i]); });
        bool force = false; // none has been an ear, so the next one is taken as it is
        while (m_count > 3)
        {
            int32_t ear = m_head;
            int32_t left = m_count;
            while (left && !m_ears[ear] && !force)
            {
                ear = m_next[ear];
                --left;
            }
            force = !left;
            if (force)
                continue;
            const int32_t previous = m_previous[ear];
            const int32_t next = m_next[ear];
            Emit(indices, most, ear, next, previous);
            m_ears[previous] = IsDiagonal(m_previous[previous], next);
            m_ears[next] = IsDiagonal(previous, m_next[next]);
            Unlink(ear);
            m_head = next;
        }
        Emit(indices, most, m_head, m_next[m_head], m_previous[m_head]);
    }

private:
    static void Emit(std::vector<uint16_t>* indices, size_t most, int32_t a, int32_t b, int32_t c)
    {
        if (indices->size() + 3 > most)
            return;
        indices->push_back(static_cast<uint16_t>(a));
        indices->push_back(static_cast<uint16_t>(b));
        indices->push_back(static_cast<uint16_t>(c));
    }

    template <typename Function>
    void ForEach(Function&& function)
    {
        int32_t i = m_head;
        do
        {
            function(i);
            i = m_next[i];
        } while (i != m_head);
    }

    void Unlink(int32_t i)
    {
        m_next[m_previous[i]] = m_next[i];
        m_previous[m_next[i]] = m_previous[i];
        --m_count;
    }

    // Which side of a to b the point c is on: 1, -1, or 0 when it's near the line.
    int32_t Side(int32_t a, int32_t b, int32_t c) const
    {
        const Point& p = m_points[a];
        const Point& q = m_points[b];
        const Point& r = m_points[c];
        const float area = (r.y - p.y) * (q.x - p.x) - (q.y - p.y) * (r.x - p.x);
        const int32_t side = area > 0.5f ? 1 : area < -0.5f ? -1 : 0;
        return m_reversed ? -side : side;
    }

    bool IsBetween(int32_t a, int32_t b, int32_t c) const
    {
        if (Side(a, b, c))
            return false;
        const Point& p = m_points[a];
        const Point& q = m_points[b];
        const Point& r = m_points[c];
        if (p.x != q.x)
            return (p.x <= r.x && r.x <= q.x) || (p.x >= r.x && r.x >= q.x);
        return (p.y <= r.y && r.y <= q.y) || (p.y >= r.y && r.y >= q.y);
    }

    bool Intersect(int32_t a, int32_t b, int32_t c, int32_t d) const
    {
        const int32_t abc = Side(a, b, c);
        const int32_t abd = Side(a, b, d);
        const int32_t cda = Side(c, d, a);
        const int32_t cdb = Side(c, d, b);
        if (abc && abd && cda && cdb && abc != abd && cda != cdb)
            return true;
        return IsBetween(a, b, c) || IsBetween(a, b, d) || IsBetween(c, d, a) || IsBetween(c, d, b);
    }

    // Whether the line from a to b starts into the polygon.
    bool IsInCone(int32_t a, int32_t b) const
    {
        const int32_t next = m_next[a];
        const int32_t previous = m_previous[a];
        if (Side(a, next, previous) >= 0)
            return Side(a, b, previous) > 0 && Side(b, a, next) > 0;
        return Side(a, b, next) < 0 || Side(b, a, previous) < 0;
    }

    bool IsDiagonal(int32_t a, int32_t b)
    {
        if (!IsInCone(a, b) || !IsInCone(b, a))
            return false;
        bool clear = true;
        ForEach([&](int32_t i) {
            const int32_t next = m_next[i];
            if (clear && i != a && i != b && next != a && next != b && Intersect(a, b, i, next))
                clear = false;
        });
        return clear;
    }

    const std::vector<Point>& m_points;
    std::vector<int32_t> m_previous;
    std::vector<int32_t> m_next;
    std::vector<bool> m_ears;
    int32_t m_head = 0;
    int32_t m_count;
    bool m_reversed = false;
};

// 0x82A529A8. Each line is as wide as the stroke, outside the points for a clockwise figure.
void MakeStroke(XuiFigureShape* shape, float width)
{
    const std::vector<Point>& points = shape->points;
    const size_t count = points.size();
    shape->stroke.clear();
    shape->stroke.reserve(5 * count);
    for (size_t i = 0; i < count; ++i)
    {
        const Point& from = points[i];
        const Point& to = points[(i + 1) % (count - 1)];
        const Point along = Normalized({to.x - from.x, to.y - from.y});
        const Point out{along.y * width, -(along.x * width)};
        const Point outerFrom{from.x + out.x, from.y + out.y};
        const Point outerTo{to.x + out.x, to.y + out.y};
        if (i)
            shape->stroke.push_back(outerFrom);
        if (i == count - 1 && i)
            break;
        if (i)
            shape->stroke.insert(shape->stroke.end(), {outerFrom, from, outerTo, to});
        else
            shape->stroke.insert(shape->stroke.end(), {from, outerFrom, to, outerTo});
    }
    shape->strokeWidth = width;
}
} // namespace

// 0x82A55BE8 with 0x82A55830. A figure without an area gets a shape that draws nothing.
int32_t XuiFigure_ObjectProc_helper_82A55BE8(const XuiFigurePoint* points, int32_t count, const float* scale,
                                             XuiFigureShape** shape)
{
    if (!SharedContext())
        return kXuiErrorUnexpected;
    const auto scaled = [scale](float x, float y) { return Point{x * scale[0], y * scale[1]}; };
    auto* const made = new XuiFigureShape;
    *shape = made;
    if (count <= 0)
        return 0;
    Outline outline;
    outline.Add(scaled(points[0].x, points[0].y));
    for (int32_t i = 0; i < count; ++i)
    {
        const XuiFigurePoint& from = points[i];
        const XuiFigurePoint& to = points[i + 1 < count ? i + 1 : 0];
        made->openPoints = static_cast<int32_t>(outline.points.size());
        Flatten(&outline,
                {scaled(from.x, from.y), scaled(from.control1X, from.control1Y), scaled(from.control2X, from.control2Y),
                 scaled(to.x, to.y)},
                0);
    }
    made->primitives = static_cast<int32_t>(outline.points.size()) - 3;
    if (made->primitives < 1)
        return 0;
    made->points = std::move(outline.points);
    if (!outline.convex)
        Polygon(made->points).Triangulate(&made->indices, 3 * static_cast<size_t>(made->primitives));
    return 0;
}

// 0x82A54E18
void XuiFigure_shared_82A54E18(XuiFigureShape* shape)
{
    delete shape;
}

// 0x821C3AA0
int32_t ComObject_CallVf11(void* dc, const XuiFigureShape* shape)
{
    if (!dc || !shape)
        return kXuiErrorArgument;
    DeviceContext& context = *ContextOf(dc);
    SetVertexShader(context, kFillVertexShader);
    if (shape->points.empty())
        return 0;
    if (shape->indices.empty())
        return Draw(context, 2, static_cast<uint32_t>(shape->primitives), shape->points.data(), sizeof(Point));
    std::vector<Point> triangles;
    triangles.reserve(shape->indices.size());
    for (const uint16_t index : shape->indices)
        triangles.push_back(shape->points[index]);
    return Draw(context, 0, static_cast<uint32_t>(triangles.size() / 3), triangles.data(), sizeof(Point));
}

// 0x82A52CE8 with 0x82A52C10
int32_t XuiFigure_ObjectProc_helper_82A52CE8(void* dc, XuiFigureShape* shape, float width, int32_t closed)
{
    constexpr float kIdentity[2][4] = {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}};
    constexpr uint32_t kMatrixConstants = 10;
    if (!dc || !shape)
        return kXuiErrorArgument;
    DeviceContext& context = *ContextOf(dc);
    SetVertexShader(context, kFillVertexShader);
    D3DDevice_SetVertexShaderConstantF(context.device, kMatrixConstants, kIdentity[0], 2, 0);
    if (width < 1.0f || shape->points.size() < 2)
        return 0;
    if (width != shape->strokeWidth)
        MakeStroke(shape, width);
    const int32_t primitives = closed ? static_cast<int32_t>(shape->stroke.size()) - 2 : 5 * shape->openPoints - 8;
    return Draw(context, 1, static_cast<uint32_t>(std::max(primitives, 0)), shape->stroke.data(), sizeof(Point));
}
