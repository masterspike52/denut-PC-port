#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "pathengine/mesh_data.h"

namespace pathengine
{
// A shape's corners from its origin, convex and clockwise.
struct Outline
{
    uint32_t id = 0; // never the same for two shapes
    std::vector<Point> points;
};

// The places of an agent's origin that something keeps it from: the open inside of an expanded polygon, cut by
// closed half planes to what can be reached straight over the mesh from what's in the way.
struct ZoneView
{
    const Point* points;
    int32_t pointCount;
    const HalfPlane* planes;
    int32_t planeCount;
    Box box;

    bool Contains(Point p) const;
    // The stretch of the segment inside; false when there is none.
    bool Crosses(Point a, Point b, Span& span) const;
};

// What a moving agent, or an obstacle set's one, keeps another shape from.
struct Obstacle
{
    uint32_t outline = 0; // the other shape
    std::vector<Point> points;
    Box box;
    std::vector<int32_t> cells; // sorted

    ZoneView View() const;
    bool InCell(int32_t cell) const;
};

std::shared_ptr<const Obstacle> MakeObstacle(const MeshData& mesh, const Outline& outline, const Place& place,
                                             const std::vector<Point>& points);

// One way on from a graph state. A state is a corner's index times 2, plus 1 for passing it with a right turn.
struct GraphEdge
{
    int32_t state;
    int32_t cost;
};

// Whether a line along d can go on from, or come to, a corner that's passed with the side's turn.
bool Leaves(const Corner& corner, Point d, int32_t side);
bool Arrives(const Corner& corner, Point d, int32_t side);

// What the mesh keeps one shape from, and the graph over the corners it can turn at.
class ShapeData
{
public:
    ShapeData(std::shared_ptr<const MeshData> mesh, const Outline& outline);

    void BuildZones();
    // The graph from a "pathfindPreprocess" document; false when it isn't this shape's or doesn't match the mesh.
    bool LoadGraph(const uint8_t* data, int32_t size);
    void BuildGraph(); // from nothing, when the asset has none

    bool HasZones() const { return !cellZones.empty(); }
    bool HasGraph() const { return !edgeStart.empty(); }

    int32_t ZoneCount(int32_t cell) const { return static_cast<int32_t>(cellZones[cell].size()); }
    ZoneView Zone(int32_t cell, int32_t index) const;
    bool Blocked(const Place& place) const;
    // Follows the segment and gives the cell it ends in, or kBlocked. Obstacles can be null, and one the segment
    // starts inside of isn't in its way.
    int32_t Free(int32_t cell, Point a, Point b, const std::vector<const Obstacle*>* obstacles, bool walls = true) const;

    const std::shared_ptr<const MeshData> mesh;
    const Outline outline;
    std::vector<Corner> corners;
    std::vector<int32_t> edgeStart; // by state, one more than there are
    std::vector<GraphEdge> edges;

private:
    struct StoredZone
    {
        int32_t polygon;
        int32_t firstPlane;
        int32_t planeCount;
    };
    struct Polygon
    {
        std::vector<Point> points;
        Box box;
    };
    struct Builder;

    std::vector<Corner> WallCorners() const;

    std::vector<Polygon> polygons;
    std::vector<HalfPlane> planes;
    std::vector<std::vector<StoredZone>> cellZones;
};

// A context's surface costs over a shape's graph: the corners they add, and which of its edges they close.
struct Overlay
{
    std::shared_ptr<const ShapeData> shape;
    std::vector<float> costs; // the base ones and the context's
    bool changed = false;     // from the base ones, on a surface that's there
    bool addsCost = false;    // more than closing surfaces
    std::vector<Corner> corners;

    std::mutex lock; // held over a search, which fills edgeStates
    std::vector<uint8_t> edgeStates;
};

std::shared_ptr<Overlay> MakeOverlay(const std::shared_ptr<const ShapeData>& shape, const std::vector<float>& contextCosts);
} // namespace pathengine
