#include "pathengine/shape_data.h"

#include <map>
#include <optional>
#include <string_view>
#include <utility>

#include "pathengine/document.h"

namespace pathengine
{
namespace
{
constexpr int32_t kMostZoneSteps = 4096; // from one wall; the shipped meshes stay far below

// The directions at a point that a zone keeps free ones out of, clockwise from start to end; a half turn at most.
struct Cone
{
    Point start;
    Point end;
};

// Above 0 when b is clockwise from a, within a half turn.
int64_t Clockwise(Point a, Point b)
{
    return -Cross(a, b);
}

bool SameDirection(Point a, Point b)
{
    return Cross(a, b) == 0 && Dot(a, b) > 0;
}

bool InCone(const Cone& cone, Point d)
{
    if (Clockwise(cone.start, cone.end) == 0)
        return Clockwise(cone.start, d) > 0;
    return Clockwise(cone.start, d) > 0 && Clockwise(d, cone.end) > 0;
}

// The cone of a polygon at a point of its border, or nothing for a point elsewhere.
std::optional<Cone> ConeAt(const ZoneView& zone, Point p)
{
    const auto edge = [&](int32_t i) {
        return zone.points[(i + 1) % zone.pointCount] - zone.points[i % zone.pointCount];
    };
    int32_t hits[2]{-1, -1};
    int32_t count = 0;
    for (int32_t i = 0; i < zone.pointCount; ++i)
    {
        const int64_t side = Side(zone.points[i], zone.points[(i + 1) % zone.pointCount], p);
        if (side > 0)
            return std::nullopt;
        if (side == 0 && count < 2)
            hits[count++] = i;
    }
    if (!count)
        return std::nullopt;
    if (count == 1)
        return Cone{edge(hits[0]), Point{} - edge(hits[0])};
    if (hits[0] + 1 != hits[1])
        std::swap(hits[0], hits[1]);
    return Cone{edge(hits[1]), Point{} - edge(hits[0])};
}

// Adds a corner for every run of cones that together stay under a half turn.
void AddCorners(const std::vector<Cone>& cones, const Place& place, std::vector<Corner>& corners)
{
    for (const Cone& first : cones)
    {
        const Point start = first.start;
        if (std::any_of(cones.begin(), cones.end(), [&](const Cone& c) { return InCone(c, start); }))
            continue;
        Point end = first.end;
        bool open = true;
        bool grew = true;
        while (open && grew)
        {
            grew = false;
            for (const Cone& c : cones)
            {
                if ((InCone(c, end) || SameDirection(c.start, end)) && !SameDirection(c.end, end))
                {
                    if (Clockwise(start, c.end) <= 0)
                    {
                        open = false;
                        break;
                    }
                    end = c.end;
                    grew = true;
                    break;
                }
                if (SameDirection(c.start, start) && Clockwise(end, c.end) > 0 && Clockwise(start, c.end) >= 0)
                {
                    end = c.end;
                    grew = true;
                    break;
                }
            }
        }
        const Corner corner{place, Point{} - end, start};
        if (open && Clockwise(start, end) > 0 && std::find(corners.begin(), corners.end(), corner) == corners.end())
            corners.push_back(corner);
    }
}
} // namespace

bool ZoneView::Contains(Point p) const
{
    if (p.x <= box.min.x || p.x >= box.max.x || p.y <= box.min.y || p.y >= box.max.y)
        return false;
    for (int32_t i = 0; i < pointCount; ++i)
    {
        if (Side(points[i], points[i + 1 < pointCount ? i + 1 : 0], p) >= 0)
            return false;
    }
    for (int32_t i = 0; i < planeCount; ++i)
    {
        if (Side(planes[i].a, planes[i].b, p) > 0)
            return false;
    }
    return true;
}

bool ZoneView::Crosses(Point a, Point b, Span& span) const
{
    span = {};
    const Box line = BoxOf(a, b);
    if (line.max.x <= box.min.x || line.min.x >= box.max.x || line.max.y <= box.min.y || line.min.y >= box.max.y)
        return false;
    const auto cut = [&](int64_t insideA, int64_t insideB) {
        if (insideA < insideB && insideA < 0)
        {
            const Ratio t{-insideA, insideB - insideA};
            if (span.from < t)
                span.from = t;
        }
        else if (insideB < insideA && insideB < 0)
        {
            const Ratio t{insideA, insideA - insideB};
            if (t < span.to)
                span.to = t;
        }
    };
    for (int32_t i = 0; i < pointCount; ++i)
    {
        const Point u = points[i];
        const Point v = points[i + 1 < pointCount ? i + 1 : 0];
        const int64_t insideA = -Side(u, v, a);
        const int64_t insideB = -Side(u, v, b);
        if (insideA <= 0 && insideB <= 0)
            return false;
        cut(insideA, insideB);
    }
    for (int32_t i = 0; i < planeCount; ++i)
    {
        const int64_t insideA = -Side(planes[i].a, planes[i].b, a);
        const int64_t insideB = -Side(planes[i].a, planes[i].b, b);
        if (insideA >= 0 && insideB >= 0)
            continue;
        if (insideA <= 0 && insideB <= 0)
            return false;
        cut(insideA, insideB);
    }
    return span.from < span.to;
}

ZoneView Obstacle::View() const
{
    return {points.data(), static_cast<int32_t>(points.size()), nullptr, 0, box};
}

bool Obstacle::InCell(int32_t cell) const
{
    return std::binary_search(cells.begin(), cells.end(), cell);
}

std::shared_ptr<const Obstacle> MakeObstacle(const MeshData& mesh, const Outline& outline, const Place& place,
                                             const std::vector<Point>& points)
{
    auto obstacle = std::make_shared<Obstacle>();
    std::vector<Point> placed;
    for (const Point p : points)
        placed.push_back(place.point + p);
    obstacle->outline = outline.id;
    obstacle->points = Expand(placed, outline.points);
    obstacle->box = BoxOf(obstacle->points.data(), static_cast<int32_t>(obstacle->points.size()));
    obstacle->cells = mesh.cells.Flood(obstacle->points, place.cell);
    return obstacle;
}

bool Leaves(const Corner& corner, Point d, int32_t side)
{
    const int64_t before = Cross(corner.before, d);
    const int64_t after = Cross(corner.after, d);
    return side ? before < 0 && after >= 0 : before >= 0 && after < 0;
}

bool Arrives(const Corner& corner, Point d, int32_t side)
{
    const int64_t before = Cross(corner.before, d);
    const int64_t after = Cross(corner.after, d);
    return side ? before <= 0 && after > 0 : before > 0 && after <= 0;
}

// Collects the zones cell by cell, then keeps each one once.
struct ShapeData::Builder
{
    struct Zone
    {
        int32_t polygon;
        std::vector<HalfPlane> planes;
    };

