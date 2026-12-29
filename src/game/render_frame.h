#pragma once

#include <cstdint>
#include <unordered_map>

#include "core/block_pool.h"
#include "core/jobs.h"
#include "core/math.h"
#include "core/recursive_lock.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/render_spatial.h"

struct D3DDevice;
struct GameWorld;
class Occlusion;
struct WorldDrawList;
struct UIScene;

// A job for a renderer worker; Jobs_RunPending times its Run and sets done.
class WorkerTask : public PendingJob
{
public:
    WorkerTask();           // 0x8237C848
    ~WorkerTask() override; // 0x8237C910

    double runTime = 0.0; // 0x20, Run's time in microseconds, set by WorkerTask_Wait
};
class RendererPass; // 0x8211E674, a renderer pass, in game/render_passes.h

// A renderer worker: the job queue its tasks go to and the tasks it alternates between.
struct RendererWorker
{
    uint32_t jobQueue;            // 0x00, the job queue
    WorkerTask* firstTasks[2];    // 0x04, posted alternately
    WorkerTask* followUpTasks[2]; // 0x0C, posted after the buffer task, with the same index
    int32_t lastPosted;           // 0x14, the index posted last, -1 before the first
    int32_t postedBefore;         // 0x18, the one before
};

// One viewport's view in a renderer buffer, 512 bytes on the Xbox.
struct RendererViewFrame
{
    Vec4 eye;                        // 0x00, the main camera's position, or zero
    Matrix44 view;                   // 0x10, the view
    Matrix44 projection;             // 0x50, the projection
    Matrix44 firstBiasedProjection;  // 0x90, the projection times the first bias
    Matrix44 secondBiasedProjection; // 0xD0, times the second
    Vec4 biasedPlane;                // 0x110, plane 3 of the view times firstBiasedProjection
    float fieldOfView;               // 0x120, the field of view in degrees
    float aspect;                    // 0x124, the aspect ratio
    float nearPlane;                 // 0x128, the near distance
    float farPlane;                  // 0x12C, the far distance
    int32_t isStarted;               // 0x130, the viewport has a camera, and its tasks are started
    D3DViewport viewport; // 0x134
    Frustum frustum;      // 0x14C, the view's frustum with the plane distances negated
    uint8_t unk1F4[0xC];
};

// One of a viewport's three shadow cascades, 0x150 bytes on the Xbox.
struct ShadowCascade
{
    Matrix44 view;        // 0x00, the light's view
    Matrix44 projection;  // 0x40, its projection
    Vec4 eye;             // 0x80, the light's eye: view's inverse's last row
    float unk90;          // 0x90, 1
    float startDistance;  // 0x94, how far from the camera it starts
    float shadowConstant; // 0x98, the world's shadowBiases entry for it
    Frustum frustum; // 0x9C, the light's frustum
    uint8_t unk144[0xC];
};

// 0xC60 in a renderer buffer: the shadow tile drawn this frame.
struct ShadowTile
{
    Matrix44 view;       // 0x00, the light's view
    Matrix44 projection; // 0x40, the tile's projection
    int32_t isDrawn;     // 0x80, a tile is drawn
    int32_t isRefresh;   // 0x84, it is one of the 16 the world's drawsShadowTiles refreshes
    int32_t column;      // 0x88, its column
    int32_t row;         // 0x8C, its row
    int32_t mapX;        // 0x90, its x in a 2048-square map
    int32_t mapY;        // 0x94, its y
    Frustum frustum; // 0x98, its frustum
};

// 0xE00 in a renderer buffer, per local player slot: what the player rides or follows.
struct RendererPlayer
{
    Vec4 point;            // 0x00, its point in world space
    float radius;          // 0x10, its scaled radius, 0.1 without one
    float speed;           // 0x14, its ground speed, or 3 while the script replays
    float rideSize;        // 0x18, a ride's scaled capsuleRadius, else 0
    uint8_t isMultiplayer; // 0x1C, g_isOnline
    uint8_t unk1D[3];
};

