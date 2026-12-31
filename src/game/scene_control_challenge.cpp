#include "game/scene_control_challenge.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/io/file_requests.h"
#include "core/memory.h"
#include "game/achievements.h"
#include "game/anim_layers.h"
#include "game/animation.h"
#include "game/app.h"
#include "game/break_off_parts.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/object_grid.h"
#include "game/physics_world.h"
#include "game/profiles.h"
#include "game/props_misc.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/world_clock.h"
#include "game/world_effects.h"
#include "game/world_query.h"
#include "libraries/havok.h"
#include "libraries/xui.h"

using namespace scene_control;

namespace
{
constexpr uint16_t kPropElement = 46;
constexpr uint16_t kAvatarElement = 48;
constexpr int32_t kPropsTargetType = 244;

// Message types, named by the type table's own strings (0x821051F8).
constexpr int32_t kObjMsgBanjoActorRespondToCrime = 176;               // objMsgId_Banjo_Actor_RespondToCrime
constexpr int32_t kObjMsgBanjoActorReturnToPatrol = 177;               // objMsgId_Banjo_Actor_ReturnToPatrol
constexpr int32_t kObjMsgBanjoChallengeFullyInitialised = 249;         // objMsgId_Banjo_Challenge_FullyInitialised
constexpr int32_t kObjMsgBanjoJiggyDisintegrate = 268;                 // objMsgId_Banjo_Jiggy_Disintegrate
constexpr int32_t kObjMsgBanjoShowdownTownGetSpeedLimit = 284;         // objMsgId_Banjo_ShowdownTown_GetSpeedLimit
constexpr int32_t kObjMsgBanjoShowdownTownRegisterPoliceSpawnPoint = 291; // ..._RegisterPoliceSpawnPoint

// What the course controller reads of a type 46 element.
struct CoursePropElement : LevelElement
{
    float velocity[3];    // 0x34, the object's velocity
    float spawnChance;    // 0x40, the chance of one, while lapBits is 0
    AssetId spawnedAsset; // 0x44, the object
    uint8_t unk48[8];
    uint32_t lapBits; // 0x50, a bit per lap, the first the highest but one
};
// And of a type 48 one.
struct CourseAvatarElement : LevelElement
{
    AssetId spawnedAsset;    // 0x34, the object
    int32_t modelVariation;           // 0x38, its value 15
    uint32_t checkpointBits; // 0x3C, the checkpoints it's there from
};
// And of a checkpoint's.
struct CourseCheckpointElement : LevelElement
{
    uint8_t unk34[0x28];
    uint32_t avatarBits;      // 0x5C, the type 48 elements it has there
    uint32_t propsTargetBits; // 0x60, the type 244 objects
};

// objMsgId_Banjo_Challenge_CheckpointPassed; what follows isn't read here.
struct CheckpointPassedMessage : WorldMessage
{
    uint16_t checkpointId; // 0x04, the checkpoint's element
    int32_t lap;           // 0x08, the lap, from 1
};

// objMsgId_Banjo_ShowdownTown_GetSpeedLimit, 8 bytes on the Xbox.
struct SpeedLimitMessage : WorldMessage
{
    float speedLimit; // 0x04, the answer
};
// objMsgId_Banjo_ShowdownTown_CanBribePikelet and _RegisterPoliceSpawnPoint, 12 bytes on the Xbox.
struct CanBribeMessage : WorldMessage
{
    int32_t canBribe;    // 0x04, the answer
    int32_t hasAnswered; // 0x08, set once answered
};
struct RegisterSpawnPointMessage : WorldMessage
{
    Entity* spawner;     // 0x04, the police spawner
    int32_t hasAnswered; // 0x08, set once answered
};
// objMsgId_Banjo_ShowdownTown_PikeletBribed, 8 bytes on the Xbox.
struct BribedMessage : WorldMessage
{
    int32_t bribeSize; // 0x04, the bribe, 1 to 3
};
} // namespace

// Type 251, courseController.

// 0x82443D80. The Xbox gives its own 160 bytes.
void EntitySceneControlBanjoXCourseController_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXCourseController);
    sizes->paramsSize = sizeof(EntitySceneControlBanjoXCourseControllerParams);
}

// 0x82443E28
int32_t EntitySceneControlBanjoXCourseController_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlBanjoXCourseController*>(object);
    const auto* const own = static_cast<const EntitySceneControlBanjoXCourseControllerParams*>(params);
    self->spawnDialog = own->spawnDialog;
    self->spawnDialogChance = own->spawnDialogChance;
    InlineArray_Init(&self->propElements, sizeof(LevelElement*), 5, 0);
    InlineArray_Init(&self->records, sizeof(EntitySceneControlBanjoXCourseController::Record*), 5, 0);
    return 1;
}

namespace
{
using CourseRecord = EntitySceneControlBanjoXCourseController::Record;

void FreeCourseRecords(EntitySceneControlBanjoXCourseController* self)
{
    CourseRecord** const end = InlineArray_End<CourseRecord*>(self->records);
    for (CourseRecord** it = InlineArray_Begin<CourseRecord*>(self->records); it < end; ++it)
        Mem_Free(*it);
}

void ResetCourse(EntitySceneControlBanjoXCourseController* self)
{
    FreeCourseRecords(self);
    self->records.count = 0;
    self->records.end = self->records.data;
    self->propElements.count = 0;
    self->propElements.end = self->propElements.data;
}
} // namespace

