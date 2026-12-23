#include "pathengine/mesh_data.h"

#include <cmath>
#include <limits>
#include <utility>

#include "pathengine/document.h"

namespace pathengine
{
namespace
{
constexpr int32_t kGridSquares = 64;

float CostOf(const std::vector<float>& costs, int32_t type)
{
    return type >= 0 && static_cast<size_t>(type) < costs.size() ? costs[static_cast<size_t>(type)] : 0.0f;
}

float AddCost(float a, float b)
{
    return a == kImpassable || b == kImpassable ? kImpassable : a + b;
}

void AddCostAt(std::vector<float>& costs, int32_t type, float cost)
{
    if (type < 0)
        return;
    if (static_cast<size_t>(type) >= costs.size())
        costs.resize(static_cast<size_t>(type) + 1, 0.0f);
    float& total = costs[static_cast<size_t>(type)];
    total = AddCost(total, cost);
}

bool Dearer(float a, float b)
{
    if (b == kImpassable)
        return false;
    return a == kImpassable || a > b;
}

// Whether the place at t along a to b lies on the closed edge u to v.
bool OnEdge(Point u, Point v, Point a, Point b, Ratio t)
{
    const int64_t sideA = Side(u, v, a);
    if (CompareProducts(sideA, t.d, sideA - Side(u, v, b), t.n) != 0)
        return false;
    const Point edge = v - u;
    const int64_t alongA = Dot(edge, a - u);
    const int64_t change = alongA - Dot(edge, b - u);
    return CompareProducts(alongA, t.d, change, t.n) >= 0
        && CompareProducts(alongA - Dot(edge, edge), t.d, change, t.n) <= 0;
}

// Where a direction comes going clockwise from (0, 1).
int32_t DirectionClass(Point d)
{
    if (d.x == 0)
        return d.y == 0 ? 0 : d.y > 0 ? 1 : 3;
    return d.x > 0 ? 2 : 4;
}

int32_t CompareDirections(Point a, Point b)
{
    const int32_t classA = DirectionClass(a);
    const int32_t classB = DirectionClass(b);
    if (classA != classB)
        return classA < classB ? -1 : 1;
    const int64_t cross = Cross(a, b);
    return cross > 0 ? 1 : cross < 0 ? -1 : 0;
}

bool CornerBefore(const Corner& a, const Corner& b)
{
    if (a.place.cell != b.place.cell)
        return a.place.cell < b.place.cell;
    if (a.place.point != b.place.point)
        return a.place.point < b.place.point;
    const int32_t before = CompareDirections(a.before, b.before);
    return before ? before < 0 : CompareDirections(a.after, b.after) < 0;
}

int32_t NextEdge(int32_t edge)
{
    return edge % 3 == 2 ? edge - 2 : edge + 1;
}

int32_t PreviousEdge(int32_t edge)
{
    return edge % 3 == 0 ? edge + 2 : edge - 1;
}
} // namespace

void Tiles::Build(const std::vector<int32_t>& vertices, const std::vector<int32_t>& connections,
                  const std::vector<Point>& all)
{
    points.clear();
    for (const int32_t vertex : vertices)
        points.push_back(all[vertex]);
    neighbours.assign(vertices.size(), -1);
    neighbourEdges.assign(vertices.size(), -1);
    const auto vertexAt = [&](int32_t tile, int32_t edge)
    { return vertices[first[tile] + (edge < EdgeCount(tile) ? edge : 0)]; };
    for (int32_t tile = 0; tile < Count(); ++tile)
    {
        for (int32_t edge = 0; edge < EdgeCount(tile); ++edge)
        {
            const int32_t other = connections[first[tile] + edge];
            if (other < 0 || other >= Count())
                continue;
            for (int32_t back = 0; back < EdgeCount(other); ++back)
            {
                if (vertexAt(other, back) != vertexAt(tile, edge + 1) || vertexAt(other, back + 1) != vertexAt(tile, edge))
                    continue;
                neighbours[first[tile] + edge] = other;
                neighbourEdges[first[tile] + edge] = back;
                neighbours[first[other] + back] = tile;
                neighbourEdges[first[other] + back] = edge;
            }
        }
    }
}

int32_t Tiles::Next(int32_t tile, Point a, Point b, Ratio at, Span& span) const
{
    std::vector<int32_t> seen{tile};
    for (size_t i = 0; i < seen.size(); ++i)
    {
        const int32_t current = seen[i];
        for (int32_t edge = 0; edge < EdgeCount(current); ++edge)
        {
            const int32_t other = Neighbour(current, edge);
            if (other < 0 || std::find(seen.begin(), seen.end(), other) != seen.end()
                || !OnEdge(EdgePoint(current, edge), EdgePoint(current, edge + 1), a, b, at))
                continue;
            if (Clip(Points(other), EdgeCount(other), a, b, span) && at < span.to)
                return other;
            seen.push_back(other);
        }
    }
    return kBlocked;
}

bool Tiles::Touches(int32_t tile, Point p, int32_t target) const
{
    std::vector<int32_t> seen{tile};
    for (size_t i = 0; i < seen.size(); ++i)
    {
        const int32_t current = seen[i];
        if (current == target)
            return true;
        for (int32_t edge = 0; edge < EdgeCount(current); ++edge)
        {
            const int32_t other = Neighbour(current, edge);
            if (other < 0)
                continue;
            const Point u = EdgePoint(current, edge);
            const Point v = EdgePoint(current, edge + 1);
            if (BoxOf(u, v).Contains(p) && Side(u, v, p) == 0 && std::find(seen.begin(), seen.end(), other) == seen.end())
                seen.push_back(other);
        }
    }
    return false;
}

std::vector<int32_t> Tiles::Flood(const std::vector<Point>& polygon, int32_t tile) const
{
    std::vector<int32_t> found;
    if (tile < 0 || tile >= Count())
        return found;
    std::vector<uint8_t> seen(static_cast<size_t>(Count()), uint8_t{0});
    seen[tile] = 1;
    found.push_back(tile);
    for (size_t i = 0; i < found.size(); ++i)
    {
        const int32_t current = found[i];
        for (int32_t edge = 0; edge < EdgeCount(current); ++edge)
        {
            const int32_t other = Neighbour(current, edge);
            if (other < 0 || seen[other]
                || !PassesThrough(polygon.data(), static_cast<int32_t>(polygon.size()), EdgePoint(current, edge),
                                  EdgePoint(current, edge + 1)))
                continue;
            seen[other] = 1;
            found.push_back(other);
        }
    }
    std::sort(found.begin(), found.end());
    return found;
}

bool MeshData::Load(const uint8_t* data, int32_t size, bool xml)
{
    DocumentReader reader(data, size, xml);
    if (!reader.Open() || reader.Name() != "mesh")
        return false;
    std::vector<Point> points;
    std::vector<int32_t> faceConnections;
    std::vector<int32_t> cellVertices;
    std::vector<int32_t> cellConnections;
    while (reader.Open())
    {
        if (reader.Name() == "mesh3D")
        {
            while (reader.Open())
            {
                const bool vertices = reader.Name() == "verts";
                if (!vertices && reader.Name() != "tris")
                {
                    reader.Skip();
                    continue;
                }
                while (reader.Open())
                {
                    if (vertices)
                    {
                        points.push_back({reader.Integer("x"), reader.Integer("y")});
                        heights.push_back(reader.Float("z"));
                    }
                    else
                    {
                        for (const char* const name : {"edge0StartVert", "edge1StartVert", "edge2StartVert"})
                            faceVertices.push_back(reader.Integer(name));
                        for (const char* const name : {"edge0Connection", "edge1Connection", "edge2Connection"})
                            faceConnections.push_back(reader.Integer(name, -1));
                        surfaces.push_back(reader.Integer("surfaceType"));
                        faces.first.push_back(static_cast<int32_t>(faceVertices.size()));
                    }
                    reader.Skip();
                }
            }
        }
        else if (reader.Name() == "mappingTo2D")
        {
            while (reader.Open())
            {
                while (reader.Open())
                {
                    cellVertices.push_back(reader.Integer("startVert"));
                    cellConnections.push_back(reader.Integer("connection", -1));
                    reader.Skip();
                }
                cells.first.push_back(static_cast<int32_t>(cellVertices.size()));
            }
        }
        else if (reader.Name() == "baseObstacles")
        {
            while (reader.Open())
            {
                // The position is "cell:x,y"; the vertices are x,y pairs from it.
                BaseObstacle obstacle;
                const std::string_view position = reader.Text("position");
                const size_t colon = position.find(':');
                const std::vector<int32_t> cell = IntegerList(position.substr(0, colon));
                const std::vector<int32_t> at =
                    colon == std::string_view::npos ? std::vector<int32_t>() : IntegerList(position.substr(colon + 1));
                const std::vector<int32_t> offsets = IntegerList(reader.Text("vertices"));
                for (size_t i = 0; i + 1 < offsets.size(); i += 2)
                    obstacle.points.push_back({offsets[i], offsets[i + 1]});
                if (!cell.empty() && at.size() == 2 && obstacle.points.size() >= 3)
                {
                    obstacle.place = {{at[0], at[1]}, cell[0]};
                    obstacles.push_back(std::move(obstacle));
                }
                reader.Skip();
            }
        }
        else if (reader.Name() == "baseSurfaceTypeCosts")
        {
            while (reader.Open())
            {
                while (reader.Open())
                {
                    AddCostAt(baseCosts, reader.Integer("surfaceType"), reader.Float("cost"));
                    reader.Skip();
                }
            }
        }
        else
        {
            reader.Skip();
        }
    }

    const auto vertexCount = static_cast<int32_t>(points.size());
    const auto known = [vertexCount](int32_t vertex) { return vertex >= 0 && vertex < vertexCount; };
    if (!reader.Good() || surfaces.empty() || !std::all_of(faceVertices.begin(), faceVertices.end(), known)
        || !std::all_of(cellVertices.begin(), cellVertices.end(), known))
        return false;
    if (cells.Count() == 0)
    {
        cells.first = faces.first;
        cellVertices = faceVertices;
        cellConnections = faceConnections;
    }
    faces.Build(faceVertices, faceConnections, points);
    cells.Build(cellVertices, cellConnections, points);
    for (const int32_t surface : surfaces)
    {
        if (surface >= 0 && static_cast<size_t>(surface) >= surfaceUsed.size())
            surfaceUsed.resize(static_cast<size_t>(surface) + 1, false);
        if (surface >= 0)
            surfaceUsed[static_cast<size_t>(surface)] = true;
    }
    std::erase_if(obstacles, [this](const BaseObstacle& o) { return o.place.cell < 0 || o.place.cell >= cells.Count(); });
    MatchCells(cellVertices, points);
    MakeGrid();
    return true;
}

// The cells don't follow the faces, so each one's faces are found from its corners. Several floors can share a
// vertex: the right one has all of the cell's vertices.
void MeshData::MatchCells(const std::vector<int32_t>& cellVertices, const std::vector<Point>& points)
{
    std::vector<std::vector<int32_t>> around(points.size());
    for (size_t i = 0; i < faceVertices.size(); ++i)
        around[faceVertices[i]].push_back(static_cast<int32_t>(i / 3));

    cellFaces.assign(static_cast<size_t>(cells.Count()), {});
    faceCells.assign(surfaces.size(), {});
    for (int32_t cell = 0; cell < cells.Count(); ++cell)
    {
        const std::vector<Point> polygon(cells.Points(cell), cells.Points(cell) + cells.EdgeCount(cell));
        const auto firstVertex = cellVertices.begin() + cells.first[cell];
        const auto lastVertex = cellVertices.begin() + cells.first[cell + 1];
        std::vector<int32_t>& matched = cellFaces[cell];
        for (auto vertex = firstVertex; vertex != lastVertex && matched.empty(); ++vertex)
        {
            for (const int32_t seed : around[*vertex])
            {
                if (!PolygonsOverlap(polygon.data(), static_cast<int32_t>(polygon.size()), faces.Points(seed), 3))
                    continue;
                std::vector<int32_t> found = faces.Flood(polygon, seed);
                const bool all = std::all_of(firstVertex, lastVertex, [&](int32_t wanted) {
                    return std::any_of(found.begin(), found.end(), [&](int32_t face) {
                        const int32_t* const v = &faceVertices[static_cast<size_t>(face) * 3];
                        return v[0] == wanted || v[1] == wanted || v[2] == wanted;
                    });
                });
                if (all)
                {
                    matched = std::move(found);
                    break;
                }
            }
        }
        for (const int32_t face : matched)
            faceCells[face].push_back(cell);
    }
}

void MeshData::MakeGrid()
{
    gridBox = BoxOf(faces.points.data(), static_cast<int32_t>(faces.points.size()));
    const Point size = gridBox.max - gridBox.min;
    gridStep = std::max(size.x, size.y) / kGridSquares + 1;
    gridWidth = size.x / gridStep + 1;
    gridHeight = size.y / gridStep + 1;
    grid.assign(static_cast<size_t>(gridWidth) * static_cast<size_t>(gridHeight), {});
    for (int32_t face = 0; face < faces.Count(); ++face)
    {
        const Box box = BoxOf(faces.Points(face), 3);
        for (int32_t y = (box.min.y - gridBox.min.y) / gridStep; y <= (box.max.y - gridBox.min.y) / gridStep; ++y)
        {
            for (int32_t x = (box.min.x - gridBox.min.x) / gridStep; x <= (box.max.x - gridBox.min.x) / gridStep; ++x)
                grid[static_cast<size_t>(y) * gridWidth + x].push_back(face);
        }
    }
}

// Calls visit for each face whose box touches this one; a face can come more than once.
template <class Visit>
void MeshData::VisitFaces(const Box& box, Visit&& visit) const
{
    if (!box.Touches(gridBox))
        return;
    const Point from = Point{std::max(box.min.x, gridBox.min.x), std::max(box.min.y, gridBox.min.y)} - gridBox.min;
    const Point to = Point{std::min(box.max.x, gridBox.max.x), std::min(box.max.y, gridBox.max.y)} - gridBox.min;
    for (int32_t y = from.y / gridStep; y <= to.y / gridStep; ++y)
    {
        for (int32_t x = from.x / gridStep; x <= to.x / gridStep; ++x)
        {
            for (const int32_t face : grid[static_cast<size_t>(y) * gridWidth + x])
            {
                if (BoxOf(faces.Points(face), 3).Touches(box))
                    visit(face);
            }
        }
    }
}

int32_t MeshData::FaceAt(const Place& place) const
{
    if (place.cell < 0 || place.cell >= cells.Count())
        return -1;
    for (const int32_t face : cellFaces[place.cell])
    {
        if (faces.Contains(face, place.point))
            return face;
    }
    return -1;
}

int32_t MeshData::CellOnFace(int32_t face, Point p) const
{
    for (const int32_t cell : faceCells[face])
    {
        if (cells.Contains(cell, p))
            return cell;
    }
    return -1;
}

int32_t MeshData::SurfaceAt(const Place& place) const
{
    const int32_t face = FaceAt(place);
    return face < 0 ? -1 : surfaces[face];
}

float MeshData::FaceHeight(int32_t face, Point p) const
{
    const int32_t* const v = &faceVertices[static_cast<size_t>(face) * 3];
    const Point* const points = faces.Points(face);
    const Point u = points[1] - points[0];
    const Point w = points[2] - points[0];
    const Point d = p - points[0];
    const auto area = static_cast<double>(Cross(u, w));
    const double z = heights[v[0]];
    if (area == 0.0)
        return heights[v[0]];
    const double alongU = static_cast<double>(Cross(d, w)) / area;
    const double alongW = static_cast<double>(Cross(u, d)) / area;
    return static_cast<float>(z + alongU * (heights[v[1]] - z) + alongW * (heights[v[2]] - z));
}

float MeshData::HeightAt(const Place& place) const
{
    const int32_t face = FaceAt(place);
    return face < 0 ? 0.0f : FaceHeight(face, place.point);
}

Place MeshData::PlaceBelow(Point p, int32_t z) const
{
    int32_t best = -1;
    float bestHeight = 0.0f;
    VisitFaces({p, p}, [&](int32_t face) {
        if (!faces.Contains(face, p))
            return;
        const float height = FaceHeight(face, p);
        if (height <= static_cast<float>(z) && (best < 0 || height > bestHeight))
        {
            best = face;
            bestHeight = height;
        }
    });
    return {p, best < 0 ? -1 : CellOnFace(best, p)};
}

Place MeshData::PlaceNear(Point p, int32_t z, int32_t horizontal, int32_t vertical) const
{
    const Box box{{p.x - horizontal, p.y - horizontal}, {p.x + horizontal, p.y + horizontal}};
    Place best{p, -1};
    int64_t bestDistance = std::numeric_limits<int64_t>::max();
    float bestRise = 0.0f;
    const auto offer = [&](int32_t face, Point at) {
        const int64_t distance = Dot(at - p, at - p);
        if (distance > bestDistance || !box.Contains(at) || !faces.Contains(face, at))
            return;
        const float rise = std::abs(FaceHeight(face, at) - static_cast<float>(z));
        if (rise > static_cast<float>(vertical) || (distance == bestDistance && rise >= bestRise))
            return;
        const int32_t cell = CellOnFace(face, at);
        if (cell < 0)
            return;
        best = {at, cell};
        bestDistance = distance;
        bestRise = rise;
    };
    VisitFaces(box, [&](int32_t face) {
        if (faces.Contains(face, p))
        {
            offer(face, p);
            return;
        }
        for (int32_t edge = 0; edge < 3; ++edge)
        {
            const Point u = faces.EdgePoint(face, edge);
            const Point d = faces.EdgePoint(face, edge + 1) - u;
            const auto length = static_cast<double>(Dot(d, d));
            const double t = length > 0.0 ? std::clamp(static_cast<double>(Dot(p - u, d)) / length, 0.0, 1.0) : 0.0;
            const Point q{static_cast<int32_t>(std::floor(u.x + t * d.x)), static_cast<int32_t>(std::floor(u.y + t * d.y))};
            for (int32_t y = q.y - 1; y <= q.y + 2; ++y)
            {
                for (int32_t x = q.x - 1; x <= q.x + 2; ++x)
                    offer(face, {x, y});
            }
        }
    });
    return best;
}

std::vector<float> MeshData::Costs(const std::vector<float>& extra) const
{
    std::vector<float> costs = baseCosts;
    for (size_t i = 0; i < extra.size(); ++i)
        AddCostAt(costs, static_cast<int32_t>(i), extra[i]);
    return costs;
}

void MeshData::AddCosts(const std::vector<float>& extra)
{
    baseCosts = Costs(extra);
}

bool MeshData::CostsDiffer(const std::vector<float>& a, const std::vector<float>& b) const
{
    for (size_t i = 0; i < surfaceUsed.size(); ++i)
    {
        const auto type = static_cast<int32_t>(i);
        if (surfaceUsed[i] && CostOf(a, type) != CostOf(b, type))
            return true;
    }
    return false;
}

float MeshData::SurfaceCost(int32_t cell, Point a, Point b, const std::vector<float>& costs) const
{
    const int32_t start = FaceAt({a, cell});
    if (start < 0)
        return kImpassable;
    const Point d = b - a;
    const double length = std::sqrt(static_cast<double>(Dot(d, d)));
    double total = 0.0;
    const int32_t end = faces.Walk(start, a, b, [&](int32_t face, const Span& span) {
        float cost = CostOf(costs, surfaces[face]);
        // Along a border the cheaper side counts.
        for (int32_t edge = 0; edge < 3; ++edge)
        {
            const int32_t other = faces.Neighbour(face, edge);
            if (other < 0)
                continue;
            const Point u = faces.EdgePoint(face, edge);
            const Point v = faces.EdgePoint(face, edge + 1);
            if (Side(u, v, a) == 0 && Side(u, v, b) == 0 && Dearer(cost, CostOf(costs, surfaces[other])))
                cost = CostOf(costs, surfaces[other]);
        }
        if (cost == kImpassable)
            return false;
        total += (Value(span.to) - Value(span.from)) * length * cost;
        return true;
    });
    return end == kBlocked ? kImpassable : static_cast<float>(total);
}

std::vector<Corner> MeshData::SurfaceCorners(const std::vector<float>& costs) const
{
    const auto edgeCount = static_cast<int32_t>(faceVertices.size());
    const auto twin = [&](int32_t edge) {
        const int32_t face = faces.Neighbour(edge / 3, edge % 3);
        return face < 0 ? -1 : face * 3 + faces.NeighbourEdge(edge / 3, edge % 3);
    };
    const auto direction = [&](int32_t edge) {
        return faces.EdgePoint(edge / 3, edge % 3 + 1) - faces.EdgePoint(edge / 3, edge % 3);
    };
    const auto border = [&](int32_t edge) {
        return Dearer(CostOf(costs, surfaces[edge / 3]), CostOf(costs, surfaces[twin(edge) / 3]));
    };
    const auto down = [&](int32_t edge) {
        const Point d = direction(edge);
        return d.y < 0 || (d.y == 0 && d.x > 0);
    };

    std::vector<std::vector<int32_t>> leaving(heights.size());
    std::vector<bool> outer(heights.size(), false);
    for (int32_t edge = 0; edge < edgeCount; ++edge)
    {
        leaving[faceVertices[edge]].push_back(edge);
        if (twin(edge) < 0)
        {
            outer[faceVertices[edge]] = true;
            outer[faceVertices[NextEdge(edge)]] = true;
        }
    }

    std::vector<Corner> corners;
    for (size_t vertex = 0; vertex < leaving.size(); ++vertex)
    {
        if (outer[vertex])
            continue;
        for (const int32_t edge : leaving[vertex])
        {
            if (!border(edge))
                continue;
            const Point after = direction(edge);
            int32_t arriving = PreviousEdge(edge);
            for (size_t i = 0; i < leaving[vertex].size() && !border(arriving); ++i)
            {
                if (Cross(direction(arriving), after) >= 0)
                    break;
                arriving = PreviousEdge(twin(arriving));
            }
            const Point before = direction(arriving);
            if (!border(arriving) || Cross(before, after) >= 0)
                continue;
            for (const int32_t other : leaving[vertex])
            {
                if (!down(other) || !down(PreviousEdge(other)))
                    continue;
                const Point p = faces.EdgePoint(edge / 3, edge % 3);
                const int32_t cell = CellOnFace(other / 3, p);
                if (cell >= 0)
                    corners.push_back({{p, cell}, before, after});
                break;
            }
        }
    }
    std::sort(corners.begin(), corners.end(), CornerBefore);
    return corners;
}
} // namespace pathengine