// 0xE68 in a renderer buffer, 20 bytes per viewport; RendererStatsTask fills it per worker.
struct RendererWorkerStats
{
    int32_t splitsView; // 0x00, g_notDrawingMovie
    uint32_t indicesDrawn;   // 0x04, the worker's draw context's
    uint32_t drawCalls;      // 0x08, its drawCallCount; over 7000 sets the renderer's isOverloaded
    uint32_t poolBytesUsed;  // 0x0C, the worker pool's bytes handed out
    uint32_t poolBytesTotal; // 0x10, the bytes in its blocks
};

// A light the shaders get, 48 bytes.
struct ShaderLight
{
    float position[3];     // 0x00, where it is
    float inverseRange;    // 0x0C, one over its falloff range
    float colour[3];       // 0x10, its colour
    float radiusOverRange; // 0x1C, its radius over the range
    float direction[3];    // 0x20, its direction
    float coneCosine;      // 0x2C, its cone's cosine, -2 for a point light
};
// A light the buffer hands the renderer, 52 bytes: its handle, then the light.
struct ChangedLight
{
    int32_t handle; // 0x00, its handle
    ShaderLight light; // 0x04
};

// 0x04 in a renderer buffer: the lights that changed and the handles the renderer's list holds.
struct RendererLightChanges
{
    int32_t* knownHandles;       // 0x00, the handles
    int32_t* handlesEnd;         // 0x04, their end
    int32_t* handlesCapacityEnd; // 0x08, the end of their storage
    int32_t handleGrowth;        // 0x0C, how many it grows by
    int32_t handleCount;         // 0x10, how many
    ChangedLight* changedLights;     // 0x14, the lights
    ChangedLight* lightsEnd;         // 0x18, their end
    ChangedLight* lightsCapacityEnd; // 0x1C, the end of their storage
    int32_t lightGrowth; // 0x20, how many it grows by
    int32_t lightCount;  // 0x24, how many
};

struct PictureMotion;

// One of a renderer's two buffers. Offsets in comments are the Xbox's.
struct RendererFrameBuffer
{
    GameWorld* world; // 0x00, the world
    RendererLightChanges lightChanges; // 0x04
    int32_t cameraCount; // 0x2C, how many viewports have a camera
    RendererViewFrame views[2]; // 0x30, per viewport
    Vec4 ambientColour;        // 0x430, g_environmentConstants's, as the four after it
    Vec4 lightDirection;       // 0x440
    Vec4 lightColour;          // 0x450
    Vec4 secondLightDirection; // 0x460
    Vec4 secondLightColour;    // 0x470
    ShadowCascade cascades[2][3]; // 0x480, per viewport
    ShadowTile shadowTile; // 0xC60
    Vec4 mirrorPoints[2]; // 0xDA0, per viewport: the camera's lookAt, at the water's height when over water
    Vec4 avatarLow;       // 0xDC0, the avatar's box min, or -1000s
    Vec4 avatarHigh;      // 0xDD0, its max, or 1000s
    Vec4 avatarCentre;    // 0xDE0, the avatar's sphereCentre in world space, or zero
    float avatarRadius;   // 0xDF0, its scaled radius, or 1000: how far the light's eye stands back
    uint8_t unkDF4[0xC];
    RendererPlayer players[2]; // 0xE00, per local player slot
    float drawScale;       // 0xE40, 26
    int32_t boneSlot;      // 0xE44, the world's frameIndex
    int32_t drawListIndex; // 0xE48, the world's bufferIndex
    float time;            // 0xE4C, the world clock's renderTime
    float bloomSettings[5]; // 0xE50, the environment record's bloomValues
    float bloomTint;   // 0xE64, its bloomTint
    RendererWorkerStats workerStats[2]; // 0xE68, per viewport
    PictureMotion* motion; // port only
};

// The renderer's copy of a light: the light, then the grid cells it reaches.
struct RendererLight
{
    ShaderLight light;     // 0x00
    RenderIntVector cells; // 0x30, the cells, ended by -1
};

// A node of the renderer's 0x1D8 skip list, kept in handle order.
struct RendererLightNode
{
    int32_t handle; // 0x00, the light's handle
    RendererLight light;                // 0x04
    RendererLightNode* nextAtLevel[17]; // 0x48, the next at each level
};