// 0x82443E90
void EntitySceneControlBanjoXCourseController_Destroy(Object* object)
{
    auto* const self = static_cast<EntitySceneControlBanjoXCourseController*>(object);
    FreeCourseRecords(self);
    InlineArray_Free(&self->propElements);
    InlineArray_Free(&self->records);
}

// 0x82443EE0. Shows the objects that should be there once nothing stands where they go.
void EntitySceneControlBanjoXCourseController_LateStep(Object* object, GameWorld* world)
{
    auto* const self = static_cast<EntitySceneControlBanjoXCourseController*>(object);
    CourseRecord** const end = InlineArray_End<CourseRecord*>(self->records);
    for (CourseRecord** it = InlineArray_Begin<CourseRecord*>(self->records); it < end; ++it)
    {
        CourseRecord* const record = *it;
        if (!record->shouldShow || record->entity->collidesCount)
            continue;
        Entity* const entity = record->entity;
        WorldQuery* const query = WorldQueries_ClaimQuery(world->queries);
        const Vec4 local = Vec3_TransformNormal(entity->sphereCentre, entity->transform);
        const Vec4& origin = entity->transform.r[3];
        const Vec4 point{local.x + origin.x, local.y + origin.y, local.z + origin.z, local.w + origin.w};
        const float radius = entity->modelScale * entity->scaleZ * entity->sphereRadius;
        query->collisionLayers = 12;
        if (!WorldQuery_SphereOverlap(query, &point, radius, 0xFFFFFFFFu, 0, 1))
        {
            ++entity->collidesCount;
            --entity->keyframedCount;
            new EntityGenerateEffect(world, entity, nullptr, 0.5f, 1.0f, 0.0f, 128, 2.1f, 0);
            avatar_Hide(entity, 1);
            --entity->hiddenCount;
            LevelScript_RecordVisibility(entity);
        }
        query->ignored.count = 0;
        query->ignored.end = query->ignored.data;
        query->world->objectGrid.slotsInUse[query->slot] = 0;
    }
}

