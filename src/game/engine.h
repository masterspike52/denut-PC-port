#pragma once

#include <atomic>
#include <cstdint>
#include <unordered_map>

#include "core/inline_array.h"
#include "core/recursive_lock.h"
#include "game/achievements.h"
#include "game/input.h"
#include "game/presence.h"

struct Array;
struct BlockPool;
struct Camera;
struct DrawContext;
struct NotifyNode;
struct RingQueue;
struct StreamedTexture;

// Engine_Init (0x82284968) sets all of these; several parts of the game share them.

extern uint8_t g_isNetworkUp;
extern DrawContext* g_drawContexts[3];
extern int32_t g_consoleLockOwner;
extern int32_t g_consoleLockRecursion;
extern int32_t g_consoleLockEvent;
extern int32_t g_consoleLockWaiters;
extern uint32_t g_randomSeed; // low 32 bits of the system time at boot

// A 1 KB block from heap 2; g_engineBlockCursor starts at its base and g_engineBlockLimit is 0x380 in.
extern uint8_t* g_engineBlock;
extern uint8_t* g_engineBlockLimit;
extern uint8_t* g_engineBlockCursor;
extern int32_t dword_82DE981C;

extern char g_consolePrefix[255]; // made empty by Engine_Init
extern NotifyNode* g_storageNotifyNode; // channel 0, notification 11, Storage_OnDevicesChanged
extern uint8_t g_checksNewStorage[4];
extern int32_t g_storageMessageBoxIds[4];
extern int32_t g_dlcCorruptMessageBoxId;
extern uint8_t g_storageBoxState;
extern int32_t g_loadedDlcCount;

// Streamed textures: an stdext::hash_map at 0x82E1B700, plus a cursor that walks it a few per frame.
extern RecursiveLock g_streamedTextureLock; // ModelAsset_DisableTopMips holds it
extern RecursiveLock g_texturePaintLock;    // the texture paint threads hold it
extern std::unordered_map<uint32_t, StreamedTexture*> g_streamedTextures;
extern std::unordered_map<uint32_t, StreamedTexture*>::iterator g_streamedTextureCursor;
extern uint8_t g_hasTextureCursor; // set once g_streamedTextureCursor has been reset to the start
extern BlockPool* g_streamedTexturePool; // 1024 blocks of 76 bytes
struct WorldGridNode;
extern WorldGridNode** g_viewportGridCells[2]; // per viewport, the world grid cell its camera was last in
extern WorldGridNode** g_leftGridCell;         // the cell a viewport just left, to release next update
// One entry of g_textureReleaseQueue, 8 bytes on the Xbox: a texture StreamedTexture_QueueTopRelease queued.
struct StreamedTextureRequest
{
    StreamedTexture* texture; // 0x00
    uint8_t releaseFlush;     // 0x04, g_textureFlushCount + 4 when queued
};
extern RingQueue* g_textureReleaseQueue; // StreamedTextureRequest entries
extern uint8_t g_textureFlushCount;
extern std::atomic<int32_t> g_textureLoadsInFlight; // texture loads in flight
extern std::atomic<int32_t> g_texturePaintThreads;  // texture paint threads running

extern void* g_hologramLinesTexture; // the "hologramLines" asset


// One per controller, 400 bytes.
struct ControllerPad // 0x82E0B158
{
    int32_t index;
    struct
    {
        float deadZone; // 0x00, the dead zone's size, 0.2 by default; Pad_UpdateStick resets it to 0.2
        float centreX;  // 0x04, the dead zone's centre, where the stick rested for 0.3 seconds
        float centreY;  // 0x08
        float lastX;    // 0x0C, the last raw position
        float lastY;    // 0x10
        float restTime; // 0x14, how long the stick has rested at lastX
    } sticks[2]; // 0x04, the left and right sticks
    PadState padState; // 0x34
};
static_assert(sizeof(ControllerPad) == 400);

constexpr int kPadCount = 4;

extern uint32_t g_connectedPads; // 0x82E0B14C, bit n set while controller n is connected
extern int32_t dword_82E0B150;
extern int32_t dword_82E0B154;
extern ControllerPad* g_controllerPads[kPadCount];

// A viewport's cameras, linked through Camera::next from first.
struct CameraList
{
    Camera* previous; // 0x00
    Camera* first;    // 0x04
};
extern CameraList g_viewportCameraLists[2];
extern Camera* g_viewportCameras[2]; // one per viewport; Audio_Update reads their flags
extern uint8_t g_isViewportUsed[2];
struct CameraEffectLink;
extern CameraEffectLink g_cameraEffects; // the camera effect list's head; its next (0x82DE97D0) is the first
extern int32_t g_screenDrawDepth;
extern float flt_82DF0B08; // 2.0 by default
extern int32_t dword_82DF0B0C;
extern Array* dword_82DF0B10; // 32-byte elements
extern uint32_t dword_82E185FC;

// An achievement Player_AwardAchievement queued for Achievements_Write.
struct AchievementQueueEntry
{
    uint64_t xuid;        // the profile's xuid
    uint32_t achievement;
    uint32_t used;        // 0x0C
};

// One pad's achievement queue, 1000 bytes on the Xbox. Engine_Init clears the first 0x3E0 bytes.
struct AchievementQueue
{
    AchievementQueueEntry entries[60];
    XOverlapped overlapped; // 0x3C0, the write in flight
    int32_t isWriting; // 0x3DC, Player_AwardAchievement calls Achievements_Write only while it's clear
    uint32_t writingPad;         // 0x3E0, the XUSER_ACHIEVEMENT being written: the pad
    uint32_t writingAchievement; // 0x3E4, and the achievement
};
extern AchievementQueue g_achievementQueues[4];
extern PresenceRecord g_presenceRecords[4];

extern int32_t g_firstMessageBoxId;
extern int32_t g_secondMessageBoxId;
extern int32_t g_thirdMessageBoxId;

void Engine_Init(); // 0x82284968