// A grid cell's lights, six at most.
struct LightGridCell
{
    RendererLight* lights[6]; // 0x00
    uint32_t lightCount;      // 0x18, how many
};

// 0x1D8 in a renderer: a lock, the lights of each grid cell and a skip list of the lights by handle.
struct RendererLights
{
    RecursiveLock lock; // 0x00
    // 0x10, by grid cell; the Xbox's is a 0x48-byte stdext::hash_map.
    std::unordered_map<int32_t, LightGridCell> cells; // 0x10
    int32_t topLevel;                                 // 0x58, the skip list's top level
    int32_t lightCount;                               // 0x5C, its light count
    RendererLightNode head;  // 0x60, its head
    BlockPool* nodePool; // 0xEC, the nodes the skip list takes new ones from and gives them back to
};

struct WorldDrawEntry; // a draw-list entry, in game/worlds.h

// 28 bytes on the Xbox: one per draw-list entry and viewport.
struct RendererDrawItem
{
    WorldDrawEntry* entry; // 0x00, the draw-list entry
    int32_t isInFirstCascade;  // 0x04, it is seen in shadow cascade 0
    int32_t isInSecondCascade; // 0x08, in cascade 1
    int32_t isInView;          // 0x0C, in the view
    int32_t isInShadowTile;    // 0x10, in the shadow tile
    uint16_t sortKey; // 0x14, the sort key
    bool isForRays; // port only: RayTracing_MarkItems's
    uint8_t unk17;
    int32_t gridCell; // 0x18, its grid cell
};

// A shadow ball, 192 bytes on the Xbox: its cube's two matrices and the pixel constants it is drawn with.
struct RenderShadowBall
{
    Matrix44 worldViewTransposed;     // 0x00, vertex constants 4 to 7
    Matrix44 worldViewProjTransposed; // 0x40, vertex constants 0 to 3
    Vec4 viewCentre;                  // 0x80, pixel constant 2
    Vec4 firstPixelShares;            // 0x90, pixel constant 8
    Vec4 secondPixelShares;           // 0xA0, pixel constant 9
    float radiusOverFade;             // 0xB0, pixel constant 3's x
    uint8_t unkB4[0xC];
};
// 0x20 in a renderer, one per buffer: up to 32 shadow balls per viewport.
struct RendererShadowBalls
{
    RenderShadowBall balls[2][32]; // 0x00
    int32_t ballCounts[2];         // 0x3000, per viewport: how many
};

// 0x18 in a renderer, one per buffer.
struct RendererDrawItems
{
    WorldDrawList* drawList; // 0x00, the world's current draw list
    uint32_t capacity;       // 0x04
    int32_t itemCounts[2];                         // 0x08, per viewport: the item count
    RendererDrawItem* items[2];       // 0x10, per viewport: the items
    RendererDrawItem* sortBuffers[2]; // 0x18, per viewport: as many again, for the sort
    bool hasRays; // port only: RayTracing_IsOn's
};

struct D3DSurface;
struct D3DTexture;

// 0x28 in a renderer, one per buffer: two EDRAM surfaces per started viewport, and textures over g_shadowMapTextures.
struct RendererTargets
{
    uint32_t bufferIndex;        // 0x00
    int32_t startedCount;        // 0x04, how many viewports were started
    uint8_t startedViewports[2]; // 0x08, which ones
    uint8_t unk0A[2];
    D3DSurface* shadowSurfaces[2][2]; // 0x0C, per viewport: 1024 and 768 square for one viewport, 512 for two
    D3DTexture* shadowTextures[2][2]; // 0x1C, per viewport: headers over the same sizes, Mem_Alloc'd
};