// 0x824440B0
void EntitySceneControlBanjoXCourseController_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlBanjoXCourseController*>(object);
    switch (MessageType(message))
    {
    case kObjMsgBanjoChallengeStart:
    {
        ResetCourse(self);
        EntitySceneControlBanjoXCourseController_SpawnCheckpointAvatars(self);
        const LevelElementLists* const elements = self->world->elementLists;
        const WorldLevel* const level = self->world->level;
        for (uint16_t id = LevelElements_FindIdByType(elements, kPropElement, false, level->gameRef, false); id;
             id = LevelElements_FindNextIdByType(elements, id, kPropElement, false, level->gameRef))
        {
            LevelElement* const element = LevelElements_FindById(elements, id);
            *static_cast<LevelElement**>(InlineArray_Push(&self->propElements)) = element;
        }
        break;
    }
    case kObjMsgBanjoChallengeNotifyFinish:
        ResetCourse(self);
        break;
    case kObjMsgBanjoChallengeCheckpointPassed:
        EntitySceneControlBanjoXCourseController_OnCheckpointPassed(self, message);
        break;
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x824441F8
void EntitySceneControlBanjoXCourseController_SpawnCheckpointAvatars(EntitySceneControlBanjoXCourseController* self)
{
    GameWorld* const world = self->world;
    const LevelElementLists* const elements = world->elementLists;
    const WorldLevel* const level = world->level;
    for (uint16_t id = LevelElements_FindIdByType(elements, kAvatarElement, false, level->gameRef, false); id;
         id = LevelElements_FindNextIdByType(elements, id, kAvatarElement, false, level->gameRef))
    {
        const auto* const element = static_cast<const CourseAvatarElement*>(LevelElements_FindById(elements, id));
        if (!element->checkpointBits)
            continue;
        auto* const record = static_cast<CourseRecord*>(Mem_AllocZeroed(sizeof(CourseRecord)));
        const Vec4 position = ElementPosition(element->position);
        auto* const entity = reinterpret_cast<Entity*>(World_CreateObjectAt(
            world, &element->spawnedAsset, &position, element->anglesAndScale, element->anglesAndScale[3], level->gameRef, 0, 0));
        record->entity = entity;
        Entity_SetModelValue(entity, 15, static_cast<uint8_t>(element->modelVariation), false);
        record->shouldShow = 0;
        record->checkpointBits = element->checkpointBits;
        ++entity->keyframedCount;
        --entity->collidesCount;
        ++entity->hiddenCount;
        LevelScript_RecordVisibility(entity);
        *static_cast<CourseRecord**>(InlineArray_Push(&self->records)) = record;
    }
}

// 0x82444340
void EntitySceneControlBanjoXCourseController_OnCheckpointPassed(
    EntitySceneControlBanjoXCourseController* self, const void* message)
{
    GameWorld* const world = self->world;
    const auto* const passed = static_cast<const CheckpointPassedMessage*>(message);
    const auto* const checkpoint =
        static_cast<const CourseCheckpointElement*>(LevelElements_FindById(world->elementLists, passed->checkpointId));

    // The Xbox's shift by 32 or more, a lap of 0 or less, gives no bits.
    const auto shift = static_cast<uint32_t>(32 - passed->lap) & 0x3Fu;
    const uint32_t lapBit = shift < 32 ? 1u << shift : 0;
    bool spoken = false;
    LevelElement** const elementsEnd = InlineArray_End<LevelElement*>(self->propElements);
    for (LevelElement** it = InlineArray_Begin<LevelElement*>(self->propElements); it < elementsEnd; ++it)
    {
        const auto* const element = static_cast<const CoursePropElement*>(*it);
        if (element->linkedElementId != passed->checkpointId)
            continue;
        if (!(lapBit & element->lapBits) && (element->lapBits || Random() > element->spawnChance))
            continue;

        const Vec4 position = ElementPosition(element->position);
        auto* const entity = reinterpret_cast<Entity*>(
            World_CreateObjectAt(world, &element->spawnedAsset, &position, element->anglesAndScale, element->anglesAndScale[3],
                                 world->level->gameRef, 0, 1));
        if (self->spawnDialog && Random() <= self->spawnDialogChance && !spoken)
        {
            QueueDialog(self->world, &self->spawnDialog);
            spoken = true;
        }
        new EntityGenerateEffect(self->world, entity, nullptr, 0.5f, 0.5f, 0.0f, 128, 2.1f, 0);
        entity->velocity = ElementPosition(element->velocity);
    }

    CourseRecord** const recordsEnd = InlineArray_End<CourseRecord*>(self->records);
    for (CourseRecord** it = InlineArray_Begin<CourseRecord*>(self->records); it < recordsEnd; ++it)
    {
        CourseRecord* const record = *it;
        if (record->checkpointBits & checkpoint->avatarBits)
        {
            if (!record->shouldShow)
                record->shouldShow = 1;
        }
        else if (record->shouldShow)
        {
            Entity* const entity = record->entity;
            if (entity->collidesCount)
            {
                ++entity->keyframedCount;
                --entity->collidesCount;
                new EntityBreakUpEffect(entity->world, entity, 0, 1, nullptr, nullptr, nullptr, nullptr);
                avatar_Hide(entity, 1);
                ++entity->hiddenCount;
                LevelScript_RecordVisibility(entity);
            }
            record->shouldShow = 0;
        }
    }

    const auto* const objectsEnd = InlineArray_End<WorldObjectEntry>(world->objects);
    for (const auto* it = InlineArray_Begin<WorldObjectEntry>(world->objects); it < objectsEnd; ++it)
    {
        auto* const entity = reinterpret_cast<Entity*>(it->object);
        if (entity->type != kPropsTargetType)
            continue;
        const uint32_t checkpoints = entity->checkpoints;
        EntityPropsTarget_SetVisible(entity, !checkpoints || (checkpoint->propsTargetBits & checkpoints) != 0);
    }
}

// 0x82443D98
const ObjectClass* EntitySceneControlBanjoXCourseController_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXCourseController_GetSize;
        table.init = EntitySceneControlBanjoXCourseController_Init;
        table.destroy = EntitySceneControlBanjoXCourseController_Destroy;
        table.handleMessage = EntitySceneControlBanjoXCourseController_HandleMessage;
        table.lateStep = EntitySceneControlBanjoXCourseController_LateStep;
        return table;
    }();
    return &objectClass;
}

// Type 253, gateController.

namespace
{
using GateEntry = EntitySceneControlBanjoXGateController::Entry;

enum GateState : int32_t
{
    kGateMovingBack,
    kGateMovingOut,
    kGateOut,
    kGateBack,
    kGateBreak,
};

constexpr uint32_t kBodyIdProperty = 0x2012;
constexpr uint32_t kGateBodyProperty = 0x2019;
constexpr uint32_t kMovingFilter = 4;
constexpr uint32_t kRestingFilter = 17;

GateEntry* GateBegin(const EntitySceneControlBanjoXGateController* self)
{
    return InlineArray_Begin<GateEntry>(self->bodies);
}
GateEntry* GateEnd(const EntitySceneControlBanjoXGateController* self)
{
    return InlineArray_End<GateEntry>(self->bodies);
}

bool AtGateTarget(const GateEntry* entry, const Vec4& target)
{
    constexpr float kTolerance = 0.05f;
    const Vec4 position = HavokEntity_Position(entry->body);
    return std::fabs(position.x - target.x) <= kTolerance && std::fabs(position.y - target.y) <= kTolerance &&
           std::fabs(position.z - target.z) <= kTolerance;
}

bool InBreakableParts(const GameWorld* world, void* body)
{
    return hkMap_getWithDefault(&world->physics.breakOffParts->breakableOfBody, reinterpret_cast<uintptr_t>(body), -1) != -1;
}

void AddGateBody(EntitySceneControlBanjoXGateController* self, HavokRigidBody* body)
{
    auto* const entry = static_cast<GateEntry*>(InlineArray_Push(&self->bodies));
    entry->position = HavokRigidBody_GetCurrentPosition(body);
    entry->rotation = HavokRigidBody_Rotation(body);
    entry->body = body;
    hkpRigidBody_SetMotionType(body, 6, 1, 0);
    HavokEntity_SetFilterInfo(body, kRestingFilter);
    if (!HavokEntity_HasProperty(body, kGateBodyProperty))
        hkpWorldObject_AddProperty(body, kGateBodyProperty, 1);
}

void SetGateFilters(const EntitySceneControlBanjoXGateController* self, uint32_t filter)
{
    for (GateEntry* entry = GateBegin(self); entry < GateEnd(self); ++entry)
        HavokEntity_SetFilterInfo(entry->body, filter);
}
} // namespace

