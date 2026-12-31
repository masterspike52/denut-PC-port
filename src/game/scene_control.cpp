#include "game/scene_control.h"

#include "core/caff.h"
#include "game/app.h"
#include "game/loading_screen.h"
#include "game/multiplayer.h"
#include "game/ui.h"
#include "game/worlds.h"

// 0x82450E40. The Xbox gives its own 112 bytes.
void sceneControlObj_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(SceneControlObj);
    sizes->paramsSize = sizeof(SceneControlObjParams);
}

// 0x82384AE8. Queues it on its world's 0x510 list, and one that isn't local on the 0x518 list too.
int32_t sceneControlObj_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<SceneControlObj*>(object);
    const auto* const own = static_cast<const SceneControlObjParams*>(params);
    auto* const world = reinterpret_cast<GameWorld*>(Caff_Pointer(own->worldAddress));
    AppendWorldLink(&world->arrivingSceneObjects, &self->sceneLink);
    self->wantsPauseBlocked = own->blocksPause;
    self->unk5C = own->unk9C;
    self->unk60 = own->unkA0;
    const bool local = self->netObject ? NetObj_IsLocal(self->netObject) : self->isLocal != 0;
    if (!local)
    {
        WorldLink* head = &world->remoteSceneObjects;
        while (head->prev)
            head = head->prev;
        PushWorldLink(head, &self->remoteLink);
    }
    return 1;
}

// 0x82384BC0. Leaves its world's lists; the 0x520 one isn't touched.
void sceneControlObj_Destroy(Object* object)
{
    auto* const self = static_cast<SceneControlObj*>(object);
    UnlinkWorldLink(&self->sceneLink);
    UnlinkWorldLink(&self->destroyLink);
    UnlinkWorldLink(&self->remoteLink);
}

// 0x82384C68
void sceneControlObj_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<SceneControlObj*>(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgGeneralGetScene:
        static_cast<WorldMessageWorld*>(message)->world = self->world;
        break;
    case kObjMsgSceneControllerRemoved:
    {
        void* const removed = static_cast<const WorldMessageObject*>(message)->object;
        SceneTable_ForEach(g_app->sceneTable, UIScene_CloseIfOfWorld, removed);
        if (removed == self)
            self->world = nullptr;
        break;
    }
    case kObjMsgSceneEnd:
        if (!self->destroyLink.prev)
            AppendWorldLink(&self->world->sceneObjectsToDestroy, &self->destroyLink);
        break;
    case kObjMsgSceneStackDemotion:
        SceneTable_ForEach(g_app->sceneTable, Scene_OnWorldLeft, self);
        break;
    case kObjMsgSceneStackPromotion:
    {
        GameWorld* const world = static_cast<const WorldMessageWorld*>(message)->world;
        if (g_uiWorld != world)
        {
            g_uiWorld = world;
            if (g_app)
                g_app->activeWorld = world;
        }
        SceneTable_ForEach(g_app->sceneTable, Scene_OnWorldReturned, self);
        break;
    }
    case kObjMsgSceneControlSceneInsert:
        self->world = static_cast<const WorldMessageWorld*>(message)->world;
        break;
    default:
        break;
    }
}

// 0x821B3EA8. Adds up how long it has run.
void sceneControlObj_Step(Object* object, GameWorld*, float frameTime)
{
    static_cast<SceneControlObj*>(object)->age += frameTime;
}

// 0x82384A70. The derived classes run it before filling in their own steps.
void sceneControlObj_InitClass(SceneControlObjClass* objectClass)
{
    objectClass->getSize = sceneControlObj_GetSize;
    objectClass->init = sceneControlObj_Init;
    objectClass->destroy = sceneControlObj_Destroy;
    objectClass->handleMessage = sceneControlObj_HandleMessage;
    objectClass->step = sceneControlObj_Step;
    objectClass->lateStep = ObjectClass_DoNothing;
    objectClass->renderFrame = ObjectClass_DoNothing;
    objectClass->renderOncePerFrame = ObjectClass_DoNothing;
    objectClass->renderScenePass = ObjectClass_DoNothing;
}

// 0x82384A28
const ObjectClass* SceneControlObj_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        return table;
    }();
    return &objectClass;
}

// 0x823AE4A8
void uiObj_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Object);
    sizes->paramsSize = 0xA0;
}

// 0x823AE4C0
const ObjectClass* UiObj_GetClass()
{
    static const UiObjClass objectClass = {
        {uiObj_GetSize, ObjectClass_ReturnOne, ObjectClass_DoNothing, ObjectClass_DoNothing, nullptr},
        {ObjectClass_DoNothing, ObjectClass_DoNothing, ObjectClass_DoNothing, ObjectClass_DoNothing,
         ObjectClass_DoNothing, ObjectClass_DoNothing, ObjectClass_DoNothing}};
    return &objectClass;
}

// 0x822CFBF0. The Xbox gives its own 52 bytes.
void cameraObj_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(CameraObj);
    sizes->paramsSize = sizeof(CameraObjParams);
}

// 0x822CFC80
int32_t cameraObj_Init(Object* object, const ObjCreateParams* params)
{
    static_cast<CameraObj*>(object)->camera =
        reinterpret_cast<PlayerCamera*>(Caff_Pointer(static_cast<const CameraObjParams*>(params)->camera));
    return 1;
}

namespace
{
int32_t ReturnZero(PlayerCamera*, Object*, const CameraObjParams*)
{
    return 0;
}
} // namespace

// 0x822CFC08
const ObjectClass* CameraObj_GetClass()
{
    static const CameraObjClass objectClass = {
        {cameraObj_GetSize, cameraObj_Init, ObjectClass_DoNothing, ObjectClass_DoNothing, nullptr},
        ReturnZero,
        ObjectClass_DoNothing,
        ObjectClass_DoNothing};
    return &objectClass;
}