// 0xBA4 in a world: two buffers of worker tasks per viewport. Offsets in comments are the Xbox's.
struct WorldRenderer
{
    GameWorld* world; // 0x00, the world
    uint32_t holdsDevices; // 0x04, set while the main thread holds the worker devices
    int32_t filledBuffer; // 0x08, the buffer being filled
    int32_t drawnBuffer;  // 0x0C, the buffer being drawn, or -1 before the first frame
    RendererFrameBuffer* buffers[2];     // 0x10, per buffer
    RendererDrawItems* drawItems[2];     // 0x18, per buffer
    RendererShadowBalls* shadowBalls[2]; // 0x20, per buffer: the shadow balls
    RendererTargets* targets[2];         // 0x28, per buffer
    RenderSpatial* spatials[2];          // 0x30, per viewport
    RendererWorker* workers[2];         // 0x38, the two workers
    RendererPass* sortPasses[2][2];     // 0x40, per viewport and buffer
    RendererPass* mapPasses[5][2][2];   // 0x50, per pass, viewport and buffer
    RendererPass* itemPasses[2][3][2];  // 0xA0, per viewport, pass and buffer
    RendererPass* scenePasses[4][2][2]; // 0xD0, per pass, viewport and buffer
    WorkerTask* syncTasks[3][2][2][2];  // 0x110, per pass, viewport, item and buffer
    RendererPass* worldPasses[6][2][2]; // 0x170, per pass, viewport and buffer
    int32_t hasTasks[2];                // 0x1D0, per viewport: its tasks exist
    RendererLights lights;              // 0x1D8
    WorkerTask* statsTasks[2][2];       // 0x2C8, per worker and buffer
    int32_t isOverloaded;               // 0x2D8
    Occlusion* occlusion[2];            // port only, per viewport
};

extern void (*g_afterRenderHook)(GameWorld* world); // after Game_RenderFrame_helper; nothing sets it
extern D3DDevice* g_workerDevices[2]; // the workers' devices, made by RenderTargetsUser_Init
// Port only: how many times the sizes below the shadow maps have. The passes' own numbers are the Xbox's.
extern uint32_t g_shadowScale;
extern D3DTexture* g_shadowMapTextures[2]; // 1024-square textures RenderTargetsUser_Init makes
extern D3DTexture* g_reflectionTexture;    // the picture's size / reflectionShare; the water reads it
// The other targets RenderTargetsUser_Init makes.
extern D3DSurface* g_shadowTileTarget;       // 512 square
extern D3DTexture* g_farShadowMap;           // 2048 square, sampler 15 for cascade 2
extern D3DTexture* g_shadowTileTexture;      // a 512-square header over g_shadowMapTextures[0]'s memory
extern D3DSurface* g_shadowTileCopyTarget;   // 512 square
extern D3DTexture* g_rotationNoiseTexture;   // 32 square, filled by RotationNoise_Fill
extern D3DSurface* g_reflectionColourTarget; // the reflection's colour target
extern D3DSurface* g_reflectionDepthTarget;  // its depth target
extern D3DTexture* dword_82E199E4;           // 64 square
extern D3DSurface* dword_82E199E8;           // 256 square
extern D3DSurface* dword_82E199EC;           // 256 square, in the shadow format
extern int32_t g_renderTargetUsers;          // how many render target sets use them; the last one out frees them
void Game_util_82267458(RendererTargets* targets, const uint8_t* started); // 0x82267458
// Makes the shared devices, pools, draw contexts and targets the first time, and counts the user.
RendererTargets* RenderTargetsUser_Init(RendererTargets* targets, uint32_t index); // 0x8237BF58
void RenderTargetsUser_Destroy(RendererTargets* targets); // 0x8237C3B8
// Port only, between frames: waits until no worker records anything that uses the targets.
void RenderTargets_WaitForWorkers();
// Port only, between frames: remakes the shadow and reflection targets when the options want other sizes.
void RenderTargets_FollowOptions();
// Fills g_rotationNoiseTexture with random unit vectors, as 16-bit (cos + 1) / 2 and (sin + 1) / 2.
void RotationNoise_Fill(); // 0x8237C6B8
// Builds the renderer in place for the world, then hands the devices to the workers.
WorldRenderer* WorldRenderer_Init(WorldRenderer* renderer, GameWorld* world); // 0x82379860
void WorldRenderer_Destroy(WorldRenderer* renderer); // 0x82379CD0

