#include <cstdlib>
#include <queue>
#include <set>
#include <utility>

#include "core/jobs.h"
#include "pathengine/query.h"

namespace pathengine
{
namespace
{
constexpr uint8_t kEdgeOpen = 1;
constexpr uint8_t kEdgeClosed = 2;
constexpr int32_t kSides = 4; // of the square a path away leaves

struct Node
{
    Place place; // cell -1 until it's been checked, for one of the square's sides
    int32_t state;
    int32_t parent;
    int32_t edge; // of the shape's graph, or -1
    int64_t cost; // from the start
    bool checked;
};

struct Entry
{
    int64_t total; // with what's left at least
    int64_t cost;
    int32_t node;

    // The cheapest comes first, then the one furthest along.
    friend bool operator<(const Entry& a, const Entry& b)
    {
        if (a.total != b.total)
            return a.total > b.total;
        return a.cost != b.cost ? a.cost < b.cost : a.node > b.node;
    }
};
} // namespace

// A* over the shape's graph, the corners the context and the obstacles add, and the off-mesh connections. A step's
// segment is only tested once it's the cheapest one left.
class Search
{
public:
    explicit Search(const Query& searched);

    std::vector<PathPoint> To(const Place& start, const Place& target, PathQueryCallback* callback);
    std::vector<PathPoint> OutOf(const Place& start, const Place& from, int32_t distance, PathQueryCallback* callback);

private:
    // The states: two for each corner, one for reaching each connection, one for its other end, then the goals.
    int32_t Reaching(int32_t connection) const { return CornerStates() + connection; }
    int32_t Leaving(int32_t connection) const { return Reaching(connection) + ConnectionCount(); }
    int32_t Goal(int32_t goal) const { return Leaving(goal) + ConnectionCount(); }
    int32_t CornerStates() const { return static_cast<int32_t>(corners.size()) * 2; }
    int32_t ConnectionCount() const { return static_cast<int32_t>(query.connections.size()); }

    std::vector<PathPoint> Run(const Place& start, PathQueryCallback* callback);
    void Expand(int32_t node);
    void Push(int32_t parent, int32_t state, const Place& place, int64_t cost, bool checked, int32_t edge = -1);
    void Queue(int32_t node);
    bool Check(Node& node);
    bool GraphEdgeOpen(const Node& from, const Node& to);
    int64_t Left(Point p) const;
    void FindExits(int32_t cell);
    std::vector<PathPoint> PathTo(int32_t node) const;

    const Query& query;
    const ShapeData& shape;
    const MeshData& mesh;
    std::vector<const Corner*> corners;
    std::vector<Corner> obstacleCorners;
    bool graphNeedsChecks;

    bool away = false;
    Box square;
    std::vector<Place> goals; // the target, or the ways out that aren't straight to a side

