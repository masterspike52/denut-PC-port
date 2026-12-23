#pragma once

#include <cstdint>
#include <vector>

#include "pathengine/query.h"

namespace pathengine
{
// A found path, which loses its passed points as an agent follows it.
class Path
{
public:
    explicit Path(std::vector<PathPoint> points);

    int32_t Count() const { return static_cast<int32_t>(points.size()); }
    const PathPoint& At(int32_t index) const { return points[static_cast<size_t>(index)]; }

    // Moves its start along by the distance, whose fraction it remembers. True when something is in the way.
    bool Advance(const Query& query, float distance);

    // A copy that turns no sharper than the first ratio, else the second, in sections of that length. The heading is the
    // one at the start, or zero for any.
    Path Curved(const Query& query, Point heading, int32_t section, float firstRatio, float secondRatio) const;

private:
    void DropFirst();
    void StartLine();

    std::vector<PathPoint> points;
    Point lineStart; // of the segment it's on, which the start point leaves by a rounding
    Point lineEnd;
    int32_t lineLength = 0;
    float covered = 0.0f; // of that line
};
} // namespace pathengine