// 0x82445AA8. The Xbox gives its own 272 bytes.
void EntitySceneControlBanjoXGateController_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXGateController);
    sizes->paramsSize = sizeof(EntitySceneControlBanjoXGateControllerParams);
}

// 0x82445B48
int32_t EntitySceneControlBanjoXGateController_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlBanjoXGateController*>(object);
    const auto* const own = static_cast<const EntitySceneControlBanjoXGateControllerParams*>(params);
    self->moveOffset = Vec4{own->moveOffset[0], own->moveOffset[1], own->moveOffset[2], 0.0f};
    self->moveRotation = Quat_Normalize(Quat_FromEuler(own->moveAngles));
    InlineArray_Init(&self->bodies, sizeof(GateEntry), 0, 0);
    self->findsBodiesById = own->findsBodiesById;
    if (self->findsBodiesById)
    {
        self->bodyId = own->bodyId;
    }
    else
    {
        std::strncpy(self->bodyName, own->bodyName, sizeof(self->bodyName) - 1);
        self->bodyName[sizeof(self->bodyName) - 1] = '\0';
    }
    self->moveTime = own->moveTime;
    self->gateState = kGateBack;
    self->challengeGroups = own->challengeGroups;
    self->hasFoundBodies = 0;
    self->changesDirection = 0;
    self->unkFC = own->unkC4;
    return 1;
}

// 0x82446090
void EntitySceneControlBanjoXGateController_Destroy(Object* object)
{
    InlineArray_Free(&static_cast<EntitySceneControlBanjoXGateController*>(object)->bodies);
}

// 0x82446098
void EntitySceneControlBanjoXGateController_LateStep(Object* object, GameWorld*)
{
    auto* const self = static_cast<EntitySceneControlBanjoXGateController*>(object);
    if (!self->hasFoundBodies)
    {
        self->hasFoundBodies = 1;
        EntitySceneControlBanjoXGateController_FindBodies(self);
    }

    if (self->gateState == kGateMovingBack)
    {
        const float step = WorldStep(self->world);
        self->moveTimeLeft = std::max(self->moveTimeLeft - step, 0.0f);
        bool done = true;
        for (GateEntry* entry = GateBegin(self); entry < GateEnd(self); ++entry)
        {
            const Vec4 target = entry->position;
            float inverseTime = 0.0f;
            if (!AtGateTarget(entry, target))
            {
                done = false;
                inverseTime = 1.0f / (self->moveTimeLeft == 0.0f ? step : self->moveTimeLeft);
            }
            hkpKeyFrameUtility_applyHardKeyFrame(&target, &entry->rotation, inverseTime, entry->body);
        }
        if (done)
            self->gateState = kGateBack;
    }
    else if (self->gateState == kGateMovingOut)
    {
        self->moveTimeLeft = std::max(self->moveTimeLeft - WorldStep(self->world), 0.0f);
        bool done = true;
        for (GateEntry* entry = GateBegin(self); entry < GateEnd(self); ++entry)
        {
            float angles[3];
            QuaternionToAngles(HavokRigidBody_Rotation(entry->body), angles);
            const Vec4 offset = Vector3_RotateByEuler(angles, self->moveOffset);
            const Vec4 target{entry->position.x + offset.x, entry->position.y + offset.y, entry->position.z + offset.z,
                              entry->position.w + offset.w};
            float inverseTime = 0.0f;
            if (!AtGateTarget(entry, target))
            {
                done = false;
                inverseTime = 1.0f / (self->moveTimeLeft == 0.0f ? WorldStep(self->world) : self->moveTimeLeft);
            }
            hkpKeyFrameUtility_applyHardKeyFrame(&target, &entry->rotation, inverseTime, entry->body);
        }
        if (done)
            self->gateState = kGateOut;
    }
    else if (self->gateState == kGateBreak)
    {
        GameWorld* const world = self->world;
        for (GateEntry* entry = GateBegin(self); entry < GateEnd(self); ++entry)
        {
            if (InBreakableParts(world, entry->body))
                BreakOffPartsRegistry_RestoreBody(world->physics.breakOffParts, world->physics.breakOffUtil, world, entry->body);
        }
        EntitySceneControlBanjoXGateController_ChangeDirection(self);
    }

    if (self->changesDirection)
        EntitySceneControlBanjoXGateController_ChangeDirection(self);
}

