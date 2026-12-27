#pragma once

#include <algorithm>
#include <compare>
#include <cstdint>
#include <vector>

#ifdef _MSC_VER
#include <intrin.h>
#endif

// Exact integer geometry. Polygons are convex and clockwise, so what is inside lies right of every edge.

namespace pathengine
{
struct Point
{
    int32_t x = 0;
    int32_t y = 0;

    friend bool operator==(const Point&, const Point&) = default;
    friend auto operator<=>(const Point&, const Point&) = default;
};

inline Point operator+(Point a, Point b)
{
    return {a.x + b.x, a.y + b.y};
}

inline Point operator-(Point a, Point b)
{
    return {a.x - b.x, a.y - b.y};
}

inline int64_t Cross(Point a, Point b)
{
    return static_cast<int64_t>(a.x) * b.y - static_cast<int64_t>(a.y) * b.x;
}

inline int64_t Dot(Point a, Point b)
{
    return static_cast<int64_t>(a.x) * b.x + static_cast<int64_t>(a.y) * b.y;
}

// Above 0 when p is left of a to b, below 0 when it's right.
inline int64_t Side(Point a, Point b, Point p)
{
    return Cross(b - a, p - a);
}

// 1 when p is left of the direction, 2 when it's right, 0 when it's along it.
inline int32_t SideOf(Point direction, Point p)
{
    const int64_t cross = Cross(direction, p);
    return cross > 0 ? 1 : cross < 0 ? 2 : 0;
}

// The length cut to an integer, as every distance here.
int32_t Length(Point v);

// a * b against c * d, over 128 bits: below 0, 0 or above 0.
inline int32_t CompareProducts(int64_t a, int64_t b, int64_t c, int64_t d)
{
#ifdef _MSC_VER
    int64_t high1;
    int64_t high2;
    const auto low1 = static_cast<uint64_t>(_mul128(a, b, &high1));
    const auto low2 = static_cast<uint64_t>(_mul128(c, d, &high2));
    if (high1 != high2)
        return high1 < high2 ? -1 : 1;
    return low1 < low2 ? -1 : low1 > low2 ? 1 : 0;
#else
    const __int128 first = static_cast<__int128>(a) * b;
    const __int128 second = static_cast<__int128>(c) * d;
    return first < second ? -1 : first > second ? 1 : 0;
#endif
}

// A place along a segment as a fraction; the denominator is above 0.
struct Ratio
{
    int64_t n = 0;
    int64_t d = 1;
};

inline bool operator<(Ratio a, Ratio b)
{
    return CompareProducts(a.n, b.d, b.n, a.d) < 0;
}

inline double Value(Ratio r)
{
    return static_cast<double>(r.n) / static_cast<double>(r.d);
}

struct Span
{
    Ratio from{0, 1};
    Ratio to{1, 1};
};

struct Box
{
    Point min;
    Point max;

    bool Overlaps(const Box& other) const // shares more than a border
    {
        return min.x < other.max.x && other.min.x < max.x && min.y < other.max.y && other.min.y < max.y;
    }
    bool Touches(const Box& other) const
    {
        return min.x <= other.max.x && other.min.x <= max.x && min.y <= other.max.y && other.min.y <= max.y;
    }
    bool Contains(Point p) const
    {
        return p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y;
    }
};

inline Box BoxOf(Point a, Point b)
{
    return {{std::min(a.x, b.x), std::min(a.y, b.y)}, {std::max(a.x, b.x), std::max(a.y, b.y)}};
}

Box BoxOf(const Point* points, int32_t count);

// On the polygon's border or inside it.
bool Inside(const Point* polygon, int32_t count, Point p);

// The closed stretch of the segment in the polygon, where a touch counts too; false when there is none.
bool Clip(const Point* polygon, int32_t count, Point a, Point b, Span& span);

// Whether the segment has a stretch in the polygon's open inside.
bool PassesThrough(const Point* polygon, int32_t count, Point a, Point b);

// Whether two polygons share area.
bool PolygonsOverlap(const Point* a, int32_t countA, const Point* b, int32_t countB);

// The strictly convex clockwise outline of the points.
std::vector<Point> Hull(std::vector<Point> points);

// Every origin at which the outline would overlap the points' hull.
std::vector<Point> Expand(const std::vector<Point>& points, const std::vector<Point>& outline);

// A closed half plane: what isn't left of a to b.
struct HalfPlane
{
    Point a;
    Point b;

    friend bool operator==(const HalfPlane&, const HalfPlane&) = default;
    friend auto operator<=>(const HalfPlane&, const HalfPlane&) = default;
};
} // namespace pathengine
