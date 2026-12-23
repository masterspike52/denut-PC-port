#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/actor_mind.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/vehicle_editor.h"
#include "game/worlds.h"

struct ActorReachRecord;
struct LevelShape;
struct PlayerCamera;
struct WorldPad;
class GravityGunBeam; // 0x82113AE8

// entityMindPlayer, type 135: the actorMind of a player, who has a pad, a camera and a vehicle editor.
struct EntityMindPlayer : Entity_AC4
{
    const LevelShape* cameraShape; // 0x1A0, the last shape that changed how the camera follows it
    int32_t enterIndicator;     // 0x1A4, four indicator types, by the params' names: a vehicle it can get in
    int32_t editIndicator;      // 0x1A8, one it can edit
    int32_t attachIndicator;    // 0x1AC, one what it holds fits on
    int32_t climbPoleIndicator; // 0x1B0, and a climb pole
    AssetId firstEditDialog;    // 0x1B4, the dialog of the first edit
    AssetId firstRepairDialog;  // 0x1B8, and of the first repair
    VehicleEditor* editor;       // 0x1BC, its editor
    Entity* addToVehicle;        // 0x1C0, the vehicle what it holds would be added to
    Entity* editedVehicle;       // 0x1C4, the vehicle it edits
    GravityGunBeam* editBeam;    // 0x1C8, the beam to that
    float editDelay;             // 0x1CC, how long until it can edit again
    uint32_t seatFlags;          // 0x1D0, flags: 1 the seat was seen to, 2 it's checking the seats
    uint8_t togglesGarage;       // 0x1D4, set to go to the garage or back
    uint8_t stopsLevelClock;     // 0x1D5, set while it counts in the level's clockHolds
    uint8_t ranInteractiveGoal;  // 0x1D6, set in a step the Interactive goal ran
    uint8_t spawnsPickedVehicle; // 0x1D7, set to spawn the vehicle picked
    uint8_t showsMapAndHealth;   // 0x1D8, set while its map and health are shown
};

struct EntityMindPlayerParams : ActorMindParams
{
    int32_t cameraMode;     // 0xA8, its camera's mode, 0 for the body's
    AssetId cameraSettings; // 0xAC, the camera's settings
    uint8_t unkB0[4];
    char enterIndicatorName[0x40];     // 0xB4
    char editIndicatorName[0x40];      // 0xF4
    char attachIndicatorName[0x40];    // 0x134
    char climbPoleIndicatorName[0x40]; // 0x174
    VehicleEditorParams editorParams; // 0x1B4, its editor's
    AssetId firstEditDialog;     // 0x1E4
    AssetId firstRepairDialog;   // 0x1E8
    AssetId changeRefusedDialog; // 0x1EC, its entity's noChangeDialogId
};
static_assert(sizeof(EntityMindPlayerParams) == 0x1F0);

const ObjectClass* EntityMindPlayer_GetClass();                               // 0x8243C7B8
void entityMindPlayer_GetSize(ObjectSizes* sizes);                            // 0x8243C7A0
int32_t entityMindPlayer_Init(Object* object, const ObjCreateParams* params); // 0x8243E080
void entityMindPlayer_Destroy(Object* object);                                // 0x8243E268
void entityMindPlayer_HandleMessage(Object* object, void* message);           // 0x821C4720
void entityMindPlayer_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld* world,
                            WorldPad* pad); // 0x821C4CC8
void entityMindPlayer_Slot6(Object* object, EntityAC8* body, Entity* entity, GameWorld* world,
                            WorldPad* pad); // 0x821C4C60
int32_t entityMindPlayer_Slot7(Object* object, ActorGoal* goal, EntityAC8* body, Entity* entity, WorldPad* pad,
                               GameWorld* world); // 0x821BF970
int32_t entityMindPlayer_Slot8(Object* object, ActorGoal* goal, EntityAC8* body, Entity* entity,
                               GameWorld* world); // 0x8243DD88

// Bursts a particle effect at the entity, of kind 1 to 4, when it has one of the world's pads.
void entityMindPlayer_HandleMessage_helper(EntityMindPlayer* mind, int32_t kind); // 0x8243C858
// It joined the world: gives it its player, stats and camera, facing the way the nearest type 12 element says.
void entityMindPlayer_HandleMessage_helper_8243E2C8(EntityMindPlayer* mind, Entity* entity); // 0x8243E2C8
// Turns a stick's pair the way the camera looks, less the angle.
void entityMindPlayer_shared(EntityMindPlayer* mind, float* stick, float angle); // 0x8243DF80
void entityMindPlayer_Slot5_helper(EntityMindPlayer* mind, Entity* entity, EntityAC8* body); // 0x8243D8F0
void entityMindPlayer_Slot5_helper_8243DCB8(EntityMindPlayer* mind, Entity* entity, EntityAC8* body,
                                            GameWorld* world); // 0x8243DCB8, points out a climb pole