// 0x82446500
void EntitySceneControlBanjoXGateController_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlBanjoXGateController*>(object);
    const int32_t type = MessageType(message);
    if (type == kObjMsgBanjoChallengeFullyInitialised)
    {
        if (self->world->level->gameRef & self->challengeGroups)
            self->changesDirection = 1;
    }
    else if (type == kObjMsgBanjoChallengeNotifyFinish)
    {
        if (self->world->level->gameRef & self->challengeGroups)
            self->gateState = kGateBreak;
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x82446560
void EntitySceneControlBanjoXGateController_FindBodies(EntitySceneControlBanjoXGateController* self)
{
    const GameWorld* const world = self->world;
    const auto* const avatar = static_cast<const Entity*>(world->background);
    InlineArray found;
    if (self->findsBodiesById)
    {
        InlineArray_Init(&found, sizeof(EntityBodyPart*), 0, 0);
        for (EntityBodyPart* entry = avatar->bodyParts; entry < avatar->bodyPartsEnd; ++entry)
        {
            if (entry->body && HavokEntity_PropertyValue(entry->body, kBodyIdProperty) == self->bodyId)
                *static_cast<EntityBodyPart**>(InlineArray_Push(&found)) = entry;
        }
        for (EntityBodyPart** it = InlineArray_Begin<EntityBodyPart*>(found); it < InlineArray_End<EntityBodyPart*>(found); ++it)
            AddGateBody(self, (*it)->body);
    }
    else
    {
        InlineArray_Init(&found, sizeof(MovingPart*), 0, 0);
        for (MovingPart* entry = avatar->movingParts; entry < avatar->movingPartsEnd; ++entry)
        {
            if (std::strcmp(HavokEntity_Name(entry->body), self->bodyName) == 0)
                *static_cast<MovingPart**>(InlineArray_Push(&found)) = entry;
        }
        for (MovingPart** it = InlineArray_Begin<MovingPart*>(found); it < InlineArray_End<MovingPart*>(found); ++it)
        {
            if (!InBreakableParts(world, (*it)->body))
                AddGateBody(self, (*it)->body);
        }
    }
    InlineArray_Free(&found);
}

// 0x82446838
void EntitySceneControlBanjoXGateController_ChangeDirection(
    EntitySceneControlBanjoXGateController* self)
{
    if (self->gateState == kGateMovingBack || self->gateState == kGateBack)
    {
        self->moveTimeLeft = self->moveTime - self->moveTimeLeft;
        self->gateState = kGateMovingOut;
        SetGateFilters(self, kMovingFilter);
    }
    else if (self->gateState == kGateOut || self->gateState == kGateBreak)
    {
        self->moveTimeLeft = self->moveTime;
        self->gateState = kGateMovingBack;
        SetGateFilters(self, kRestingFilter);
    }
    self->changesDirection = 0;
}

// 0x82445AB8
const ObjectClass* EntitySceneControlBanjoXGateController_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXGateController_GetSize;
        table.init = EntitySceneControlBanjoXGateController_Init;
        table.destroy = EntitySceneControlBanjoXGateController_Destroy;
        table.handleMessage = EntitySceneControlBanjoXGateController_HandleMessage;
        table.lateStep = EntitySceneControlBanjoXGateController_LateStep;
        return table;
    }();
    return &objectClass;
}

// Type 259, police.

namespace
{
constexpr uint32_t kFirstCrimeFlag = 0x6CD;
constexpr uint32_t kCrimeFlags = 8;
constexpr uint32_t kBribedFlag = 0x6E9;
constexpr int32_t kMostPoliceCounter = 229;
constexpr int32_t kJinjo1Tag = 137; // objTag_BanjoX_Actor_Jinjo1
constexpr int32_t kJinjo5Tag = 141; // objTag_BanjoX_Actor_Jinjo5
constexpr int32_t kJiggyTag = 327;  // objTag_BanjoX_ShowDownTown_Jiggy

// The officer a police spawner has out, or null.
Object* Officer(const Entity* spawner)
{
    const InlineArray& officers = spawner->policeSpawner.actorsOut;
    return officers.end == officers.data ? nullptr : *InlineArray_Begin<Object*>(officers);
}

void TellOfficers(const EntitySceneControlBanjoXPolice* self, void* message)
{
    Entity* const* const end = InlineArray_End<Entity*>(self->spawners);
    for (Entity* const* it = InlineArray_Begin<Entity*>(self->spawners); it < end; ++it)
    {
        if (Object* const officer = Officer(*it))
            officer->objectClass->handleMessage(officer, message);
    }
}

// Has the police chase the world's own player's box, or nothing.
void ChasePlayer(GameWorld* world)
{
    Entity* const player = World_GetLocalPlayerActor(world);
    world->level->policeTarget = player ? player->targetBox : nullptr;
}

bool IsJinjo(const Entity* entity)
{
    return entity->tag >= kJinjo1Tag && entity->tag <= kJinjo5Tag;
}

// Whether what's chased stays so: a jinjo goes before all but a jiggy, and a jiggy before a jinjo.
bool KeepsTarget(const TargetBox* target, const TargetBox* other)
{
    if (!target || !target->entity || !other->entity || other->entity->tag == kJiggyTag)
        return false;
    return IsJinjo(other->entity) ? target->entity->tag == kJiggyTag : IsJinjo(target->entity);
}

void SetAlarmLit(const ModelInstanceAttachment* attachment, uint8_t lit)
{
    if (attachment)
        ModelObjectValues_Set(&attachment->instance->objectValues, 0, lit);
}

Animation* AlarmAnimation(const ModelInstanceAttachment* attachment)
{
    return attachment && attachment->animSlots ? attachment->animSlots->slots[0]->eventAnimation : nullptr;
}
} // namespace

// 0x8244DBC8. The Xbox gives its own 288 bytes.
void EntitySceneControlBanjoXPolice_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXPolice);
    sizes->paramsSize = sizeof(EntitySceneControlBanjoXPoliceParams);
}