    std::vector<Node> nodes;
    std::priority_queue<Entry> open;
    std::vector<uint8_t> closed;
};

Search::Search(const Query& searched)
    : query(searched)
    , shape(*searched.shape)
    , mesh(*searched.shape->mesh)
    , graphNeedsChecks(searched.overlay || searched.bounded || !searched.inTheWay.empty())
{
    // The obstacles' own corners that nothing else covers.
    for (const Obstacle* const obstacle : query.inTheWay)
    {
        const std::vector<Point>& points = obstacle->points;
        for (size_t i = 0; i < points.size(); ++i)
        {
            const Point p = points[i];
            const auto cell = std::find_if(obstacle->cells.begin(), obstacle->cells.end(),
                                           [&](int32_t c) { return mesh.cells.Contains(c, p); });
            if (cell == obstacle->cells.end() || query.Blocked({p, *cell}))
                continue;
            const Point before = p - points[i ? i - 1 : points.size() - 1];
            const Point after = points[i + 1 < points.size() ? i + 1 : 0] - p;
            obstacleCorners.push_back({{p, *cell}, before, after});
        }
    }
    for (const Corner& corner : shape.corners)
        corners.push_back(&corner);
    if (query.overlay)
    {
        for (const Corner& corner : query.overlay->corners)
            corners.push_back(&corner);
    }
    for (const Corner& corner : obstacleCorners)
        corners.push_back(&corner);
}

std::vector<PathPoint> Search::To(const Place& start, const Place& target, PathQueryCallback* callback)
{
    goals.push_back(target);
    return Run(start, callback);
}

std::vector<PathPoint> Search::OutOf(const Place& start, const Place& from, int32_t distance, PathQueryCallback* callback)
{
    away = true;
    square = {{from.point.x - distance, from.point.y - distance}, {from.point.x + distance, from.point.y + distance}};
    FindExits(from.cell);
    return Run(start, callback);
}

// The free places where the edges of what's in the way cross the square's sides.
void Search::FindExits(int32_t start)
{
    const std::vector<Point> outline{square.min, {square.min.x, square.max.y}, square.max, {square.max.x, square.min.y}};
    std::set<std::pair<int32_t, Point>> found;
    for (const int32_t cell : mesh.cells.Flood(outline, start))
    {
        const auto cross = [&](const ZoneView& zone) {
            for (int32_t i = 0; i < zone.pointCount; ++i)
            {
                const Point u = zone.points[i];
                const Point v = zone.points[(i + 1) % zone.pointCount];
                for (int32_t side = 0; side < kSides; ++side)
                {
                    // A side has one coordinate fixed; the crossing is between two integers on the other.
                    const bool fixedX = side < 2;
                    const Point corner = side % 2 ? square.max : square.min;
                    const int32_t at = fixedX ? corner.x : corner.y;
                    const int32_t fromU = at - (fixedX ? u.x : u.y);
                    const int32_t extent = fixedX ? v.x - u.x : v.y - u.y;
                    if (extent == 0 || (extent > 0 ? fromU < 0 || fromU > extent : fromU > 0 || fromU < extent))
                        continue;
                    const int64_t change = static_cast<int64_t>(fixedX ? v.y - u.y : v.x - u.x) * fromU;
                    int64_t across = change / extent;
                    if (across * extent != change && (change < 0) != (extent < 0))
                        --across;
                    const int32_t first = (fixedX ? u.y : u.x) + static_cast<int32_t>(across);
                    for (int32_t other = first; other <= first + 1; ++other)
                    {
                        const Point p = fixedX ? Point{at, other} : Point{other, at};
                        if (square.Contains(p) && mesh.cells.Contains(cell, p) && !query.Blocked({p, cell}))
                            found.insert({cell, p});
                    }
                }
            }
        };
        for (int32_t i = 0; i < shape.ZoneCount(cell); ++i)
        {
            const ZoneView zone = shape.Zone(cell, i);
            if (zone.box.Touches(square))
                cross(zone);
        }
        for (const Obstacle* const obstacle : query.inTheWay)
        {
            if (obstacle->box.Touches(square) && obstacle->InCell(cell))
                cross(obstacle->View());
        }
    }
    for (const auto& [cell, p] : found)
        goals.push_back({p, cell});
}

// What's left from the point at least.
int64_t Search::Left(Point p) const
{
    if (!away)
        return Length(goals[0].point - p);
    return std::max(0, std::min({p.x - square.min.x, p.y - square.min.y, square.max.x - p.x, square.max.y - p.y}));
}

void Search::Push(int32_t parent, int32_t state, const Place& place, int64_t cost, bool checked, int32_t edge)
{
    if (closed[state])
        return;
    nodes.push_back({place, state, parent, edge, nodes[parent].cost + cost, checked});
    Queue(static_cast<int32_t>(nodes.size()) - 1);
}

void Search::Queue(int32_t node)
{
    const int64_t cost = nodes[node].cost;
    open.push({cost + Left(nodes[node].place.point), cost, node});
}

void Search::Expand(int32_t index)
{
    const Node node = nodes[index];
    if (node.state >= Reaching(0) && node.state < Leaving(0))
    {
        const int32_t connection = node.state - Reaching(0);
        Push(index, Leaving(connection), query.connections[connection].to, query.connections[connection].cost, true);
        return;
    }
    const Point at = node.place.point;
    const Corner* const corner = node.state >= 0 && node.state < CornerStates() ? corners[node.state / 2] : nullptr;
    const auto canLeave = [&](Point d) { return !corner || Leaves(*corner, d, node.state & 1); };

    // From one of the graph's own corners the ways to the others are known.
    const auto graphCorners = static_cast<int32_t>(shape.corners.size());
    int32_t first = 0;
    if (corner && node.state < graphCorners * 2)
    {
        for (int32_t i = shape.edgeStart[node.state]; i < shape.edgeStart[node.state + 1]; ++i)
        {
            const GraphEdge& edge = shape.edges[i];
            Push(index, edge.state, shape.corners[edge.state / 2].place, edge.cost, !graphNeedsChecks, i);
        }
        first = graphCorners;
    }
    for (int32_t i = first; i < static_cast<int32_t>(corners.size()); ++i)
    {
        const Corner& other = *corners[i];
        const Point d = other.place.point - at;
        if (d == Point{} || !canLeave(d))
            continue;
        for (int32_t side = 0; side < 2; ++side)
        {
            if (Arrives(other, d, side))
                Push(index, i * 2 + side, other.place, Length(d), false);
        }
    }
    for (int32_t i = 0; i < ConnectionCount(); ++i)
    {
        const Point d = query.connections[i].from.point - at;
        if (d == Point{} || canLeave(d))
            Push(index, Reaching(i), query.connections[i].from, Length(d), false);
    }
    if (away)
    {
        const Place sides[kSides]{
            {{square.min.x, at.y}}, {{square.max.x, at.y}}, {{at.x, square.min.y}}, {{at.x, square.max.y}}};
        for (int32_t i = 0; i < kSides; ++i)
        {
            const Point d = sides[i].point - at;
            if (d == Point{} || canLeave(d))
                Push(index, Goal(i), sides[i], Length(d), false);
        }
    }
    const int32_t firstGoal = away ? kSides : 0;
    for (size_t i = 0; i < goals.size(); ++i)
    {
        const Point d = goals[i].point - at;
        if (d == Point{} || canLeave(d))
            Push(index, Goal(firstGoal + static_cast<int32_t>(i)), goals[i], Length(d), false);
    }
}

// Whether the context's surfaces and bounds and the obstacles leave one of the graph's edges open.
bool Search::GraphEdgeOpen(const Node& from, const Node& to)
{
    const Point a = from.place.point;
    const Point b = to.place.point;
    if (!query.InBounds(b))
        return false;
    if (query.overlay)
    {
        uint8_t& state = query.overlay->edgeStates[to.edge];
        if (!state)
        {
            const float cost = mesh.SurfaceCost(from.place.cell, a, b, query.overlay->costs);
            state = cost == kImpassable ? kEdgeClosed : kEdgeOpen;
        }
        if (state == kEdgeClosed)
            return false;
    }
    return shape.Free(from.place.cell, a, b, &query.inTheWay, false) != kBlocked;
}

// Tests the way to the node and gives it its real cost; false when something is in the way.
bool Search::Check(Node& node)
{
    const Node& from = nodes[node.parent];
    const Point a = from.place.point;
    const Point b = node.place.point;
    if (node.edge >= 0)
    {
        if (!GraphEdgeOpen(from, node))
            return false;
        if (!query.overlay || !query.overlay->addsCost)
            return true;
    }
    else
    {
        if (!query.InBounds(b))
            return false;
        const int32_t end = query.Free(from.place.cell, a, b);
        if (end == kBlocked)
            return false;
        if (node.place.cell < 0)
            node.place.cell = end;
        else if (!mesh.cells.Touches(end, b, node.place.cell))
            return false;
    }
    const float extra = mesh.SurfaceCost(from.place.cell, a, b, query.overlay ? query.overlay->costs : mesh.baseCosts);
    if (extra == kImpassable)
        return false;
    node.cost = from.cost + Length(b - a) + static_cast<int64_t>(extra);
    return true;
}

std::vector<PathPoint> Search::Run(const Place& start, PathQueryCallback* callback)
{
    closed.assign(static_cast<size_t>(Goal(0)) + kSides + goals.size(), uint8_t{0});
    nodes.push_back({start, -1, -1, -1, 0, true});
    int32_t current = 0;
    int32_t checkIn = callback ? callback->DesiredCallBackFrequency() : 0;
    while (true)
    {
        if (nodes[current].state >= Goal(0))
            return PathTo(current);
        // Out of time, wherever it is serves as the goal.
        if (callback && --checkIn == 0)
        {
            if (callback->Abort())
                return PathTo(current);
            checkIn = callback->DesiredCallBackFrequency();
        }
        Expand(current);
        while (true)
        {
            if (open.empty())
                return {};
            current = open.top().node;
            open.pop();
            Node& node = nodes[current];
            if (closed[node.state])
                continue;
            if (node.checked)
                break;
            const int64_t guessed = node.cost;
            if (!Check(node))
                continue;
            node.checked = true;
            if (node.cost == guessed)
                break;
            Queue(current);
        }
        closed[nodes[current].state] = 1;
    }
}

std::vector<PathPoint> Search::PathTo(int32_t node) const
{
    std::vector<PathPoint> path;
    for (; node >= 0; node = nodes[node].parent)
    {
        const int32_t state = nodes[node].state;
        const bool takes = !path.empty() && state >= Reaching(0) && state < Leaving(0);
        if (takes)
            path.push_back({nodes[node].place, query.connections[state - Reaching(0)].index});
        else if (path.empty() || path.back().place.point != nodes[node].place.point)
            path.push_back({nodes[node].place});
    }
    std::reverse(path.begin(), path.end());
    return path;
}

std::vector<PathPoint> Query::FindPath(const Place& start, const Place& goal, PathQueryCallback* callback) const
{
    if (start == goal || !InBounds(start.point))
        return {PathPoint{start}};
    if (start.cell < 0 || goal.cell < 0)
        return {};
    if (overlay)
    {
        const std::lock_guard guard(overlay->lock);
        return Search(*this).To(start, goal, callback);
    }
    return Search(*this).To(start, goal, callback);
}

std::vector<PathPoint> Query::FindPathAway(const Place& start, const Place& from, int32_t distance,
                                           PathQueryCallback* callback) const
{
    const Point d = start.point - from.point;
    if (std::abs(d.x) >= distance || std::abs(d.y) >= distance || !InBounds(start.point))
        return {PathPoint{start}};
    if (start.cell < 0)
        return {};
    // It's enough to be on another floor.
    const Box box{{from.point.x - distance, from.point.y - distance}, {from.point.x + distance, from.point.y + distance}};
    const std::vector<int32_t> reached =
        shape->mesh->cells.Flood({box.min, {box.min.x, box.max.y}, box.max, {box.max.x, box.min.y}}, from.cell);
    if (!std::binary_search(reached.begin(), reached.end(), start.cell))
        return {PathPoint{start}};
    if (overlay)
    {
        const std::lock_guard guard(overlay->lock);
        return Search(*this).OutOf(start, from, distance, callback);
    }
    return Search(*this).OutOf(start, from, distance, callback);
}
} // namespace pathengine