// The fading overlay the jiggy bank helper (0x8241F838) sets up for one frame.
struct TextureRecord;
extern int32_t g_drawsOverlay;      // set for one frame
extern TextureRecord* g_overlayTexture; // the overlay texture
extern float g_overlayAlpha;           // its alpha
extern float g_overlayHigh[2];
extern float g_overlayLow[2];      // [0] is the viewport's x; [0] of 8230 less it is its width
void Game_RenderFrame_helper_82284400(); // 0x82284400
extern int32_t g_billboardCount; // cleared each frame for the active world

extern void (*g_afterWorldRenderHook)(GameWorld* world); // after each Game_RenderFrame_helper_822416D8; nothing sets it
// The world's five draw passes over the shown viewports, with the tone mapping after pass 0, then the bars outside
// the aspect-fitted viewport.
void Game_RenderFrame_helper_82283918(); // 0x82283918
// The current world's pass for the viewport; with no world, pass 4 draws the front end unless loading.
void Game_RenderFrame_helper_822416D8(int32_t pass, int32_t viewport); // 0x822416D8
// The viewport is on and its camera is set up for the world.
bool Game_shared_8223B520(GameWorld* world, int32_t viewport); // 0x8223B520
// Clears the bars outside the aspect-fitted viewport when the aspects differ.
void Game_RenderFrame_helper_82208D10(); // 0x82208D10

// The world's draw passes, in game/world_passes.cpp.
struct WorldLink;
struct RenderFrameMessage;
struct WorldObjectHolder;
struct QueuedQuads;
struct D3DViewport;
struct PhotoMode;
void Game_RenderFrame_helper_822412B8(GameWorld* world, int32_t pass, int32_t viewport);   // 0x822412B8
void Game_RenderFrame_helper_821D4008(WorldLink* list, const RenderFrameMessage* message); // 0x821D4008
void Game_RenderFrame_helper_822595A0(GameWorld* world, int32_t viewport);              // 0x822595A0
void Game_RenderFrame_helper_8238AF50(WorldObjectHolder* holder, const RenderFrameMessage* message, int32_t index,
                                      const D3DViewport* viewport);                             // 0x8238AF50
struct WorldObjectBucketRange
{
    int32_t firstBucket; // 0x00, the first bucket
    int32_t endBucket;   // 0x04, past the last
    int32_t nextGroup;   // 0x08, the next group
};
extern const WorldObjectBucketRange kWorldObjectBucketRanges[5]; // 0x821072B0
void Group8238AE50(WorldObjectHolder* holder, int32_t group, const RenderFrameMessage* message, int32_t index,
                   const D3DViewport* viewport); // 0x8238AE50
void Game_RenderFrame_helper_8226D1E0(GameWorld* world);                                 // 0x8226D1E0
void Game_RenderFrame_helper_821BAF40(GameWorld* world, int32_t viewport);              // 0x821BAF40
PhotoMode* Game_RenderFrame_helper_821BE100(GameWorld* world); // 0x821BE100
void Game_RenderFrame_helper_821BDDB0(GameWorld* world);       // 0x821BDDB0
struct InstancedBodySet;
void Game_RenderFrame_helper_821DC530(GameWorld* world, int32_t viewport);              // 0x821DC530
void Game_RenderFrame_helper_822F9FD0(InstancedBodySet* set);                               // 0x822F9FD0
struct WorldPartFF0;
void WorldPartFF0_Init(GameWorld* world, WorldPartFF0* wind);                            // 0x82332180
void Game_RenderFrame_helper_821BC280(GameWorld* world, int32_t viewport); // 0x821BC280
void Game_RenderFrame_helper_821FE748(GameWorld* world, int32_t viewport); // 0x821FE748
struct WorldPartE40;
void WorldPartE40_Init(WorldPartE40* rain);                                                      // 0x8232D688
void Game_RenderFrame_helper_821BB6D0(GameWorld* world, int32_t viewport, float time); // 0x821BB6D0
// The watermark's characters; Game_RenderFrame_helper_821BA5A8 draws it once while the first is set. Nothing
// writes them, nor g_watermarkLastCharacter and g_bannerText.
extern char g_watermarkText[128];
void Game_RenderFrame_helper_821BA5A8();                   // 0x821BA5A8
void Game_RenderFrame_helper_821C9A40(QueuedQuads* quads); // 0x821C9A40
void Game_RenderFrame_helper_822DE458(const TextureRecord* texture, const float* position, const float* scale,
                                      float angle, uint32_t color, uint8_t frame); // 0x822DE458
