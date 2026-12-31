#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/scene_control.h"
#include "game/scene_control_common.h"
#include "game/vehicle_editor.h"

struct AssetIdList;
struct Entity;
struct Profile;

// The scene controls of the start screen, the frontend, the replay viewer and Spiral Mountain.

extern int32_t g_startScreenPad;    // the pad whose press on the start screen waits for its profile, or -1
extern int32_t g_allowsStartScreen; // clear while the start screen has to stay closed
extern uint8_t g_isNoProfileBoxUp;  // set while the "starting_noprofile" box is up

// Type 262: opens the start screen, steps its timeline and loads an attract level. 172 bytes on the Xbox.
struct EntitySceneControlBanjoXStartScreen : SceneControlObj
{
    int32_t screenState;       // 0x70, its state: 2 on the start screen, 3 once a level has been requested
    float leaveDelay;          // 0x74, how long until state 3
    int32_t hasLeftFirstPart;  // 0x78, set once the timeline has left its first part
    int32_t isInFirstPart;     // 0x7C, set while it's in that part
    int32_t hasPlayedCutscene; // 0x80, set once the cutscene has been played, which then repeats
    float lastPartDelay;       // 0x84, how long until the last part, once hasLeftFirstPart is set
    float firstPartTimeLeft;   // 0x88, how long the first part lasts
    AssetId unk8C;             // 0x8C
    float leaveTime;           // 0x90, what leaveDelay, lastPartDelay and firstPartTimeLeft start from
    float lastPartTime;        // 0x94
    float firstPartTime;       // 0x98
    AssetId levels[3];         // 0x9C, the levels to pick from
    AssetId cutscene;          // 0xA8, the cutscene
};
struct EntitySceneControlBanjoXStartScreenParams : SceneControlObjParams
{
    uint32_t unkA4;      // 0xA4, not read
    AssetId unkA8;       // 0xA8
    AssetId levels[3];   // 0xAC
    float leaveTime;     // 0xB8
    float lastPartTime;  // 0xBC
    float firstPartTime; // 0xC0
    AssetId cutscene;    // 0xC4
};
static_assert(sizeof(EntitySceneControlBanjoXStartScreenParams) == 0xC8);

void EntitySceneControlBanjoXStartScreen_GetSize(ObjectSizes* sizes);                            // 0x8244FB38
int32_t EntitySceneControlBanjoXStartScreen_Init(Object* object, const ObjCreateParams* params); // 0x8244FB50
void EntitySceneControlBanjoXStartScreen_HandleMessage(Object* object, void* message);           // 0x8244FBF0
void EntitySceneControlBanjoXStartScreen_Step(Object* object, GameWorld* world, float frameTime); // 0x8244FDB8
void EntitySceneControlBanjoXStartScreen_SetState(EntitySceneControlBanjoXStartScreen* self,
                                                  int32_t state); // 0x82450080
const ObjectClass* EntitySceneControlBanjoXStartScreen_GetClass(); // 0x82275020

// Type 263: loads the frontend once a pad's button is pressed on the start screen. 120 bytes on the Xbox.
struct EntitySceneControlBanjoXStartScreenButtonHandler : SceneControlObj
{
    AssetId nextScene;     // 0x70, the scene to load
    int32_t isBootedBoxUp; // 0x74, set while the box saying why the players were sent back is up; Init leaves it alone
};
struct EntitySceneControlBanjoXStartScreenButtonHandlerParams : SceneControlObjParams
{
    AssetId nextScene; // 0xA4
};
static_assert(sizeof(EntitySceneControlBanjoXStartScreenButtonHandlerParams) == 0xA8);

void EntitySceneControlBanjoXStartScreenButtonHandler_GetSize(ObjectSizes* sizes); // 0x82450170
int32_t EntitySceneControlBanjoXStartScreenButtonHandler_Init(Object* object,
                                                              const ObjCreateParams* params); // 0x82450188
void EntitySceneControlBanjoXStartScreenButtonHandler_Destroy(Object* object);                // 0x824501A0
void sceneControlObj_ForwardMessage(Object* object, void* message);                          // 0x824501C0
void EntitySceneControlBanjoXStartScreenButtonHandler_Step(Object* object, GameWorld* world,
                                                            float frameTime); // 0x824501C8
bool EntitySceneControlBanjoXStartScreenButtonHandler_OnNoProfileConfirm(void* data, Profile* owner); // 0x82450528
bool EntitySceneControlBanjoXStartScreenButtonHandler_OnNoProfileCancel(void* data, Profile* owner);  // 0x82450570
bool EntitySceneControlBanjoXStartScreenButtonHandler_OnBootedBoxClosed(void* data, Profile* owner);          // 0x824505B8
const ObjectClass* EntitySceneControlBanjoXStartScreenButtonHandler_GetClass();                       // 0x821B1360