// 0x8244DBE0
int32_t EntitySceneControlBanjoXPolice_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlBanjoXPolice*>(object);
    const auto* const own = static_cast<const EntitySceneControlBanjoXPoliceParams*>(params);
    self->bribeTimeLeft = 0.0f;
    self->speedLimit = own->speedLimit;
    std::copy_n(own->crimeDialogs, 8, self->crimeDialogs);
    self->mostPoliceDialog = own->mostPoliceDialog;
    self->alarmModel = own->alarmModel;
    self->alarmPartModel = own->alarmPartModel;
    self->alarmStopTime = own->alarmStopTime;
    self->minAlarmPartSpeed = own->minAlarmPartSpeed;
    self->maxAlarmPartSpeed = own->maxAlarmPartSpeed;
    self->alarmRestSpeed = own->alarmRestSpeed;
    self->alarmRunSpeed = own->alarmRunSpeed;
    for (int i = 0; i < 3; ++i)
        std::copy_n(own->bribeTimes[i], 2, self->bribeTimes[i]);
    InlineArray_Init(&self->spawners, sizeof(Entity*), 6, 0);
    return 1;
}

// 0x8244DCE0
void EntitySceneControlBanjoXPolice_Destroy(Object* object)
{
    InlineArray_Free(&static_cast<EntitySceneControlBanjoXPolice*>(object)->spawners);
}

// 0x8244DCE8
void EntitySceneControlBanjoXPolice_Step(Object* object, GameWorld* world, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlBanjoXPolice*>(object);
    WorldClock_CountDown(&world->clock, &self->bribeTimeLeft);
    if (WorldClock_CountDown(&world->clock, &self->chaseTimeLeft))
    {
        WorldMessage message;
        WorldMessage_Init(&message, kObjMsgBanjoActorReturnToPatrol);
        TellOfficers(self, &message);
    }
    if (self->chaseTimeLeft == 0.0f || self->bribeTimeLeft != 0.0f)
        world->level->policeTarget = nullptr;
    if (g_session.hasFirstPlayer)
    {
        Profile* const player = g_session.players[0];
        if (self->bribeTimeLeft == 0.0f)
        {
            if (HasFlag(player, kBribedFlag))
                Player_ClearProgressBit(player, 0, kBribedFlag);
        }
        else if (!HasFlag(player, kBribedFlag))
        {
            Player_SetFlag(player, 0, kBribedFlag, true);
        }
    }

    self->officerCount = 0;
    Entity* const* const end = InlineArray_End<Entity*>(self->spawners);
    for (Entity* const* it = InlineArray_Begin<Entity*>(self->spawners); it < end; ++it)
    {
        if (Officer(*it))
            ++self->officerCount;
    }
    EntitySceneControlBanjoXPolice_UpdateAlarm(self);

    Profile* const player = g_session.players[0];
    if (g_session.hasFirstPlayer && self->officerCount > player->counters[kMostPoliceCounter])
    {
        QueueDialog(world, &self->mostPoliceDialog);
        if (player->counters[kMostPoliceCounter] != self->officerCount)
        {
            player->counters[kMostPoliceCounter] = self->officerCount;
            Player_NoteProgressTime(player);
        }
    }
    if (g_session.hasFirstPlayer && player)
    {
        MapScene* const map = IngameView_GetMapScene(g_app->layoutStack, player);
        if (self->bribeTimeLeft > 0.0f)
        {
            if (map)
            {
                XuiElementSetShow(map->policeActive, 1);
                XuiElementSetShow(map->policeBribed, 1);
            }
            self->chaseTimeLeft = 0.0f;
        }
        else if (map)
        {
            if (self->chaseTimeLeft == 0.0f)
            {
                XuiElementSetShow(map->policeActive, 0);
                XuiElementSetShow(map->policeBribed, 0);
            }
            else
            {
                XuiElementSetShow(map->policeActive, 1);
            }
        }
    }
    self->age += frameTime;
}