void Game_RenderFrame_helper_822E01D0(uint32_t color, const Matrix44* transform); // 0x822E01D0
// Nested 2D begin and end; g_screenDrawDepth counts the depth.
void Game_shared_82253470(); // 0x82253470
void Game_shared();          // 0x821BA520
void Game_shared_helper();   // 0x821CF088, plain textured shaders with rasterMode's low bits and depthEnabled cleared
void Game_shared_helper_822BC298(); // 0x822BC298, pixel-space projection, once until g_hasPixelProjection is cleared
void Game_shared_821D6F28(int32_t pass, bool resolve);              // 0x821D6F28
void Game_shared_helper_823ADEF8(); // 0x823ADEF8, draws the resolved front end back over the frame through lines
void Game_RenderFrame_helper_8224F2F8(GameWorld* world);    // 0x8224F2F8
// Runs the viewport's recorded commands for worldPasses 3 and 4, after Game_util_821EFD38(0, 40, 88).
void Game_RenderFrame_helper_821D4938(WorldRenderer* renderer, int32_t viewport); // 0x821D4938
void Game_RenderFrame_helper_822533B0(WorldRenderer* renderer, int32_t viewport); // 0x822533B0
void Game_RenderFrame_helper_82243DE0(GameWorld* world, int32_t viewport);        // 0x82243DE0
void Game_RenderFrame_helper_823912A8(GameWorld* world);                          // 0x823912A8
void Game_RenderFrame_helper_822670B8(int32_t viewport);                          // 0x822670B8
struct GhostBlocksEffect;
void FxGhostBlocks_Init(GhostBlocksEffect* blocks);                        // 0x8231ECD8
void Game_RenderFrame_helper_821BB3F0(GameWorld* world, int32_t viewport); // 0x821BB3F0
struct Entity;
void Game_shared_82319720(GameWorld* world, Entity* avatar); // 0x82319720
void Game_RenderFrame_helper_82268A30(PhotoMode* photo);     // 0x82268A30
struct ChameleonEffect;
void WorldPartE7C_Init(ChameleonEffect* part);                             // 0x822FF8A0
void Game_RenderFrame_helper_8226D990(GameWorld* world, int32_t viewport); // 0x8226D990
struct FxMotionBlur;
void FxMotionBlur_Init(FxMotionBlur* blur);                                // 0x82323D08
void Game_RenderFrame_helper_8226D308(GameWorld* world, int32_t viewport); // 0x8226D308

void Game_RenderFrame();                                             // 0x821F1460
// Port only: waits for the loading screen's wall to be in, then draws the world behind it until none of its draws wait
// for a shader or a pipeline.
void Game_PrepareWorld();
void Game_RenderFrame_callback_823B8128(void* entry, void* context); // 0x823B8128
void Game_RenderFrame_helper();                                      // 0x821B8920
void WorkerTask_Wait(WorkerTask* task);                              // 0x821F3A98
void WorkerTask_Post(RendererWorker* worker, WorkerTask* task); // 0x8220F578
void Game_RenderFrame_helper_82227550(GameWorld* world);        // 0x82227550
void Game_RenderFrame_helper_821CE958(WorldRenderer* renderer); // 0x821CE958
void Game_RenderFrame_helper_821D4878(WorldRenderer* renderer, int32_t viewport); // 0x821D4878
void Game_shared_82244160(WorldRenderer* renderer);                // 0x82244160
void Game_shared_helper_822313A0(WorldRenderer* renderer, int32_t viewport); // 0x822313A0
void Game_util_8226DF08(WorldRenderer* renderer, int32_t viewport); // 0x8226DF08
void Game_RenderFrame_helper_8237A0E8(WorldRenderer* renderer);    // 0x8237A0E8
struct RenderCommandBuffer;
void Game_RenderFrame_helper_8237A270(RenderCommandBuffer* const* commands); // 0x8237A270
void Game_RenderFrame_callback_helper(UIScene* scene);                     // 0x8224CF70
// Pass 0's scene draws, in game/render_frame.cpp.
extern int32_t g_drawsVolumeClouds; // 1; VolumeClouds_Render (0x82330D70) reads it too, nothing writes it
void Game_RenderFrame_helper_821EEE28(WorldRenderer* renderer, int32_t viewport); // 0x821EEE28
void Game_RenderFrame_helper_823946F8(GameWorld* world, int32_t viewport);        // 0x823946F8
void Game_RenderFrame_helper_82394AD8(GameWorld* world, int32_t viewport);        // 0x82394AD8
void Game_RenderFrame_helper_821F3940(GameWorld* world, int32_t viewport);        // 0x821F3940
void WorldRenderer_DevicesFromWorkers(WorldRenderer* renderer); // 0x82379F60
void WorldRenderer_DevicesToWorkers(WorldRenderer* renderer);   // 0x8237A050

