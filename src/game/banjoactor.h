#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/actor.h"

struct Entity;
struct EntityAC8;
struct InlineArray;
struct Profile;
struct ReplayPlayerStreams;   // 0x82261A88
struct MultiplayerSession;    // 0x82D99B5C
class ScreenCorruptionEffect; // 0x82113C00
class MultiplayerObject;

// An actor's of type 36: a player's, a gruntbot's or a character's.
struct BanjoactorParams : ActorParams
{
    char indicatorName[0x40]; // 0x1F4, the name of its strategyIndicator
    int32_t seatKind;         // 0x234, its seatPlaceKind
    int32_t isLivePlayer;     // 0x238, set, a Live player drives it
    char statsTypeName[0x40]; // 0x23C, the name of the type its stats are looked up by, its statObjectType
};
static_assert(sizeof(BanjoactorParams) == 0x27C);

const ActorClass* Banjoactor_GetClass();                                // 0x823CF830
void banjoactor_InitClass(ActorClass* objectClass);                     // 0x823CF878
void banjoactor_GetSize(ObjectSizes* sizes);                            // 0x823CF818, the Xbox's own is 3664 bytes
int32_t banjoactor_Init(Object* object, const ObjCreateParams* params); // 0x823D0788
void banjoactor_Destroy(Object* object);                                // 0x823D08F8
void banjoactor_HandleMessage(Object* object, void* message);           // 0x82225268
MultiplayerObject* banjoactor_Slot4(MultiplayerSession* party);         // 0x823CF920
void banjoactor_Slot5(Entity* entity, GameWorld* world);                // 0x8220CC48
void banjoactor_Slot6(Entity* entity, GameWorld* world);                // 0x8221FB18
int32_t banjoactor_Slot13(Entity* entity, const ActorSlot13Arg* arg);   // 0x823D0988, whether arg's is scared
TargetBox* banjoactor_Slot14(Entity* entity);                           // 0x823D09B8, the target its strategy finds

// The messages' work, in banjoactor.cpp.
void banjoactor_HandleMessage_helper_82415278(Entity* entity); // 0x82415278, tells the other machines it's frozen
// Takes the object's records, or a body's, out of the array; own also drops the body it had picked.
void banjoactor_HandleMessage_helper(Entity* entity, const void* object, InlineArray* records, int32_t own); // 0x823CF5F8
void banjoactor_HandleMessage_helper_823D1270(Entity* entity); // 0x823D1270, its phantom and name tags, joining a world
// It leaves its world; the last player's vehicle to go has the level loaded again.
void banjoactor_HandleMessage_helper_823D1388(Entity* entity); // 0x823D1388
// The type's row of the level's stat sheet from 1, or 0 without one.
uint16_t UsesStr_objTag_Null_82537CF8(const WorldLevel* level, int32_t type); // 0x82537CF8

// Per local player slot, the sphere of what the player rides or is, and its velocity; nothing reads them.
struct LocalPlayerSphere // 0x82D9BBC0
{
    Vec4 middle;   // 0x00, its middle, w its radius squared times 64
    Vec4 velocity; // 0x10
};
extern LocalPlayerSphere g_localPlayerSpheres[2]; // 0x82D9BBC0

// The steps' work, in banjoactor_step.cpp.
void banjoactor_Slot6_helper_823CF970(Entity* entity); // 0x823CF970, its warp, with what it drives or rides
// Has what it holds go to the spot near it that takes it, and lets go there; false when there's none.
bool banjoactor_Slot6_helper_823D0068(Entity* entity, void* held); // 0x823D0068
// The nearest spot of the tag's kind still free: where, how it's turned and its kind; 0 for none.
uint16_t banjoactor_Slot6_helper_82258B18(const InlineArray* spots, int32_t tag, const Vec4* position,
                                          const Vec4* rotation, Vec4* outPosition, Vec4* outRotation, int32_t* kind,
                                          int32_t* facing); // 0x82258B18
bool banjoactor_Slot6_helper_823D0478(const Entity* entity, const EntityAC8* body,
                                      GameWorld* world); // 0x823D0478, whether it sees its lastTalkTarget
bool banjoactor_Slot6_helper_823D05A8(const Entity* entity, const EntityAC8* body, void* held,
                                      const Entity* carried); // 0x823D05A8, whether it has to let go
bool banjoactor_shared(void* body, const Vec4* point); // 0x821C5980, whether the point is within 8 of the body's box
// A body's box as a cylinder: the middle of its bottom, its height and radius.
void banjoactor_Slot6_helper_822391A8(void* body, Vec4* base, float* height, float* radius); // 0x822391A8
void banjoactor_Slot6_helper(Entity* entity, GameWorld* world); // 0x823CBDD8, the obstacles ahead of it
// The water it's in or, on a mesh that's under it, the mesh, as its body's third contact.
void banjoactor_util(Entity* entity, GameWorld* world); // 0x8220CA48
void banjoactor_util_helper_823D42E8(CastHit* hit, const Vec4* point, uint8_t surface); // 0x823D42E8
void banjoactor_Slot5_helper_823D43C8(Entity* entity, GameWorld* world); // 0x823D43C8, its player's corruption
void banjoactor_Slot5_helper_823125E8(ScreenCorruptionEffect* effect); // 0x823125E8, places the corruption's lines
void banjoactor_Slot5_helper_823D4738(Entity* entity, GameWorld* world); // 0x823D4738, the others' indicators
void UsesStr_position1texture(Entity* entity, GameWorld* world); // 0x823D44B8, the leader's hologram
void banjoactor_Slot5_helper_823D4898(Entity* entity); // 0x823D4898, a value of its model for a friend's
void banjoactor_Slot5_helper_823D4958(Entity* entity); // 0x823D4958, puts it back on its path

// Its net object's step, in banjoactor_net.cpp.
void banjoactor_Slot5_helper_823D2068(MultiplayerObject* net); // 0x823D2068
void banjoactor_Slot5_helper_823D2A98(MultiplayerObject* net); // 0x823D2A98, it has its player's net object now
void banjoactor_Slot5_helper_825286B0(Entity* entity); // 0x825286B0, records that it fades
// The profile's entry follows the player's and the ride's net objects from now on, emptied first when it had others.
void banjoactor_Slot5_helper_824DB7B0(ReplayPlayerStreams* list, Profile* profile, MultiplayerObject* player,
                                      MultiplayerObject* ride); // 0x824DB7B0