    ShapeData& shape;
    std::map<std::vector<Point>, int32_t> known;
    std::vector<std::vector<Zone>> zones;

    int32_t AddPolygon(const std::vector<Point>& points)
    {
        const auto [at, added] = known.try_emplace(points, static_cast<int32_t>(shape.polygons.size()));
        if (added)
            shape.polygons.push_back({points, BoxOf(points.data(), static_cast<int32_t>(points.size()))});
        return at->second;
    }

    // Spreads from the wall a to b of the cell (or the point, when they're the same) through every edge its zone
    // passes, narrowed each time to what the wall can see through that edge.
    void Spread(int32_t start, Point a, Point b)
    {
        struct Step
        {
            int32_t cell;
            int32_t cameFrom;
            std::vector<HalfPlane> planes;
        };
        const Tiles& cells = shape.mesh->cells;
        const std::vector<Point> wall = a == b ? std::vector<Point>{a} : std::vector<Point>{a, b};
        const int32_t polygon = AddPolygon(Expand(wall, shape.outline.points));
        std::vector<Step> steps{{start, -1, {}}};
        for (int32_t taken = 0; !steps.empty() && taken < kMostZoneSteps; ++taken)
        {
            const Step step = std::move(steps.back());
            steps.pop_back();
            zones[step.cell].push_back({polygon, step.planes});
            const std::vector<Point>& points = shape.polygons[polygon].points;
            const ZoneView view{points.data(), static_cast<int32_t>(points.size()), step.planes.data(),
                                static_cast<int32_t>(step.planes.size()), shape.polygons[polygon].box};
            for (int32_t edge = 0; edge < cells.EdgeCount(step.cell); ++edge)
            {
                const int32_t other = cells.Neighbour(step.cell, edge);
                Span span;
                if (other < 0 || edge == step.cameFrom)
                    continue;
                const Point u = cells.EdgePoint(step.cell, edge);
                const Point v = cells.EdgePoint(step.cell, edge + 1);
                if (!view.Crosses(u, v, span))
                    continue;
                Step next{other, cells.NeighbourEdge(step.cell, edge), step.planes};
                AddPlane(next.planes, a, b, u, true);
                AddPlane(next.planes, a, b, v, false);
                steps.push_back(std::move(next));
            }
        }
    }

