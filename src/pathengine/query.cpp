#include "pathengine/query.h"

#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace pathengine
{
namespace
{
struct Real
{
    double x;
    double y;
};

struct Stretch
{
    double from;
    double to;
};

struct Line
{
    Real a;
    Real b;
};

// A piece of a zone's border in a cell that may hold the nearest free place.
struct Candidate
{
    double distance; // squared
    int32_t cell;
    int32_t zone;
    Line line;
    Stretch stretch;

    friend bool operator<(const Candidate& a, const Candidate& b) { return a.distance > b.distance; }
};

Real ToReal(Point p)
{
    return {static_cast<double>(p.x), static_cast<double>(p.y)};
}

Real At(const Line& line, double t)
{
    return {line.a.x + (line.b.x - line.a.x) * t, line.a.y + (line.b.y - line.a.y) * t};
}

// Above 0 for what is right of a to b, or on the clockwise polygon's side of its edge.
double InsideOf(Point a, Point b, Real p)
{
    return static_cast<double>(b.y - a.y) * (p.x - a.x) - static_cast<double>(b.x - a.x) * (p.y - a.y);
}

double Nearest(const Line& line, Real p, const Stretch& stretch)
{
    const double dx = line.b.x - line.a.x;
    const double dy = line.b.y - line.a.y;
    const double length = dx * dx + dy * dy;
    const double t = length > 0.0 ? ((p.x - line.a.x) * dx + (p.y - line.a.y) * dy) / length : stretch.from;
    return std::min(std::max(t, stretch.from), stretch.to);
}

double DistanceSquared(Real a, Real b)
{
    return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
}

// Cuts the stretch to what's inside the polygon, its border included; false when nothing is left.
bool CutToPolygon(const Point* polygon, int32_t count, const Line& line, Stretch& stretch)
{
    for (int32_t i = 0; i < count; ++i)
    {
        const Point u = polygon[i];
        const Point v = polygon[(i + 1) % count];
        const double insideA = InsideOf(u, v, line.a);
        const double change = InsideOf(u, v, line.b) - insideA;
        if (change == 0.0)
        {
            if (insideA < 0.0)
                return false;
        }
        else if (change > 0.0)
        {
            stretch.from = std::max(stretch.from, -insideA / change);
        }
        else
        {
            stretch.to = std::min(stretch.to, -insideA / change);
        }
    }
    return stretch.from <= stretch.to;
}

// The stretch of the whole line in the zone's open inside.
std::optional<Stretch> InZone(const ZoneView& zone, const Line& line)
{
    constexpr double kParallel = 1e-9;
    constexpr double kOnBorder = 1e-6;
    Stretch stretch{-1e18, 1e18};
    for (int32_t i = 0; i < zone.pointCount + zone.planeCount; ++i)
    {
        const bool plane = i >= zone.pointCount;
        const Point u = plane ? zone.planes[i - zone.pointCount].a : zone.points[i];
        const Point v = plane ? zone.planes[i - zone.pointCount].b : zone.points[(i + 1) % zone.pointCount];
        const double insideA = InsideOf(u, v, line.a);
        const double change = InsideOf(u, v, line.b) - insideA;
        if (std::abs(change) < kParallel)
        {
            if (plane ? insideA < 0.0 : insideA <= kOnBorder)
                return std::nullopt;
        }
        else if (change > 0.0)
        {
            stretch.from = std::max(stretch.from, -insideA / change);
        }
        else
        {
            stretch.to = std::min(stretch.to, -insideA / change);
        }
    }
    if (stretch.from >= stretch.to)
        return std::nullopt;
    return stretch;
}
} // namespace

void Query::AddObstacle(std::shared_ptr<const Obstacle> obstacle)
{
    if (!obstacle || obstacle->cells.empty())
        return;
    inTheWay.push_back(obstacle.get());
    obstacles.push_back(std::move(obstacle));
}

bool Query::Blocked(const Place& place) const
{
    if (shape->Blocked(place))
        return true;
    return std::any_of(inTheWay.begin(), inTheWay.end(), [&](const Obstacle* obstacle) {
        return obstacle->View().Contains(place.point) && obstacle->InCell(place.cell);
    });
}

int32_t Query::Free(int32_t cell, Point a, Point b) const
{
    return shape->Free(cell, a, b, &inTheWay);
}

bool Query::FreeTo(const Place& from, const Place& to) const
{
    const int32_t end = Free(from.cell, from.point, to.point);
    return end != kBlocked && shape->mesh->cells.Touches(end, to.point, to.cell);
}

Place Query::ClosestFree(const Place& place, int32_t distance) const
{
    const MeshData& mesh = *shape->mesh;
    if (place.cell < 0 || place.cell >= mesh.cells.Count() || distance < 0)
        return {place.point, -1};
    if (!Blocked(place))
        return place;

    const Point reach{distance, distance};
    const Box box{place.point - reach, place.point + reach};
    const std::vector<Point> square{box.min, {box.min.x, box.max.y}, box.max, {box.max.x, box.min.y}};
    const Real centre = ToReal(place.point);

    // The zones of each cell the square reaches, and every piece of their borders there.
    std::vector<std::vector<ZoneView>> zones(static_cast<size_t>(mesh.cells.Count()));
    std::vector<Candidate> candidates;
    for (const int32_t cell : mesh.cells.Flood(square, place.cell))
    {
        std::vector<ZoneView>& here = zones[cell];
        for (int32_t i = 0; i < shape->ZoneCount(cell); ++i)
        {
            const ZoneView zone = shape->Zone(cell, i);
            if (zone.box.Overlaps(box))
                here.push_back(zone);
        }
        for (const Obstacle* const obstacle : inTheWay)
        {
            if (obstacle->box.Overlaps(box) && obstacle->InCell(cell))
                here.push_back(obstacle->View());
        }
        const auto offer = [&](int32_t zone, const Line& line) {
            Stretch stretch{0.0, 1.0};
            if (CutToPolygon(mesh.cells.Points(cell), mesh.cells.EdgeCount(cell), line, stretch)
                && CutToPolygon(square.data(), 4, line, stretch))
            {
                const double nearest = DistanceSquared(At(line, Nearest(line, centre, stretch)), centre);
                candidates.push_back({nearest, cell, zone, line, stretch});
            }
        };
        for (size_t i = 0; i < here.size(); ++i)
        {
            const ZoneView& zone = here[i];
            const auto index = static_cast<int32_t>(i);
            for (int32_t k = 0; k < zone.pointCount; ++k)
                offer(index, {ToReal(zone.points[k]), ToReal(zone.points[(k + 1) % zone.pointCount])});
            for (int32_t k = 0; k < zone.planeCount; ++k)
            {
                const Line line{ToReal(zone.planes[k].a), ToReal(zone.planes[k].b)};
                Stretch stretch{-1e9, 1e9};
                if (CutToPolygon(zone.points, zone.pointCount, line, stretch))
                    offer(index, {At(line, stretch.from), At(line, stretch.to)});
            }
        }
    }
    std::make_heap(candidates.begin(), candidates.end());

    Place best{place.point, -1};
    int64_t bestDistance = std::numeric_limits<int64_t>::max();
    const auto offerAround = [&](int32_t cell, Real q) {
        const auto x0 = static_cast<int32_t>(std::floor(q.x));
        const auto y0 = static_cast<int32_t>(std::floor(q.y));
        for (int32_t x = x0 - 1; x <= x0 + 2; ++x)
        {
            for (int32_t y = y0 - 1; y <= y0 + 2; ++y)
            {
                const Point p{x, y};
                const int64_t d = Dot(p - place.point, p - place.point);
                if (d >= bestDistance || !box.Contains(p) || !mesh.cells.Contains(cell, p) || Blocked({p, cell}))
                    continue;
                best = {p, cell};
                bestDistance = d;
            }
        }
    };
    std::vector<Stretch> cuts;
    while (!candidates.empty() && candidates.front().distance < static_cast<double>(bestDistance))
    {
        std::pop_heap(candidates.begin(), candidates.end());
        const Candidate candidate = candidates.back();
        candidates.pop_back();
        const std::vector<ZoneView>& here = zones[candidate.cell];
        cuts.clear();
        for (size_t i = 0; i < here.size(); ++i)
        {
            if (static_cast<int32_t>(i) == candidate.zone)
                continue;
            if (const std::optional<Stretch> cut = InZone(here[i], candidate.line))
                cuts.push_back(*cut);
        }
        std::sort(cuts.begin(), cuts.end(), [](const Stretch& a, const Stretch& b) { return a.from < b.from; });

        // What the other zones leave of the piece, from its start on.
        double from = candidate.stretch.from;
        const auto leave = [&](double to) {
            const Stretch left{from, std::min(to, candidate.stretch.to)};
            if (left.from > left.to)
                return;
            const Real q = At(candidate.line, Nearest(candidate.line, centre, left));
            if (DistanceSquared(q, centre) < static_cast<double>(bestDistance))
                offerAround(candidate.cell, q);
        };
        for (const Stretch& cut : cuts)
        {
            if (cut.from >= from)
                leave(cut.from);
            from = std::max(from, cut.to);
            if (from > candidate.stretch.to)
                break;
        }
        leave(candidate.stretch.to);
    }
    return best;
}
} // namespace pathengine
