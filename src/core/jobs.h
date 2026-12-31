#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"

namespace platform
{
struct BlockingQueue;
struct Event;
}

// One queue per reserved thread slot (main thread and the five workers).
constexpr int kJobQueueCount = 6;

// The 64-byte job messages. Most types carry an object and arguments; type 8 carries two floats.
struct JobMessage
{
    uint32_t type;
    int32_t senderSlot;
    uint32_t queueIndex;
    union
    {
        uintptr_t args[5];
        float values[2];
    };
};
static_assert(sizeof(JobMessage) <= 64);

// Job_Execute's message types.
constexpr uint32_t kJobHavokThreadBegin = 4;
constexpr uint32_t kJobHavokThreadInit = 5;
constexpr uint32_t kJobHavokThreadQuit = 6;
constexpr uint32_t kJobSetPhysicsWorld = 7;
constexpr uint32_t kJobPhysicsStep = 8;
constexpr uint32_t kJobPhysicsWorldStep = 9;
constexpr uint32_t kJobPhysicsSync = 10;
constexpr uint32_t kJobClearPhysicsWorld = 11;
constexpr uint32_t kJobReply = 12;
constexpr uint32_t kJobRunPathQueries = 15;
constexpr uint32_t kJobSetQueriesDone = 16;
constexpr uint32_t kJobRequestStop = 17;
constexpr uint32_t kJobCompressReplayChunk = 18;
constexpr uint32_t kJobReplayChunkCompressed = 19;
constexpr uint32_t kJobAsyncLoad2 = 20;
constexpr uint32_t kJobPumpFileManager = 21;

// The PathEngine objects, in libraries/path_engine.h: the mesh, an agent shape, a collision context, an obstacle set,
// an agent.
struct Navigation;
struct GameWorld;
class PathEngineMesh;
class PathEngineShape;
class PathEngineContext;
class PathEngineObstacleSet;
class PathEngineAgent;

// A world's navigation, 56 bytes on the Xbox; PathMesh_Init loads it.
struct NavigationSetup
{
    PathEngineMesh* mesh;                   // 0x00, the mesh; the job does nothing but reply while it's null
    PathEngineShape* shapes[3];             // 0x04, the agent shapes PathShapes_CreateFromRadii makes
    PathEngineContext* contexts[5];         // 0x10, [3] is the one the job hands each shape, [4] has the placed agents
    PathEngineObstacleSet* obstacleSets[5]; // 0x24, the obstacle sets the first three contexts take
};

// What an item's links points at: 48-byte entries whose connections get penalties in the context.
struct NavigationLinkView
{
    uint8_t unk00[0x20];
    int32_t connectionIndex; // 0x20
    uint32_t kind; // 0x24, its bit in an item's enabledLinkKinds
    uint8_t unk28[8];
};
struct NavigationLinkList
{
    uint32_t unk00;
    NavigationLinkView* links;    // 0x04, the entries
    NavigationLinkView* linksEnd; // 0x08, their end
};

// An object whose agent leaves the context's obstacle sets while an item runs.
struct NavigationWalk
{
    Vec4 agentPosition; // 0x00, where its agent was last moved to
    PathEngineAgent* secondAgent; // 0x10
    void* path;            // 0x14, the path its agent follows, or null
    int32_t pathFallsShort; // 0x18, set when the path stops short of where it was to go
    void* reservedAgent;   // 0x1C, another PathEngine object, let go once reservationTime runs out
    float reservationTime; // 0x20
    int32_t boundsKind;   // 0x24, how its queries are bounded: 1 around the agent, 3 around both ends, 4 by a shape
    int32_t boundsMargin; // 0x28, the margin of those bounds
    float timeSinceStep; // 0x2C, cleared with the path
    int32_t stepReachSquared; // 0x30, 250000 when made
    int32_t followsPath;      // 0x34, set once a step along the path met nothing; its entity then heads for the agent
    uint8_t unk38[8];
};
struct NavigationHolder
{
    int32_t kind; // 0x00, its kind, an avatar's params' navigationKind: 3 has walk
    NavigationSetup* setup; // 0x04, the navigation it's on
    NavigationWalk* walk;   // 0x08
    PathEngineObstacleSet* obstacleSet; // 0x0C, the obstacle set agent is added to and taken from
    PathEngineAgent* agent;             // 0x10, the agent of the kinds without walk
    int32_t shapeCentre[2]; // 0x14, the centre of the agent's shape, its z then its x
};

// The first 0x2C bytes of a type-15 job's items; ones with isDone set are skipped.
struct PathQueryBase
{
    NavigationLinkList* links; // 0x00
    int32_t kind;             // 0x04, the kind: 0 and 1 are PathFindQuery, 2 PathStepQuery
    int32_t isDone;             // 0x08, set once it has run
    int32_t* ownerIndex;            // 0x0C, where its owner keeps its index in the job's list
    PathEngineContext* context;   // 0x10
    PathEngineObstacleSet** obstacleSets;  // 0x14, 5 obstacle sets
    uint32_t ignoredSets;            // 0x18, which of obstacleSets leave the context while it runs
    uint32_t enabledLinkKinds;            // 0x1C, the kinds of link whose connections get penalty 0 meanwhile
    Navigation** ignoredNavigations;        // 0x20, the navigations whose agents leave the context while it runs
    int32_t ignoredCount;             // 0x24, ignoredNavigations's count
    PathEngineAgent* agent;   // 0x28, the agent
};

