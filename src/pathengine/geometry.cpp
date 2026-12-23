#include "pathengine/geometry.h"

#include <cmath>

namespace pathengine
{
namespace
{
// Appends one half of the hull; going over the sorted points forwards gives the left and top side.
void HalfHull(const std::vector<Point>& points, bool forwards, std::vector<Point>& out)
{
    const size_t first = out.size();
    for (size_t i = 0; i < points.size(); ++i)
    {
        const Point p = points[forwards ? i : points.size() - 1 - i];
        while (out.size() >= first + 2 && Side(out[out.size() - 2], out[out.size() - 1], p) >= 0)
            out.pop_back();
        out.push_back(p);
    }
    out.pop_back();
}
} // namespace

int32_t Length(Point v)
{
    const double x = v.x;
    const double y = v.y;
    return static_cast<int32_t>(std::sqrt(x * x + y * y));
}

Box BoxOf(const Point* points, int32_t count)
{
    Box box{points[0], points[0]};
    for (int32_t i = 1; i < count; ++i)
    {
        box.min.x = std::min(box.min.x, points[i].x);
        box.min.y = std::min(box.min.y, points[i].y);
        box.max.x = std::max(box.max.x, points[i].x);
        box.max.y = std::max(box.max.y, points[i].y);
    }
    return box;
}

bool Inside(const Point* polygon, int32_t count, Point p)
{
    for (int32_t i = 0; i < count; ++i)
    {
        if (Side(polygon[i], polygon[i + 1 < count ? i + 1 : 0], p) > 0)
            return false;
    }
    return true;
}

bool Clip(const Point* polygon, int32_t count, Point a, Point b, Span& span)
{
    span = {};
    for (int32_t i = 0; i < count; ++i)
    {
        const Point u = polygon[i];
        const Point v = polygon[i + 1 < count ? i + 1 : 0];
        const int64_t insideA = -Side(u, v, a);
        const int64_t insideB = -Side(u, v, b);
        if (insideA < 0 && insideB < 0)
            return false;
        if (insideA < 0)
        {
            const Ratio t{-insideA, insideB - insideA};
            if (span.from < t)
                span.from = t;
        }
        else if (insideB < 0)
        {
            const Ratio t{insideA, insideA - insideB};
            if (t < span.to)
                span.to = t;
        }
    }
    return !(span.to < span.from);
}

bool PassesThrough(const Point* polygon, int32_t count, Point a, Point b)
{
    Span span;
    for (int32_t i = 0; i < count; ++i)
    {
        const Point u = polygon[i];
        const Point v = polygon[i + 1 < count ? i + 1 : 0];
        const int64_t insideA = -Side(u, v, a);
        const int64_t insideB = -Side(u, v, b);
        if (insideA <= 0 && insideB <= 0)
            return false;
        if (insideA < 0)
        {
            const Ratio t{-insideA, insideB - insideA};
            if (span.from < t)
                span.from = t;
        }
        else if (insideB < 0)
        {
            const Ratio t{insideA, insideA - insideB};
            if (t < span.to)
                span.to = t;
        }
    }
    return span.from < span.to;
}

bool PolygonsOverlap(const Point* a, int32_t countA, const Point* b, int32_t countB)
{
    for (int32_t pass = 0; pass < 2; ++pass)
    {
        for (int32_t i = 0; i < countA; ++i)
        {
            const Point u = a[i];
            const Point v = a[i + 1 < countA ? i + 1 : 0];
            if (std::all_of(b, b + countB, [&](Point p) { return Side(u, v, p) >= 0; }))
                return false;
        }
        std::swap(a, b);
        std::swap(countA, countB);
    }
    return true;
}

std::vector<Point> Hull(std::vector<Point> points)
{
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());
    if (points.size() < 3)
        return points;
    std::vector<Point> hull;
    HalfHull(points, true, hull);
    HalfHull(points, false, hull);
    return hull;
}

std::vector<Point> Expand(const std::vector<Point>& points, const std::vector<Point>& outline)
{
    std::vector<Point> all;
    all.reserve(points.size() * outline.size());
    for (const Point p : points)
    {
        for (const Point o : outline)
            all.push_back(p - o);
    }
    return Hull(std::move(all));
}
} // namespace pathengine