// The buffer's views, shadow cascades, tile and lights for the frame, in game/render_buffer.cpp.
void Game_RenderFrame_helper_821CECD0(RendererFrameBuffer* buffer, GameWorld* world,
                                      RendererLights* lights); // 0x821CECD0
void Game_RenderFrame_helper_821E0BE8(RendererFrameBuffer* buffer); // 0x821E0BE8
void Game_RenderFrame_helper_821C7908(RendererFrameBuffer* buffer); // 0x821C7908
void Game_RenderFrame_helper_822479D8(RendererFrameBuffer* buffer, int32_t viewport); // 0x822479D8
void Game_RenderFrame_helper_821CEB30(RendererFrameBuffer* buffer); // 0x821CEB30
void Game_RenderFrame_helper_821D37E8(RendererFrameBuffer* buffer); // 0x821D37E8
void Game_RenderFrame_helper_8237A4A8(RendererLightChanges* lists, GameWorld* world,
                                      RendererLights* lights); // 0x8237A4A8
ChangedLight* RenderVector_PushBack52(RendererLightChanges* lists); // 0x8237BAC0
Matrix44 Game_shared_823ACF20(float distance, const Vec4& direction); // 0x823ACF20, the light's view
Matrix44 Game_RenderFrame_helper_823AD268(const Matrix44& view, const Vec4& min, const Vec4& max); // 0x823AD268
void Game_shared_82200118(const Matrix44& view, float fov, float aspect, float distance, float nearZ, float farZ,
                          const Vec4& direction, const Vec4& min, const Vec4& max, Matrix44* outView,
                          Matrix44* outProjection); // 0x82200118
void Game_shared_823AD928(const Matrix44& inverseView, const Matrix44& lightView, float fov, float aspect, float nearZ,
                          float farZ, Vec4* points); // 0x823AD928, ten frustum points in light space
Matrix44 Game_shared_helper_823ACFA8(const Matrix44& inverseView, const Matrix44& lightView, float fov, float aspect,
                                     float nearZ, float farZ, const Vec4& min, const Vec4& max); // 0x823ACFA8
void Game_RenderFrame_helper_823ACE40(int32_t column, int32_t row, Matrix44* outView, Matrix44* outProjection,
                                      float distance, const Vec4& direction, const Vec4& min,
                                      const Vec4& max); // 0x823ACE40
Matrix44 Game_RenderFrame_helper_823AD3A0(int32_t column, int32_t row, const Matrix44& lightView, const Vec4& min,
                                          const Vec4& max); // 0x823AD3A0
void Game_RenderFrame_helper_822519E0(const Matrix44& view, float fov, float aspect, float distance, float farZ,
                                      const Vec4& direction, const Vec4& min, const Vec4& max, Matrix44* outView,
                                      Matrix44* outProjection, int32_t* outX, int32_t* outY); // 0x822519E0
Matrix44 Game_RenderFrame_helper_823AD560(const Matrix44& inverseView, const Matrix44& lightView, float fov,
                                          float aspect, float farZ, const Vec4& min, const Vec4& max, int32_t* outX,
                                          int32_t* outY); // 0x823AD560
