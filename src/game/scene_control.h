#pragma once

#include <cstdint>

#include "game/objects.h"

struct Entity;
struct PlayerCamera;
struct RenderFrameMessage;
struct ScenePassMessage;
struct GameWorld;
struct WorldPad;

// The class table of a sceneControlObj; SceneListObject calls through it as a vtable.
struct SceneControlObjClass : ObjectClass
{
    void (*step)(Object* object, GameWorld* world, float frameTime);          // 0x14, its update
    void (*lateStep)(Object* object, GameWorld* world);                       // 0x18
    void (*renderFrame)(Object* object, const RenderFrameMessage* message);   // 0x1C
    void (*unk20)(Object* object, const RenderFrameMessage* message);         // 0x20
    void (*renderScenePass)(Object* object, const ScenePassMessage* message); // 0x24
};

// A sceneControlObj's params, 164 bytes.
struct SceneControlObjParams : ObjCreateParams
{
    uint32_t blocksPause; // 0x98
    uint32_t unk9C;               // 0x9C
    uint32_t unkA0;               // 0xA0
};
static_assert(sizeof(SceneControlObjParams) == 0xA4);

void sceneControlObj_GetSize(ObjectSizes* sizes);                           // 0x82450E40
int32_t sceneControlObj_Init(Object* object, const ObjCreateParams* params); // 0x82384AE8
void sceneControlObj_Destroy(Object* object);                               // 0x82384BC0
void sceneControlObj_HandleMessage(Object* object, void* message);          // 0x82384C68
void Unreferenced_821B3EA8(Object* object, GameWorld* world, float frameTime); // 0x821B3EA8, its slot 5
void sceneControlObj_InitClass(SceneControlObjClass* objectClass);          // 0x82384A70
const ObjectClass* SceneControlObj_GetClass();                              // 0x82384A28

// The class table of a uiObj, type 12.
struct UiObjClass : ObjectClass
{
    void (*unk14[7])(Object* object); // 0x14, all empty; what they take isn't known
};
void uiObj_GetSize(ObjectSizes* sizes); // 0x823AE4A8
const ObjectClass* UiObj_GetClass();    // 0x823AE4C0

// A cameraObj, type 11, 52 bytes on the Xbox, and its params, 156 bytes.
struct CameraObj : Object
{
    PlayerCamera* camera; // 0x30, the camera it's a mode of
};
struct CameraObjParams : ObjCreateParams
{
    uint32_t camera; // 0x98, the PlayerCamera, as a 32-bit address
};
static_assert(sizeof(CameraObjParams) == 0x9C);

// The class table of a cameraObj.
struct CameraObjClass : ObjectClass
{
    // 0x14, nonzero when the mode took the params and can stay; cameraObj's own always gives 0.
    int32_t (*applyParams)(PlayerCamera* camera, Object* object, const CameraObjParams* params); // 0x14
    // 0x18, the mode's update, which moves the camera's modeView.
    void (*step)(Object* object, PlayerCamera* camera, WorldPad* pad, float dt, GameWorld* world, // 0x18
                  Entity* target);
    void (*unk1C)(Object* object); // 0x1C, empty in every class; what it takes isn't known
};
void cameraObj_GetSize(ObjectSizes* sizes);                            // 0x822CFBF0
int32_t cameraObj_Init(Object* object, const ObjCreateParams* params); // 0x822CFC80
const ObjectClass* CameraObj_GetClass();                               // 0x822CFC08