    // The line past an edge's end from the end of the wall that opens it furthest.
    static void AddPlane(std::vector<HalfPlane>& planes, Point a, Point b, Point past, bool atStart)
    {
        std::optional<Point> best;
        for (const Point from : {a, b})
        {
            if (from == past)
                continue;
            const int64_t turn = best ? Cross(past - *best, past - from) : 1;
            if (!best || (atStart ? turn > 0 : turn < 0))
                best = from;
        }
        if (best)
            planes.push_back(atStart ? HalfPlane{*best, past} : HalfPlane{past, *best});
    }

    void Finish()
    {
        shape.cellZones.assign(zones.size(), {});
        for (size_t cell = 0; cell < zones.size(); ++cell)
        {
            std::vector<Zone>& all = zones[cell];
            std::sort(all.begin(), all.end(), [](const Zone& x, const Zone& y) {
                return x.polygon != y.polygon ? x.polygon < y.polygon : x.planes < y.planes;
            });
            // A whole polygon sorts first and covers its cut ones.
            const Zone* last = nullptr;
            for (const Zone& zone : all)
            {
                if (last && last->polygon == zone.polygon && (last->planes.empty() || last->planes == zone.planes))
                    continue;
                last = &zone;
                shape.cellZones[cell].push_back({zone.polygon, static_cast<int32_t>(shape.planes.size()),
                                                 static_cast<int32_t>(zone.planes.size())});
                shape.planes.insert(shape.planes.end(), zone.planes.begin(), zone.planes.end());
            }
        }
    }
};

ShapeData::ShapeData(std::shared_ptr<const MeshData> meshData, const Outline& shapeOutline)
    : mesh(std::move(meshData))
    , outline(shapeOutline)
{
}

void ShapeData::BuildZones()
{
    const Tiles& cells = mesh->cells;
    polygons.clear();
    planes.clear();
    Builder builder{*this, {}, std::vector<std::vector<Builder::Zone>>(static_cast<size_t>(cells.Count()))};
    for (int32_t cell = 0; cell < cells.Count(); ++cell)
    {
        for (int32_t edge = 0; edge < cells.EdgeCount(cell); ++edge)
        {
            if (cells.Neighbour(cell, edge) >= 0)
                continue;
            const Point a = cells.EdgePoint(cell, edge);
            const Point b = cells.EdgePoint(cell, edge + 1);
            builder.Spread(cell, a, b);
            builder.Spread(cell, a, a);
            builder.Spread(cell, b, b);
        }
    }
    for (const BaseObstacle& base : mesh->obstacles)
    {
        const std::shared_ptr<const Obstacle> obstacle = MakeObstacle(*mesh, outline, base.place, base.points);
        const int32_t polygon = builder.AddPolygon(obstacle->points);
        for (const int32_t cell : obstacle->cells)
            builder.zones[cell].push_back({polygon, {}});
    }
    builder.Finish();
}

ZoneView ShapeData::Zone(int32_t cell, int32_t index) const
{
    const StoredZone& zone = cellZones[cell][index];
    const Polygon& polygon = polygons[zone.polygon];
    return {polygon.points.data(), static_cast<int32_t>(polygon.points.size()), planes.data() + zone.firstPlane,
            zone.planeCount, polygon.box};
}

bool ShapeData::Blocked(const Place& place) const
{
    for (int32_t i = 0; i < ZoneCount(place.cell); ++i)
    {
        if (Zone(place.cell, i).Contains(place.point))
            return true;
    }
    return false;
}

int32_t ShapeData::Free(int32_t cell, Point a, Point b, const std::vector<const Obstacle*>* obstacles, bool walls) const
{
    struct Hit
    {
        const Obstacle* obstacle;
        Span span;
    };
    std::vector<Hit> hits;
    if (obstacles)
    {
        for (const Obstacle* const obstacle : *obstacles)
        {
            // As in 0x82C88090, one it starts in lets it out: a walking agent is itself among its context's obstacles.
            const ZoneView zone = obstacle->View();
            Span span;
            if (!zone.Contains(a) && zone.Crosses(a, b, span))
                hits.push_back({obstacle, span});
        }
    }
    if (!walls && hits.empty())
        return cell;
    const auto shares = [](const Span& x, const Span& y) {
        return (x.from < y.from ? y.from : x.from) < (x.to < y.to ? x.to : y.to);
    };
    return mesh->cells.Walk(cell, a, b, [&](int32_t at, const Span& stretch) {
        for (const Hit& hit : hits)
        {
            if (hit.obstacle->InCell(at) && shares(hit.span, stretch))
                return false;
        }
        for (int32_t i = 0; walls && i < ZoneCount(at); ++i)
        {
            Span span;
            if (Zone(at, i).Crosses(a, b, span) && shares(span, stretch))
                return false;
        }
        return true;
    });
}

bool ShapeData::LoadGraph(const uint8_t* data, int32_t size)
{
    DocumentReader reader(data, size, false);
    if (!reader.Open() || reader.Name() != "pathfindPreprocess")
        return false;
    std::vector<Point> shape;
    std::vector<Corner> found;
    std::vector<int32_t> starts{0};
    std::vector<GraphEdge> all;
    while (reader.Open())
    {
        if (reader.Name() == "shape")
        {
            while (reader.Open())
            {
                shape.push_back({reader.Integer("x"), reader.Integer("y")});
                reader.Skip();
            }
            continue;
        }
        if (reader.Name() != "preprocess")
        {
            reader.Skip();
            continue;
        }
        while (reader.Open())
        {
            if (reader.Name() == "elementCorners")
            {
                while (reader.Open())
                {
                    found.push_back({{{reader.Integer("x"), reader.Integer("y")}, reader.Integer("face")},
                                     {reader.Integer("axisBeforeX"), reader.Integer("axisBeforeY")},
                                     {reader.Integer("axisAfterX"), reader.Integer("axisAfterY")}});
                    reader.Skip();
                }
            }
            else if (reader.Name() == "visibilityGraph")
            {
                while (reader.Open())
                {
                    while (reader.Open())
                    {
                        all.push_back({reader.Integer("state"), reader.Integer("cost")});
                        reader.Skip();
                    }
                    starts.push_back(static_cast<int32_t>(all.size()));
                }
            }
            else
            {
                reader.Skip(); // the lookup by cell, which a search here doesn't need
            }
        }
    }
    if (!reader.Good() || shape != outline.points)
        return false;
    const std::vector<Corner> surface = mesh->SurfaceCorners(mesh->baseCosts);
    found.insert(found.end(), surface.begin(), surface.end());
    const auto states = static_cast<int32_t>(found.size()) * 2;
    if (static_cast<int32_t>(starts.size()) != states + 1)
        return false;
    if (std::any_of(all.begin(), all.end(), [states](const GraphEdge& e) { return e.state < 0 || e.state >= states; })
        || std::any_of(found.begin(), found.end(),
                       [this](const Corner& c) { return c.place.cell < 0 || c.place.cell >= mesh->cells.Count(); }))
        return false;
    corners = std::move(found);
    edgeStart = std::move(starts);
    edges = std::move(all);
    return true;
}

std::vector<Corner> ShapeData::WallCorners() const
{
    std::vector<Corner> found;
    for (int32_t cell = 0; cell < mesh->cells.Count(); ++cell)
    {
        std::vector<Point> points;
        for (int32_t i = 0; i < ZoneCount(cell); ++i)
        {
            const ZoneView zone = Zone(cell, i);
            for (int32_t k = 0; k < zone.pointCount; ++k)
            {
                if (mesh->cells.Contains(cell, zone.points[k]))
                    points.push_back(zone.points[k]);
            }
        }
        std::sort(points.begin(), points.end());
        points.erase(std::unique(points.begin(), points.end()), points.end());
        for (const Point p : points)
        {
            const Place place{p, cell};
            if (Blocked(place))
                continue;
            std::vector<Cone> cones;
            for (int32_t i = 0; i < ZoneCount(cell); ++i)
            {
                const ZoneView zone = Zone(cell, i);
                const std::optional<Cone> cone = ConeAt(zone, p);
                const bool seen = std::all_of(zone.planes, zone.planes + zone.planeCount,
                                              [p](const HalfPlane& plane) { return Side(plane.a, plane.b, p) <= 0; });
                if (cone && seen)
                    cones.push_back(*cone);
            }
            AddCorners(cones, place, found);
        }
    }
    return found;
}

void ShapeData::BuildGraph()
{
    corners = WallCorners();
    const std::vector<Corner> surface = mesh->SurfaceCorners(mesh->baseCosts);
    corners.insert(corners.end(), surface.begin(), surface.end());
    edges.clear();
    edgeStart.assign(1, 0);
    for (const Corner& from : corners)
    {
        for (int32_t side = 0; side < 2; ++side)
        {
            for (size_t i = 0; i < corners.size(); ++i)
            {
                const Corner& to = corners[i];
                const Point d = to.place.point - from.place.point;
                if (d == Point{} || !Leaves(from, d, side))
                    continue;
                const int32_t turn = Arrives(to, d, 0) ? 0 : Arrives(to, d, 1) ? 1 : -1;
                if (turn < 0)
                    continue;
                const int32_t end = Free(from.place.cell, from.place.point, to.place.point, nullptr);
                if (end == kBlocked || !mesh->cells.Touches(end, to.place.point, to.place.cell))
                    continue;
                const float extra = mesh->SurfaceCost(from.place.cell, from.place.point, to.place.point, mesh->baseCosts);
                if (extra != kImpassable)
                    edges.push_back({static_cast<int32_t>(i) * 2 + turn, Length(d) + static_cast<int32_t>(extra)});
            }
            edgeStart.push_back(static_cast<int32_t>(edges.size()));
        }
    }
}

std::shared_ptr<Overlay> MakeOverlay(const std::shared_ptr<const ShapeData>& shape, const std::vector<float>& contextCosts)
{
    const MeshData& mesh = *shape->mesh;
    auto overlay = std::make_shared<Overlay>();
    overlay->shape = shape;
    overlay->costs = mesh.Costs(contextCosts);
    overlay->changed = mesh.CostsDiffer(mesh.baseCosts, overlay->costs);
    if (!overlay->changed)
        return overlay;
    // Without the surfaces the context only closes, what's left differs when it adds costs too.
    std::vector<float> added = contextCosts;
    std::replace(added.begin(), added.end(), kImpassable, 0.0f);
    overlay->addsCost = mesh.CostsDiffer(mesh.baseCosts, mesh.Costs(added));
    for (const Corner& corner : mesh.SurfaceCorners(overlay->costs))
    {
        if (std::find(shape->corners.begin(), shape->corners.end(), corner) == shape->corners.end())
            overlay->corners.push_back(corner);
    }
    overlay->edgeStates.assign(shape->edges.size(), uint8_t{0});
    return overlay;
}
} // namespace pathengine