// 0x8244DFE8
void EntitySceneControlBanjoXPolice_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlBanjoXPolice*>(object);
    switch (MessageType(message))
    {
    case kObjMsgSceneAvatarRemoved:
    {
        const auto* const removed = static_cast<const WorldMessageAvatarInserted*>(message);
        const TargetBox* const target = removed->world->level->policeTarget;
        if (target && target->entity && target->entity == removed->object)
            ChasePlayer(removed->world);
        Entity** const end = InlineArray_End<Entity*>(self->spawners);
        Entity** const found = std::find(InlineArray_Begin<Entity*>(self->spawners), end, removed->object);
        if (found != end)
            InlineArray_Remove(&self->spawners, found);
        break;
    }
    case kObjMsgSceneBegin:
        EntitySceneControlBanjoXPolice_FindAlarmModels(self, self->world);
        if (Animation* const animation = AlarmAnimation(self->alarm))
            AnimClipNode_SetSpeed(animation, self->alarmRestSpeed);
        break;
    case kObjMsgSceneRigidBodyRemoved:
    {
        const void* const owner = static_cast<const WorldMessageRigidBody*>(message)->owner;
        const TargetBox* const target = self->world->level->policeTarget;
        if (owner && target && target->entity == owner)
            ChasePlayer(self->world);
        break;
    }
    case kObjMsgSceneTargetRemoved:
    {
        const TargetBox* const target = self->world->level->policeTarget;
        if (target && target == static_cast<const WorldMessageTargetRemoved*>(message)->target)
            ChasePlayer(self->world);
        break;
    }
    case kObjMsgBanjoJiggyDisintegrate:
        TellOfficers(self, message);
        break;
    case kObjMsgBanjoShowdownTownGetSpeedLimit:
        static_cast<SpeedLimitMessage*>(message)->speedLimit = self->speedLimit;
        break;
    case kObjMsgBanjoShowdownTownLawBroken:
    {
        auto* const crime = static_cast<WorldMessageLawBroken*>(message);
        if (self->bribeTimeLeft == 0.0f)
        {
            GameWorld* const world = self->world;
            WorldLevel* const level = world->level;
            if (!KeepsTarget(level->policeTarget, crime->target))
                level->policeTarget = crime->target;

            WorldMessageRespondToCrime respond;
            WorldMessage_Init(&respond, kObjMsgBanjoActorRespondToCrime);
            respond.crime = crime->crime;
            respond.offender = crime->offender;
            respond.victim = crime->victim;
            respond.officer = crime->officer;
            respond.target = level->policeTarget;
            respond.duration = 0.0f;
            respond.wasTaken = 0;
            TellOfficers(self, &respond);
            if (respond.wasTaken && !HasFlag(g_session.players[0], crime->crime))
                EntitySceneControlBanjoXPolice_SetFlagAndPlayDialog(self, crime->crime, world);
            self->chaseTimeLeft = std::max(self->chaseTimeLeft, respond.duration);
        }
        crime->wasAnswered = 1;
        break;
    }
    case kObjMsgBanjoShowdownTownCanBribePikelet:
    {
        auto* const bribe = static_cast<CanBribeMessage*>(message);
        bribe->canBribe = self->bribeTimeLeft == 0.0f;
        bribe->hasAnswered = 1;
        break;
    }
    case kObjMsgBanjoShowdownTownPikeletBribed:
        EntitySceneControlBanjoXPolice_OnPikeletBribed(self, message);
        break;
    case kObjMsgBanjoShowdownTownRegisterPoliceSpawnPoint:
    {
        auto* const registered = static_cast<RegisterSpawnPointMessage*>(message);
        *static_cast<Entity**>(InlineArray_Push(&self->spawners)) = registered->spawner;
        registered->hasAnswered = 1;
        break;
    }
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x8244E410
void EntitySceneControlBanjoXPolice_SetFlagAndPlayDialog(EntitySceneControlBanjoXPolice* self, uint32_t flag,
                                                         GameWorld* world)
{
    Player_SetFlag(g_session.players[0], 0, flag, true);
    const uint32_t index = flag - kFirstCrimeFlag;
    QueueDialog(world, index < kCrimeFlags ? &self->crimeDialogs[index] : nullptr);
}

// 0x8244E500
int32_t EntitySceneControlBanjoXPolice_FindAlarmModels(EntitySceneControlBanjoXPolice* self,
                                                                         GameWorld* world)
{
    if (!self->alarmModel)
        return 0;
    const auto* const avatar = reinterpret_cast<const ModelInstance*>(static_cast<Entity*>(world->background)->model);
    const ModelInstanceAttachment* const end = avatar->attachments + avatar->attachmentCount;
    const ModelInstanceAttachment* const alarm =
        std::find_if(static_cast<const ModelInstanceAttachment*>(avatar->attachments), end,
                     [self](const ModelInstanceAttachment& attachment)
                     { return Movie_SameAsset(&attachment.instance->assetId, &self->alarmModel); });
    if (alarm == end)
        return 0;
    self->alarm = alarm;
    if (!(alarm->flags & 0x40000000))
        return 0;

    const ModelInstance* const model = alarm->instance;
    int32_t count = 0;
    for (int32_t i = 0; i < model->attachmentCount; ++i)
    {
        if (Movie_SameAsset(&model->attachments[i].instance->assetId, &self->alarmPartModel) && count < 4)
            self->alarmParts[count++] = &model->attachments[i];
    }
    return 1;
}

// 0x8244E5E8
void EntitySceneControlBanjoXPolice_UpdateAlarm(EntitySceneControlBanjoXPolice* self)
{
    if (self->chaseTimeLeft != 0.0f && !self->isAlarmOn)
    {
        self->isAlarmOn = 1;
        SetAlarmLit(self->alarm, 1);
        for (int i = 0; i < 4; ++i)
        {
            if (!self->alarmParts[i])
                continue;
            SetAlarmLit(self->alarmParts[i], 1);
            self->alarmPartSpeeds[i] = RandomBetween(self->minAlarmPartSpeed, self->maxAlarmPartSpeed);
        }
        self->alarmStopTimeLeft = self->alarmStopTime;
    }
    else if (self->chaseTimeLeft == 0.0f && self->isAlarmOn)
    {
        self->isAlarmOn = 0;
        SetAlarmLit(self->alarm, 0);
        for (const ModelInstanceAttachment* const part : self->alarmParts)
            SetAlarmLit(part, 0);
    }

    float scale = 1.0f;
    if (!self->isAlarmOn)
    {
        WorldClock_CountDown(&self->world->clock, &self->alarmStopTimeLeft);
        scale = Math_Remap(self->alarmStopTimeLeft, 0.0f, self->alarmStopTime, 0.0f, 1.0f);
    }
    for (int i = 0; i < 4; ++i)
    {
        if (Animation* const animation = AlarmAnimation(self->alarmParts[i]))
            AnimClipNode_SetSpeed(animation, self->alarmPartSpeeds[i] * scale);
    }
    if (Animation* const animation = AlarmAnimation(self->alarm))
        AnimClipNode_SetSpeed(animation, Math_Remap(scale, 0.0f, 1.0f, self->alarmRestSpeed, self->alarmRunSpeed));
}

// 0x8244E830
void EntitySceneControlBanjoXPolice_OnPikeletBribed(EntitySceneControlBanjoXPolice* self,
                                                                      void* message)
{
    const int32_t bribe = static_cast<const BribedMessage*>(message)->bribeSize;
    if (bribe >= 1 && bribe <= 3)
        self->bribeTimeLeft = RandomBetween(self->bribeTimes[bribe - 1][0], self->bribeTimes[bribe - 1][1]);
    TellOfficers(self, message);
    Player_SetFlag(g_session.players[0], 0, kBribedFlag, true);
}

// 0x82243280
const ObjectClass* EntitySceneControlBanjoXPolice_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXPolice_GetSize;
        table.init = EntitySceneControlBanjoXPolice_Init;
        table.destroy = EntitySceneControlBanjoXPolice_Destroy;
        table.handleMessage = EntitySceneControlBanjoXPolice_HandleMessage;
        table.step = EntitySceneControlBanjoXPolice_Step;
        return table;
    }();
    return &objectClass;
}

