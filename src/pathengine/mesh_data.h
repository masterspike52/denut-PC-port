#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "pathengine/geometry.h"

namespace pathengine
{
// A place on the mesh: a point and the cell it's in, -1 for none.
struct Place
{
    Point point;
    int32_t cell = -1;

    friend bool operator==(const Place&, const Place&) = default;
};

constexpr int32_t kBlocked = -1;

// Convex clockwise polygons joined over their edges: the 3D triangles seen from above, and the merged cells.
class Tiles
{
public:
    int32_t Count() const { return static_cast<int32_t>(first.size()) - 1; }
    int32_t EdgeCount(int32_t tile) const { return first[tile + 1] - first[tile]; }
    const Point* Points(int32_t tile) const { return points.data() + first[tile]; }
    Point EdgePoint(int32_t tile, int32_t edge) const // of the edge's end too, with edge + 1
    {
        return points[first[tile] + (edge < EdgeCount(tile) ? edge : 0)];
    }
    int32_t Neighbour(int32_t tile, int32_t edge) const { return neighbours[first[tile] + edge]; }
    int32_t NeighbourEdge(int32_t tile, int32_t edge) const { return neighbourEdges[first[tile] + edge]; }
    bool Contains(int32_t tile, Point p) const { return Inside(Points(tile), EdgeCount(tile), p); }

    // The neighbours come from connections stored on either side of an edge, matched by its two vertices.
    void Build(const std::vector<int32_t>& vertices, const std::vector<int32_t>& connections, const std::vector<Point>& all);

    // Follows the segment from the tile, calling visit(tile, span) for each stretch until it returns false. Gives the
    // last tile, or kBlocked when the segment leaves the mesh or visit stops it.
    template <class Visit>
    int32_t Walk(int32_t tile, Point a, Point b, Visit&& visit) const
    {
        Span span;
        if (a == b)
            return visit(tile, span) ? tile : kBlocked;
        if (!Clip(Points(tile), EdgeCount(tile), a, b, span))
            return kBlocked;
        Ratio at{0, 1};
        while (true)
        {
            const bool last = span.to.n == span.to.d;
            if ((last || at < span.to) && !visit(tile, span))
                return kBlocked;
            if (last)
                return tile;
            at = span.to;
            tile = Next(tile, a, b, at, span);
            if (tile == kBlocked)
                return kBlocked;
        }
    }

    // Whether the target is the tile, or another one around the point with a way there over edges through the point.
    bool Touches(int32_t tile, Point p, int32_t target) const;

    // The tiles the polygon's inside reaches from the tile, sorted.
    std::vector<int32_t> Flood(const std::vector<Point>& polygon, int32_t tile) const;

    std::vector<int32_t> first{0};
    std::vector<Point> points;

private:
    // The tile around the place where the segment leaves that takes it further, with its stretch.
    int32_t Next(int32_t tile, Point a, Point b, Ratio at, Span& span) const;

    std::vector<int32_t> neighbours;
    std::vector<int32_t> neighbourEdges;
};

// An obstacle that's part of the mesh.
struct BaseObstacle
{
    Place place;
    std::vector<Point> points; // from the place
};

// Where paths can turn: the outline comes in along before and goes on along after, with what's in the way right of it.
struct Corner
{
    Place place;
    Point before;
    Point after;

    friend bool operator==(const Corner&, const Corner&) = default;
};

constexpr float kImpassable = -1.0f;

// A ground mesh as its document describes it. Nothing changes once the shapes' data are made from it.
class MeshData
{
public:
    // Reads the "mesh" document; false when it isn't one.
    bool Load(const uint8_t* data, int32_t size, bool xml);

    int32_t SurfaceAt(const Place& place) const; // the surface type
    float HeightAt(const Place& place) const;
    // The place on the highest ground that isn't above z.
    Place PlaceBelow(Point p, int32_t z) const;
    // The nearest place in the box around the point.
    Place PlaceNear(Point p, int32_t z, int32_t horizontal, int32_t vertical) const;

    // The face of the cell with the point, or -1.
    int32_t FaceAt(const Place& place) const;
    // The first of the face's cells with the point, or -1.
    int32_t CellOnFace(int32_t face, Point p) const;

    // By surface type, over the base costs plus the extra ones.
    std::vector<float> Costs(const std::vector<float>& extra) const;
    void AddCosts(const std::vector<float>& extra);

    // What the surfaces from a to b add to the length, or kImpassable.
    float SurfaceCost(int32_t cell, Point a, Point b, const std::vector<float>& costs) const;

    // The corners of the dearer surfaces, in the order the shipped graphs have them in.
    std::vector<Corner> SurfaceCorners(const std::vector<float>& costs) const;

    // Whether two cost tables differ on a surface that's there.
    bool CostsDiffer(const std::vector<float>& a, const std::vector<float>& b) const;

    Tiles faces;
    Tiles cells;
    std::vector<BaseObstacle> obstacles;
    std::vector<float> baseCosts; // by surface type

private:
    float FaceHeight(int32_t face, Point p) const;
    void MatchCells(const std::vector<int32_t>& cellVertices, const std::vector<Point>& points);
    void MakeGrid();
    template <class Visit>
    void VisitFaces(const Box& box, Visit&& visit) const;

    std::vector<int32_t> faceVertices;
    std::vector<float> heights;   // by vertex
    std::vector<int32_t> surfaces; // by face
    std::vector<std::vector<int32_t>> cellFaces;
    std::vector<std::vector<int32_t>> faceCells;
    std::vector<bool> surfaceUsed;

    // The faces by square, to find the ones at a point.
    Box gridBox;
    int32_t gridStep = 1;
    int32_t gridWidth = 0;
    int32_t gridHeight = 0;
    std::vector<std::vector<int32_t>> grid;
};
} // namespace pathengine