void entityMindPlayer_Slot6_helper_82264C78(EntityMindPlayer* mind, GameWorld* world,
                                            WorldPad* pad); // 0x82264C78, the editor's step
// The camera's step: what it follows, and how.
void entityMindPlayer_Slot6_helper(EntityMindPlayer* mind, EntityAC8* body, Entity* entity, GameWorld* world,
                                   WorldPad* pad);           // 0x821CD438
void entityMindPlayer_Slot6_helper_8243D758(Entity* entity); // 0x8243D758, spawns the vehicle picked
// Offers what is in reach and does what the pad asks with it; found is set while what it holds fits.
Entity* entityMindPlayer_Slot6_helper_8243C8F8(EntityMindPlayer* mind, WorldPad* pad, int32_t* found); // 0x8243C8F8
// Whether it has to stop editing the vehicle.
bool entityMindPlayer_Slot6_helper_8243D148(const EntityMindPlayer* mind, const Entity* entity, const EntityAC8* body,
                                            const Entity* vehicle); // 0x8243D148
// The vehicle picked among those in reach, or the first; 0 and a cleared record without one.
int32_t entityMindPlayer_Slot6_helper_823CF050(Entity* entity, bool all, ActorReachRecord* out); // 0x823CF050
// Starts editing the vehicle, adding other to it at the offset when there's one.
void entityMindPlayer_Slot6_helper_8243D228(EntityMindPlayer* mind, Entity* vehicle, Entity* other, int32_t bench,
                                            const uint32_t* offset, const Vec4* rotation); // 0x8243D228
// Joins other to the vehicle; flipped, it's the vehicle that was held, which it goes on holding.
void entityMindPlayer_Slot6_helper_8243D660(EntityMindPlayer* mind, Entity* vehicle, Entity* other,
                                            const uint32_t* offset, const Vec4* rotation,
                                            int32_t flipped); // 0x8243D660
void UsesStr_return_to_garage(EntityMindPlayer* mind); // 0x8243D4F8, stops editing
// The eye of the player, or of the vehicle's seat, for the camera's first person.
void entityMindPlayer_Slot6_helper_821C0940(Entity* entity, Vec4* position, Vec4* rotation); // 0x821C0940
// What the body asks of the camera, and the shapes round the entity; gives PlayerCamera::frameFlags's flags.
uint32_t entityMindPlayer_Slot6_helper_8243EA10(EntityMindPlayer* mind, PlayerCamera* camera, Entity* entity,
                                                Entity* vehicle, GameWorld* world); // 0x8243EA10
uint32_t entityMindPlayer_Slot6_helper_8243EC10(PlayerCamera* camera, GameWorld* world,
                                                const LevelShape* shape); // 0x8243EC10, looks at the shape's point

// The Interactive goal: its pad drives it.
void entityMindPlayer_Slot7_helper(EntityMindPlayer* mind);                            // 0x821C1020
void entityMindPlayer_Slot7_helper_821B48A8(WorldPad* pad, EntityMindPlayer* mind);    // 0x821B48A8
void entityMindPlayer_Slot7_helper_8243C148(EntityMindPlayer* mind, WorldPad* pad,
                                            GameWorld* world); // 0x8243C148, the pause and menu buttons
// Has it go to the garage once the button has been held.
void UsesStr_dialog_testtrack_garagenonownedvehicle(EntityMindPlayer* mind, WorldPad* pad, Entity* entity,
                                                    EntityAC8* body, GameWorld* world); // 0x8243C3A0
bool UsesStr_dialog_testtrack_garagenonownedvehicle_helper(const WorldPad* pad, const Challenges* garage,
                                                           const GameWorld* world); // 0x8243C280
bool UsesStr_dialog_testtrack_garagenonownedvehicle_helper_8253D8E0(const Entity* entity); // 0x8253D8E0, online
int32_t entityMindPlayer_Slot7_helper_8243C618(Entity_AC4* mind, ActorGoal* goal); // 0x8243C618, 74 SwimToDestination
int32_t entityMindPlayer_util_8224B468(Entity_AC4* mind, ActorGoal* goal);         // 0x8224B468, 87 WalkToDestination
int32_t entityMindPlayer_util_823A3E00(Entity_AC4* mind, ActorGoal* goal, WorldPad* pad); // 0x823A3E00, 88 WalkToPoint

// The climb pole within radius of the point, and how far up it that is, 0 to 1.
void* entityMindPlayer_util_821EE958(WorldLevel* level, const Vec4* point, float radius,
                                     float* height); // 0x821EE958
// How far up the pole the point is, on the way to the point with the index.
float entityMindPlayer_util_helper_825103C8(const LevelPole* pole, int32_t index,
                                            const Vec4* point); // 0x825103C8
