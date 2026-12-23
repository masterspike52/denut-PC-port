#pragma once

#include <cstdint>
#include <deque>
#include <list>

#include "core/math.h"
#include "game/avatar_net_objects.h"
#include "game/multiplayer.h"
#include "game/net_object_links.h"
#include "game/worlds.h"

extern int32_t g_replaySavingScene;   // a scene id ReplaySaving_Update closes, -1 for none; nothing else sets it
extern float g_replaySavingSceneTime; // when it opened
extern int32_t g_replaySavingDone;
extern int32_t g_replaySavingSucceeded; // 1; while clear the close shows the saving failed message
extern float g_timeoutScale;            // ReplaySaving_Update sets it back to 1
extern float g_lastProjectileTurnTime;  // Time_SinceStartup when g_localProjectileNetObjs last turned
extern float g_netObjSpan;              // the span of the net objects' positions

// What ReplaySaving_Update_helper_8226FDB0 hands back: the box around the net objects' positions.
struct NetObjBounds
{
    Vec4 minimum;       // 0x00, the min
    Vec4 maximum;       // 0x10, the max
    bool isSet = false; // 0x20, set once it has a position
};
NetObjBounds ReplaySaving_Update_helper_8226FDB0(NetObjMap::iterator first, NetObjMap::iterator last,
                                                   NetObjBounds bounds); // 0x8226FDB0
void ReplaySaving_Update(); // 0x821C7AC8
// Keeps a name scene per local player slot over each entity in g_playerSights, with its player's voice icon.
void ReplaySaving_Update_helper_8226CCE0(); // 0x8226CCE0

// One frame a replay entry keeps, 112 bytes on the Xbox.
struct RewindRecord
{
    Vec4 position;       // 0x00, the ride's position
    Vec4 rotation;       // 0x10, its rotation
    Vec4 velocity;       // 0x20, its velocity
    Vec4 turnRate;       // 0x30, its turn rate
    Vec4 cameraPosition; // 0x40, the player's camera position
    Vec4 cameraRotation; // 0x50, its orientation
    uint32_t flags = 0;  // 0x60, the entry's nextFlags then
    uint8_t unk64[0xC] = {};
};
// 3376 bytes on the Xbox: up to 30 records.
struct RewindChunk
{
    uint32_t recordCount = 0; // 0x00, how many
    RewindRecord records[30]; // 0x10
};

// 224 bytes on the Xbox: Common_util_82261A88's entries. The port keeps the Xbox's list at 0x0C as a std::list.
struct ReplayPlayerStreams;
struct PlayerRewind
{
    // 0x824DC8F8 is its constructor.

    ReplayPlayerStreams* list = nullptr; // 0x00, its list
    uint32_t maxChunks = 0;              // 0x04, the most chunks chunks keeps
    uint8_t isActive = 0;                // 0x08, set while it records or plays back
    uint8_t isPlaying = 0;               // 0x09, set while it plays back
    std::list<RewindChunk> chunks;       // 0x0C
    RewindRecord lastPlayed;    // 0x30, the record played last
    uint32_t framesPlayed = 0;  // 0xA0, frames played back
    uint32_t speed = 0;         // 0xA4, the speed: 0 half, 1 normal, 2 one and a half, 3 double
    uint32_t nextFlags = 0;     // 0xA8, flags the next record keeps; Group8221A350_824DC9C0 sets 1
    uint32_t playedFlags = 0;   // 0xAC, the last played record's flags; objective kind 1 takes 1 back off
    uint8_t soundPlays = 0;     // 0xB0, set while sound plays
    AudioEmitterHandle sound{}; // 0xB4
    NetObjLink rideLink;     // 0xC0, in the ride's net object's list
    NetObjLink playerLink;   // 0xCC, in the player's net object's list
    uint32_t playerSlot = 0; // 0xD8, the player slot it's for
};
struct ReplayPlayerStreams
{
    uint32_t playbackCue = 0; // 0x00, g_audioSettings's
    PlayerRewind entries[4];  // 0x10
};

struct Entity;
ReplayPlayerStreams* Common_util_82261A88(); // 0x82261A88
void banjoactor_util_824DC028(PlayerRewind* entry); // 0x824DC028, empties the entry and clears isActive
// Sets 1 in nextFlags on the entry for the entity's player, when the entity is local and the entry's isPlaying clear.
void Group8221A350_824DC9C0(ReplayPlayerStreams* list, Entity* entity); // 0x824DC9C0
// Sets the flags in nextFlags on every entry recording the vehicle.
void vehicleBlockStickyBall_util_824DCA88(ReplayPlayerStreams* list, const Entity* vehicle, uint32_t flags); // 0x824DCA88
bool ReplaySaving_util_824DC0C8(MultiplayerObject* player, MultiplayerObject* ride); // 0x824DC0C8, both local
uint32_t Common_util_824DC870(const PlayerRewind* entry); // 0x824DC870, the records it keeps
RewindRecord ReplaySaving_Update_helper_824DC520(PlayerRewind* entry); // 0x824DC520, the last off
RewindRecord ReplaySaving_Update_helper_824DC5F8(const RewindRecord& a,
                                                            const RewindRecord& b); // 0x824DC5F8
void ReplaySaving_util_824DC340(PlayerRewind* entry);          // 0x824DC340
void WorldHook4_shared_helper_824DC180(PlayerRewind* entry);   // 0x824DC180, starts the playback
void UsesStr_rewind_speed(PlayerRewind* entry);                // 0x824DC2A0
void ReplaySaving_Update_helper_824DB880(PlayerRewind* entry); // 0x824DB880