// The items of a type-15 job's two lists, 56 and 104 bytes on the Xbox.
struct PathStepQuery : PathQueryBase
{
    void* path;     // 0x2C, the path kind 2 advances the agent along
    void* result;   // 0x30, what it returned
    float distance; // 0x34
};
struct PathFindQuery : PathQueryBase
{
    void* path;            // 0x2C, the path found, or null
    int32_t target[3];     // 0x30, the position to go to, or for kind 1 to get away from
    float fleeDistance;    // 0x3C, kind 1's distance
    int32_t bounds[4];     // 0x40, the query bounds; empty ones clear them
    float timeLimit;       // 0x50, the time limit in seconds, none when not above 0
    int32_t facingZ;       // 0x54, kind 0 curves the path when curveLength is above 0
    int32_t facingX;       // 0x58
    int32_t curveLength;   // 0x5C
    float firstTurnRatio;  // 0x60
    float secondTurnRatio; // 0x64
};

// vtable 0x8211E510: PathEngine's query callback; slot 0 is the deleting destructor.
class PathQueryCallback
{
public:
    virtual ~PathQueryCallback();
    virtual int32_t DesiredCallBackFrequency() = 0;
    virtual bool Abort() = 0;
};

// vtable 0x8211E544: stops a query once timeLimit seconds have passed since startCounter.
class PathTimeLimitCallback : public PathQueryCallback
{
public:
    int32_t DesiredCallBackFrequency() override; // shares 0x828C35C8, returning callbackFrequency
    bool Abort() override;    // 0x8236EF48, PathTimeLimitCallback_TimeLimitExpired

    int32_t callbackFrequency = 5; // 0x04
    float timeLimit = 0.0f;        // 0x08
    int64_t startCounter = 0;      // 0x10, the counter when the query started
};

// An off-mesh connection a type 50 element made, 48 bytes.
struct NavigationLink
{
    Vec4 start;              // 0x00, where it starts
    Vec4 end;                // 0x10, where it ends
    int32_t connectionIndex; // 0x20, the mesh's connection index
    uint32_t kind;           // 0x24, the element's linkKind
    int32_t penalty;         // 0x28, the element's linkPenalty times 100
    uint32_t gameRef;          // 0x2C, the element's gameRef
};

// The object a type-15 job works on; it posts a type-16 job back when done, and type 17 stops it early.
struct WorldNavigation
{
    WorldNavigation* meshOwner; // 0x00, the job whose mesh (setup) and isPreprocessed WorldNavigation_AddLink uses
    InlineArray links;          // 0x04, NavigationLink entries: the off-mesh connections type 50 elements made
    GameWorld* world; // 0x18, the world, which PathMesh_Init sets
    uint32_t meshAsset; // 0x1C, the mesh asset, loaded as text; script command 1 sets it to preprocessedMeshAsset
    uint32_t shapesAsset; // 0x20, the shapes asset, "pathengine_shapes" when unset
    uint32_t preprocessedMeshAsset; // 0x24, the preprocessed mesh asset, from the world's id when unset
    NavigationSetup* setup; // 0x28
    int32_t isPreprocessed; // 0x2C, set when the mesh holds its connections already, which are then looked up
    const uint32_t* contextTable; // 0x30, the "contexttable" asset: contextCosts' five ids, for the contexts if set
    const float* contextCosts[5]; // 0x34, ten costs for each context
    const float* shapeRadii;      // 0x48, the shapes asset's three radii
    int32_t queriesDone;   // 0x4C, set by a type-16 job
    int32_t stopRequested; // 0x50, set by a type-17 job
    InlineArray findQueries; // 0x54, the PathFindQuery list World_Update posts
    InlineArray stepQueries; // 0x68, the PathStepQuery list World_Update posts
};

// A job Jobs_RunPending takes from a message's first argument; Run does the work.
class PendingJob
{
public:
    virtual ~PendingJob() = default; // the deleting destructor
    virtual void Run() = 0;

    uint32_t unk04;
    platform::Event* done; // 0x08, set once it has run
    uint32_t unk0C;
    int64_t start; // 0x10, performance counter values around Run
    int64_t end;   // 0x18
};

extern platform::BlockingQueue* g_jobQueues[kJobQueueCount]; // 0x82E1BE44
extern bool g_jobQueuesCreated;                              // 0x82E1BE5C

JobMessage* Job_PopForCurrentThread(); // 0x821DC9C8
void JobWorker_Loop();                 // 0x821E8AA0
uint32_t JobWorkerThread(void* param); // 0x823ADD80
bool Job_Execute(JobMessage* message); // 0x821C85C0, false for types it doesn't handle
void Jobs_RunPending();                // 0x823811C8
void Jobs_WaitForAcks();               // 0x821CF2F8
void WorldNavigation_RunQueries(WorldNavigation* job, PathStepQuery* items, uint32_t itemCount, PathFindQuery* items2,
                   uint32_t itemCount2); // 0x823963C8
void PathQuery_Run(PathQueryBase* item);          // 0x8236DB68
void PathFindQuery_FindPathToTarget(PathFindQuery* item); // 0x8236DCE8
void PathFindQuery_FindFleePath(PathFindQuery* item); // 0x8236DE50
struct Array;
Array* PathEngineContext_TakeOutIgnored(PathEngineContext* context, PathEngineObstacleSet** sets, uint32_t mask, Navigation* const* objects,
                int32_t count);                                  // 0x8236E0B0
void PathEngineContext_PutBackIgnored(PathEngineContext* context, Array** removed); // 0x8236E2C8

// Inlined wherever a job is posted: a zeroed message from the current thread to a queue.
JobMessage* Job_Post(uint32_t type, uint32_t queueIndex, uintptr_t object = 0);