// Type 260, scriptLauncher.

// 0x8244E948. The Xbox gives its own 120 bytes.
void EntitySceneControlBanjoXScriptLauncher_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXScriptLauncher);
    sizes->paramsSize = sizeof(EntitySceneControlBanjoXScriptLauncherParams);
}

// 0x8244E9E8
int32_t EntitySceneControlBanjoXScriptLauncher_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlBanjoXScriptLauncher*>(object);
    const auto* const own = static_cast<const EntitySceneControlBanjoXScriptLauncherParams*>(params);
    self->startScript = own->startScript;
    self->finishScript = own->finishScript;
    return 1;
}

// 0x8244EA08
void EntitySceneControlBanjoXScriptLauncher_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlBanjoXScriptLauncher*>(object);
    const int32_t type = MessageType(message);
    if (type == kObjMsgBanjoChallengeFullyInitialised || type == kObjMsgBanjoChallengeNotifyFinish)
    {
        const AssetId* const id = type == kObjMsgBanjoChallengeFullyInitialised ? &self->startScript : &self->finishScript;
        GameWorld* const world = self->world;
        if (void* const script = *id ? Asset_Get(id, 0) : nullptr)
        {
            World_PushScriptOnNewStack(world, script, 1);
            WorldScriptRequests_NoteStartedScript(&world->scriptRequests, script, id);
        }
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x8244E960
const ObjectClass* EntitySceneControlBanjoXScriptLauncher_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXScriptLauncher_GetSize;
        table.init = EntitySceneControlBanjoXScriptLauncher_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntitySceneControlBanjoXScriptLauncher_HandleMessage;
        return table;
    }();
    return &objectClass;
}

// Type 264, water.

// 0x824505D8. The Xbox gives its own 140 bytes; type 265, spiralMountFatBanjo, gives them too.
void EntitySceneControlBanjoXWater_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXWater);
    sizes->paramsSize = sizeof(EntitySceneControlBanjoXWaterParams);
}

// 0x82450678
int32_t EntitySceneControlBanjoXWater_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlBanjoXWater*>(object);
    const auto* const own = static_cast<const EntitySceneControlBanjoXWaterParams*>(params);
    self->challengeLevel = own->challengeLevel;
    self->waterEntry = own->waterEntry;
    self->changeRate = own->changeRate;
    self->challengeGroups = own->challengeGroups;
    self->restLevel = own->restLevel;
    self->movesSecondLayer = own->movesSecondLayer;
    return 1;
}

// 0x824506B8
void EntitySceneControlBanjoXWater_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlBanjoXWater*>(object);
    const GameWorld* const world = self->world;
    const int32_t layer = self->movesSecondLayer != 0;
    switch (MessageType(message))
    {
    case kObjMsgSceneBegin:
        if (self->restLevel != 0.0f)
            LevelWater_SetLayerLevel(world->water, self->waterBody, layer, self->restLevel, 10000.0f, 2);
        break;
    case kObjMsgBanjoChallengeObjectsInitialised:
        if (world->level->gameRef & self->challengeGroups)
        {
            self->waterBody = LevelWater_FindBodyForSheet(world->water, self->waterEntry);
            LevelWater_SetLayerLevel(world->water, self->waterBody, layer, self->challengeLevel, self->changeRate, 0);
        }
        break;
    case kObjMsgBanjoChallengeNotifyFinish:
        if (world->level->gameRef & self->challengeGroups)
            LevelWater_SetLayerLevel(world->water, self->waterBody, layer, self->restLevel, self->changeRate, 2);
        break;
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x824505F0
const ObjectClass* EntitySceneControlBanjoXWater_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXWater_GetSize;
        table.init = EntitySceneControlBanjoXWater_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntitySceneControlBanjoXWater_HandleMessage;
        return table;
    }();
    return &objectClass;
}
