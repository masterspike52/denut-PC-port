#include "pathengine/path.h"

#include <cmath>
#include <optional>
#include <utility>

namespace pathengine
{
namespace
{
constexpr int32_t kMostSections = 4096; // in one turn

// The heading after one section's turn at the ratio, to the left or the right.
Point Turned(Point heading, float ratio, bool left)
{
    const auto x = static_cast<int32_t>(static_cast<float>(heading.y) * ratio);
    const auto y = static_cast<int32_t>(static_cast<float>(-heading.x) * ratio);
    return left ? heading - Point{x, y} : heading + Point{x, y};
}

// Whether the direction is within one section's turn of the heading.
bool AtHeading(float ratio, Point heading, Point direction)
{
    return SideOf(Turned(heading, ratio, false), direction) != 2 && SideOf(Turned(heading, ratio, true), direction) != 1;
}

struct Turn
{
    std::vector<PathPoint> points;
    int32_t skipped; // points of the path it goes past
};

// The sections that turn from the heading at the path's point at until they head for one of its next points.
std::optional<Turn> TurnFrom(const Query& query, const std::vector<PathPoint>& path, int32_t at, Point heading,
                             int32_t section, float ratio)
{
    const auto pointAt = [&](int32_t i) { return path[static_cast<size_t>(i)].place.point; };
    Place current = path[static_cast<size_t>(at)].place;
    int32_t next = at + 1;
    int32_t remaining = static_cast<int32_t>(path.size()) - 1 - at;
    const int32_t side = SideOf(heading, pointAt(next) - current.point);
    const int32_t turn = side ? side : 2;
    const int32_t opposite = 3 - turn;
    Turn result{{}, 0};

    for (int32_t count = 0; count < kMostSections; ++count)
    {
        Point step = Turned(heading, ratio, turn == 1);
        const double length = std::sqrt(static_cast<double>(Dot(step, step)));
        if (length == 0.0)
            return std::nullopt;
        step = {static_cast<int32_t>(step.x * static_cast<double>(section) / length),
                static_cast<int32_t>(step.y * static_cast<double>(section) / length)};
        const Point to = current.point + step;

        // The path has to keep turning the same way, and the section can't pass its last point.
        const auto passes = [&] {
            const Point segment = pointAt(next) - pointAt(next - 1);
            if (remaining > 1 && SideOf(segment, pointAt(next + 1) - pointAt(next - 1)) != turn)
                remaining = 1;
            return remaining == 1 && SideOf({segment.y, -segment.x}, to - pointAt(next)) == 1;
        };
        if (passes())
            return std::nullopt;
        while (remaining > 1 && SideOf(pointAt(next + 1) - pointAt(next), to - pointAt(next)) == opposite)
        {
            if (SideOf(step, pointAt(next) - current.point) == opposite)
                return std::nullopt;
            --remaining;
            ++next;
            if (passes())
                return std::nullopt;
        }
        if (SideOf(pointAt(next) - pointAt(next - 1), to - pointAt(next - 1)) == turn)
            return std::nullopt;

        const int32_t cell = query.Free(current.cell, current.point, to);
        if (cell == kBlocked)
            return std::nullopt;
        current = {to, cell};
        result.points.push_back(PathPoint{current});
        heading = step;
        const Point direction = pointAt(next) - current.point;
        if (Length(direction) >= section && AtHeading(ratio, heading, direction))
        {
            if (!query.FreeTo(current, path[static_cast<size_t>(next)].place))
                return std::nullopt;
            result.skipped = next - at - 1;
            return result;
        }
    }
    return std::nullopt;
}

// Appends the curved copy of a stretch without connections.
void AppendCurved(const Query& query, const std::vector<PathPoint>& path, Point heading, int32_t section, float firstRatio,
                  float secondRatio, std::vector<PathPoint>& out)
{
    const int32_t last = static_cast<int32_t>(path.size()) - 1;
    for (int32_t i = 0; i < last; ++i)
    {
        out.push_back({path[static_cast<size_t>(i)].place});
        if (heading != Point{})
        {
            const Point direction = path[static_cast<size_t>(i) + 1].place.point - out.back().place.point;
            if (!AtHeading(firstRatio, heading, direction))
            {
                std::optional<Turn> turn = TurnFrom(query, path, i, heading, section, firstRatio);
                if (!turn && !AtHeading(secondRatio, heading, direction))
                    turn = TurnFrom(query, path, i, heading, section, secondRatio);
                if (turn)
                {
                    out.insert(out.end(), turn->points.begin(), turn->points.end());
                    i += turn->skipped;
                }
            }
        }
        heading = path[static_cast<size_t>(i) + 1].place.point - out.back().place.point;
    }
    out.push_back({path[static_cast<size_t>(last)].place});
}
} // namespace

Path::Path(std::vector<PathPoint> pathPoints)
    : points(std::move(pathPoints))
{
    StartLine();
}

void Path::StartLine()
{
    covered = 0.0f;
    if (points.size() < 2)
        return;
    lineStart = points[0].place.point;
    lineEnd = points[1].place.point;
    lineLength = Length(lineEnd - lineStart);
}

void Path::DropFirst()
{
    points.erase(points.begin());
    StartLine();
}

bool Path::Advance(const Query& query, float distance)
{
    if (points.size() < 2)
        return false;
    if (points[0].connection != -1)
    {
        DropFirst();
        return false;
    }
    while (true)
    {
        const float end = covered + distance;
        const Place from = points[0].place;
        const Point target = points[1].place.point;
        if (static_cast<int32_t>(end) >= lineLength)
        {
            const float left = std::max(end - static_cast<float>(lineLength), 0.0f);
            if (query.Free(from.cell, from.point, target) == kBlocked)
                return true;
            DropFirst();
            if (points.size() < 2 || points[0].connection != -1)
                return false;
            distance = left;
            continue;
        }

        // The place on the line's longer axis, then the integer points at either side of the line there.
        const Point d = lineEnd - lineStart;
        const bool alongX = std::abs(d.x) >= std::abs(d.y);
        const int32_t extent = alongX ? d.x : d.y;
        const int64_t size = std::abs(extent);
        int64_t steps = static_cast<int32_t>(end * 100.0f) * size / (int64_t{100} * lineLength);
        if (steps == size)
            --steps;
        const int32_t first = (alongX ? lineStart.x : lineStart.y) + static_cast<int32_t>(extent > 0 ? steps : -steps);
        const Point rest = target - from.point;
        int64_t divisor = alongX ? rest.x : rest.y;
        int64_t product = static_cast<int64_t>(alongX ? rest.y : rest.x) * (first - (alongX ? from.point.x : from.point.y));
        Point places[2]{from.point, from.point};
        int32_t count = 1;
        if (divisor)
        {
            if (divisor < 0)
            {
                divisor = -divisor;
                product = -product;
            }
            int64_t across = product / divisor;
            const int64_t remainder = product - across * divisor;
            if (remainder < 0)
                --across;
            const int32_t second = (alongX ? from.point.y : from.point.x) + static_cast<int32_t>(across);
            places[0] = alongX ? Point{first, second} : Point{second, first};
            if (remainder)
            {
                places[1] = alongX ? Point{first, second + 1} : Point{second + 1, first};
                count = 2;
                // First the one on the side the line started from.
                const int32_t side = SideOf(rest, lineStart - from.point);
                if (SideOf(rest, places[0] - from.point) != (side ? side : 1))
                    std::swap(places[0], places[1]);
            }
        }
        for (int32_t i = 0; i < count; ++i)
        {
            const int32_t cell = query.Free(from.cell, from.point, places[i]);
            if (cell == kBlocked || query.Free(cell, places[i], target) == kBlocked)
                continue;
            points[0].place = {places[i], cell};
            covered += distance;
            return false;
        }
        if (query.Free(from.cell, from.point, target) == kBlocked)
            return true;
        DropFirst();
        return false;
    }
}

Path Path::Curved(const Query& query, Point heading, int32_t section, float firstRatio, float secondRatio) const
{
    std::vector<PathPoint> curved;
    std::vector<PathPoint> stretch;
    for (const PathPoint& point : points)
    {
        stretch.push_back(point);
        if (point.connection == -1 && &point != &points.back())
            continue;
        AppendCurved(query, stretch, heading, section, firstRatio, secondRatio, curved);
        curved.back().connection = point.connection;
        stretch.clear();
        heading = {};
    }
    return Path(std::move(curved));
}
} // namespace pathengine
