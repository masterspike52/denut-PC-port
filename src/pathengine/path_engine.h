#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "libraries/path_engine.h"
#include "pathengine/path.h"
#include "pathengine/query.h"

// The objects behind the PathEngine calls libraries/path_engine.h declares; a native navigation library of our own.

class PathErrorHandler;

// What every object shares: the game destroys some through a void* without knowing which kind they are.
class PathEngineObject
{
public:
    PathEngineObject();
    virtual ~PathEngineObject();
    PathEngineObject(const PathEngineObject&) = delete;
    PathEngineObject& operator=(const PathEngineObject&) = delete;

    virtual void Destroy();
};

// An agent's outline. It outlives its destruction while agents placed with it remain.
class PathEngineShape final : public PathEngineObject
{
public:
    explicit PathEngineShape(std::vector<pathengine::Point> points);

    void Destroy() override;
    void AddReference();
    void Release();

    const std::shared_ptr<const pathengine::Outline> outline;

private:
    int32_t references = 1;
    bool destroyed = false;
};

class PathEngineMesh final : public PathEngineObject
{
public:
    explicit PathEngineMesh(std::shared_ptr<pathengine::MeshData> data);

    const std::shared_ptr<pathengine::MeshData> data;
    std::vector<PathEnginePosition> endPoints; // of the off-mesh connections
    std::vector<pathengine::Connection> connections;

    // What keeps the shape out, made the first time; with the graph too for finding paths.
    std::shared_ptr<pathengine::ShapeData> Shape(const pathengine::Outline& outline, bool graph = false);
    std::shared_ptr<pathengine::ShapeData> FindShape(const pathengine::Outline& outline) const;
    void ClearShapes();
    int64_t ConnectionCost(const pathengine::Connection& connection, int32_t penalty) const;

private:
    std::vector<std::shared_ptr<pathengine::ShapeData>> shapes;
};

// A placed agent, which is both what moves and what is in the way of others.
class PathEngineAgent final : public PathEngineObject
{
public:
    PathEngineAgent(PathEngineMesh* mesh, PathEngineShape* shape, const PathEnginePosition& position);
    ~PathEngineAgent() override;

    PathEnginePosition Position() const;
    void Move(const PathEnginePosition& position);
    // Its outline expanded by another one, kept until it moves.
    std::shared_ptr<const pathengine::Obstacle> ObstacleFor(const pathengine::Outline& outline);

    PathEngineMesh* const mesh;
    const std::shared_ptr<pathengine::MeshData> data;
    PathEngineShape* const shape;
    void* userData = nullptr;
    std::vector<PathEngineContext*> contexts;
    std::vector<PathEngineObstacleSet*> sets;

private:
    PathEnginePosition position;
    std::vector<std::shared_ptr<const pathengine::Obstacle>> obstacles;
};

class PathEngineObstacleSet final : public PathEngineObject
{
public:
    ~PathEngineObstacleSet() override;

    std::vector<PathEngineAgent*> agents;
    std::vector<PathEngineContext*> contexts;
};

class PathEngineContext final : public PathEngineObject
{
public:
    explicit PathEngineContext(PathEngineMesh* mesh);
    ~PathEngineContext() override;

    std::shared_ptr<pathengine::Overlay> OverlayFor(const std::shared_ptr<pathengine::ShapeData>& shape);

    PathEngineMesh* const mesh;
    std::vector<PathEngineAgent*> agents;
    std::vector<PathEngineObstacleSet*> sets;
    std::vector<float> costs;             // by surface type, -1 for one that can't be crossed
    std::vector<int64_t> connectionCosts; // what each connection takes here, -1 when it's off; the mesh's own past its end
    bool bounded = false;
    int32_t bounds[4]{};
    std::vector<std::shared_ptr<pathengine::Overlay>> overlays;
};

class PathEnginePath final : public PathEngineObject
{
public:
    explicit PathEnginePath(pathengine::Path path);

    pathengine::Path path;
};

class PathEngineRootInterface
{
public:
    explicit PathEngineRootInterface(PathErrorHandler* errorHandler);

    void Seed(uint32_t seed);
    uint32_t Random();
    int32_t Error(const char* type, const char* description, const char* const* attributes = nullptr) const;

private:
    int32_t Random15();

    PathErrorHandler* const errorHandler;
    int32_t state = 0;
};

namespace pathengine
{
// Guards every object's changing parts; queries take what they need under it, then run without it.
std::recursive_mutex& Lock();

// The shape's query against the mesh and the context's obstacles, but for one agent. A context can be null, and one
// for finding paths has its costs and connections too.
Query MakeQuery(PathEngineMesh* mesh, const PathEngineShape* shape, PathEngineContext* context,
                const PathEngineAgent* except, bool paths);

Place ToPlace(const PathEnginePosition& position);
PathEnginePosition ToPosition(const Place& place);
} // namespace pathengine
