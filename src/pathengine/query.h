#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "pathengine/shape_data.h"

class PathQueryCallback;

namespace pathengine
{
// An off-mesh connection between two of the mesh's end points.
struct Connection
{
    int32_t from;
    int32_t to;
    int32_t penalty;
};

// One that a query may take.
struct OpenConnection
{
    int32_t index;
    Place from;
    Place to;
    int64_t cost;
};

struct PathPoint
{
    Place place;
    int32_t connection = -1; // the one taken from here
};

// Everything one query needs, taken together under the lock; it then runs without it.
class Query
{
public:
    void AddObstacle(std::shared_ptr<const Obstacle> obstacle);

    bool Blocked(const Place& place) const; // by the mesh or an obstacle
    // The cell the free segment ends in, else kBlocked.
    int32_t Free(int32_t cell, Point a, Point b) const;
    bool FreeTo(const Place& from, const Place& to) const; // and it ends at that very place
    bool InBounds(Point p) const { return !bounded || bounds.Contains(p); }

    // The shortest path, or no points when there is none. The callback can end the search, which then gives the path to
    // where it had got.
    std::vector<PathPoint> FindPath(const Place& start, const Place& goal, PathQueryCallback* callback) const;
    // The shortest path out of the square of that half size around from.
    std::vector<PathPoint> FindPathAway(const Place& start, const Place& from, int32_t distance,
                                        PathQueryCallback* callback) const;
    // The nearest unblocked place in the square of that half size around the place; cell -1 for none.
    Place ClosestFree(const Place& place, int32_t distance) const;

    std::shared_ptr<const ShapeData> shape;
    std::shared_ptr<Overlay> overlay; // null, or one that changes the costs
    std::vector<OpenConnection> connections;
    bool bounded = false;
    Box bounds;

private:
    friend class Search;

    std::vector<std::shared_ptr<const Obstacle>> obstacles;
    std::vector<const Obstacle*> inTheWay; // the same ones
};
} // namespace pathengine