// Type 247: makes a vehicle editor for the scene. 192 bytes on the Xbox.
struct EntitySceneControlEditVehicle : SceneControlObj
{
    Vec4 unk70; // 0x70, (0, 3, 0, 0)
    VehicleEditor* editor; // 0x80, the editor
    Entity* ownedEntity;   // 0x84, taken out of the world with it
    uint8_t unk88[4];
    AssetIdList* assetIds; // 0x8C
    uint8_t unk90[4];
    uint32_t unk94; // 0x94
    uint32_t unk98; // 0x98
    uint8_t unk9C[4];
    uint32_t unkA0; // 0xA0
    uint32_t unkA4; // 0xA4
    uint8_t unkA8[4];
    uint32_t unkAC; // 0xAC
    uint32_t unkB0; // 0xB0
    uint8_t unkB4[0xC];
};
struct EntitySceneControlEditVehicleParams : SceneControlObjParams
{
    uint32_t unkA4;                   // 0xA4
    VehicleEditorParams editorParams; // 0xA8, the editor's
};
static_assert(sizeof(EntitySceneControlEditVehicleParams) == 0xD8);

void EntitySceneControlEditVehicle_GetSize(ObjectSizes* sizes);                            // 0x824507D8
int32_t EntitySceneControlEditVehicle_Init(Object* object, const ObjCreateParams* params); // 0x82450890
void EntitySceneControlEditVehicle_Destroy(Object* object);                                // 0x82450930
void EntitySceneControlEditVehicle_HandleMessage(Object* object, void* message);           // 0x82450998
const ObjectClass* EntitySceneControlEditVehicle_GetClass();                               // 0x824507F0

// Type 248: runs the frontend's callbacks as it's made and destroyed. 116 bytes on the Xbox.
struct EntitySceneControlFrontend : SceneControlObj
{
    uint32_t unk70; // 0x70
};
struct EntitySceneControlFrontendParams : SceneControlObjParams
{
    uint32_t unkA4; // 0xA4
};
static_assert(sizeof(EntitySceneControlFrontendParams) == 0xA8);

void EntitySceneControlFrontend_GetSize(ObjectSizes* sizes);                            // 0x82450A08
int32_t EntitySceneControlFrontend_Init(Object* object, const ObjCreateParams* params); // 0x82450AA8
void EntitySceneControlFrontend_Destroy(Object* object);                                // 0x82450AF8
const ObjectClass* EntitySceneControlFrontend_GetClass();                               // 0x82450A20

// Type 265: starts one of two scripts at random, by the entity's body flags. 140 bytes on the Xbox.
struct EntitySceneControlSpiralMountFatBanjo : SceneControlObj
{
    AssetId firstScript;    // 0x70
    AssetId secondScript;   // 0x74
    Entity* playerEntity;   // 0x78, the entity, from World_GetLocalPlayerActor
    float scriptDelay;      // 0x7C, how long until the next script
    float startScriptDelay; // 0x80, where it starts from
    float minScriptDelay;   // 0x84, the least and the most time between two
    float maxScriptDelay;   // 0x88
};
struct EntitySceneControlSpiralMountFatBanjoParams : SceneControlObjParams
{
    AssetId firstScript;  // 0xA4
    AssetId secondScript; // 0xA8
    uint32_t unkAC[2];    // 0xAC, not read
    float minScriptDelay; // 0xB4
    float maxScriptDelay; // 0xB8
};
static_assert(sizeof(EntitySceneControlSpiralMountFatBanjoParams) == 0xBC);

// The Xbox shares the water's GetSize, 0x824505D8; an Entity pointer makes this one larger natively.
void EntitySceneControlSpiralMountFatBanjo_GetSize(ObjectSizes* sizes);
int32_t EntitySceneControlSpiralMountFatBanjo_Init(Object* object, const ObjCreateParams* params); // 0x82450BA8
void EntitySceneControlSpiralMountFatBanjo_Update(Object* object, GameWorld* world,
                                                  float frameTime);                      // 0x82450C28
void EntitySceneControlSpiralMountFatBanjo_HandleMessage(Object* object, void* message); // 0x82450E18
const ObjectClass* EntitySceneControlSpiralMountFatBanjo_GetClass();                     // 0x82450B20

// Type 249: starts showing the replay as the scene begins. Its object and params are a sceneControlObj's.
void EntitySceneControlViewReplay_HandleMessage(Object* object, void* message); // 0x82450EE0
const ObjectClass* EntitySceneControlViewReplay_GetClass();                     // 0x82450E58
