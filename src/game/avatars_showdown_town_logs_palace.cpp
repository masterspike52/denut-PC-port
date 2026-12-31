#include "game/avatars_showdown_town_logs_palace.h"

#include "assets/d3d_texture.h"
#include "core/caff.h"
#include "core/io/file_manager.h"
#include "core/memory.h"
#include "game/achievements.h"
#include "game/anim_events.h"
#include "game/avatar_callouts.h"
#include "game/avatars_showdown_town.h"
#include "game/avatars_showdown_town_util.h"
#include "game/dialog_camera.h"
#include "game/draw_context.h"
#include "game/hud_indicators.h"
#include "game/level_elements.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/post_process.h"
#include "game/render_frame.h"
#include "game/script_conditions.h"

using namespace showdown_town;

namespace
{
constexpr int32_t kMsgGeneralReset = 3;    // objMsgId_General_Reset
constexpr int32_t kMsgGetSphereDock = 285; // objMsgId_Banjo_ShowdownTown_GetSphereDock

struct MessageGetSphereDock : WorldMessage // 12 bytes on the Xbox
{
    uint32_t gameFlag; // 0x04, the flag it's for
    Object* dock;      // 0x08, the answer: the dock
};

constexpr int32_t kJiggiesCounter = 57; // counters index 57, offset 0xE4
constexpr uint8_t kObjects = 5;
constexpr uint8_t kFourthObject = 3; // not to be had once kFlagFourthTaken is set
constexpr uint32_t kFlagFourthTaken = 1664;
constexpr uint32_t kFlagOpen = 1703;
constexpr uint32_t kFlagFirstComesBack = 1704;
constexpr uint32_t kFlagWithoutProperty = 1816;
constexpr uint32_t kPropertyFlag = 0x201B;

constexpr int32_t kTypeLog = 147;
constexpr int32_t kFirstDockType = 354;
constexpr int32_t kLastDockType = 359;

constexpr int32_t kCalloutActivated = 9;
constexpr int32_t kIndicatorObject = 122;
constexpr int32_t kIndicatorDock = 123;
constexpr float kAchievementHeight = 160.0f;
constexpr uint32_t kAchievementHigh = 32;

constexpr uint32_t kPictureSize = 192;
constexpr uint32_t kPictureFormat = 0x18280186;
constexpr uint32_t kPictureBytes = kPictureSize * kPictureSize * 4;

constexpr int32_t kWorldObjectBucket = 32;
constexpr uint32_t kPosedFlag = 0x40000; // of drawFlags

EntityAvatarLOGsPalaceState& Palace(Entity* entity)
{
    return entity->logsPalace;
}

ModelInstance* Model(Entity* entity)
{
    return reinterpret_cast<ModelInstance*>(entity->model);
}

uint32_t Jiggies()
{
    return static_cast<uint32_t>(g_session.players[0]->counters[kJiggiesCounter]);
}

bool FourthIsTaken(const EntityAvatarLOGsPalaceState& own)
{
    return own.stage == kFourthObject && PlayerHasFlag(kFlagFourthTaken);
}

// Whether the bolt head can bring out the next object.
bool IsReady(const EntityAvatarLOGsPalaceState& own)
{
    return PlayerHasFlag(kFlagOpen) && own.stage != kObjects && !FourthIsTaken(own) &&
           Jiggies() >= own.stages[own.stage].requiredJiggies;
}

bool GroupRuns(const GameWorld* world)
{
    return !world->holds.holdCounts[1] && world->holds.releaseTimers[1] <= 0.0f;
}

bool PlayerHas(Entity* avatar, Entity* object)
{
    if (reinterpret_cast<const void*>(avatar->carriedEntity) == object)
        return true;
    if (!avatar->ride)
        return false;
    WorldMessageCheckInContainer message{};
    WorldMessage_Init(&message, kObjMsgBanjoVehicleCheckInContainer);
    message.object = object;
    avatar->ride->objectClass->handleMessage(reinterpret_cast<Object*>(avatar->ride), &message);
    return message.isInside != 0;
}

// Adds a 0x4700 entry over the level's shape with id 1.
void AddShapeEntry(GameWorld* world)
{
    constexpr uint16_t kShapeId = 1;
    const LevelShape* shape = world->levelShapes.begin;
    while (shape < world->levelShapes.end && shape->id != kShapeId)
        ++shape;
    if (shape >= world->levelShapes.end)
        return;
    Vec4 position{}; // left as it was on the Xbox for a type past the polygon's
    if (shape->type <= kLevelShapePolygon)
        position = shape->center;
    position.y += 1.5f;
    auto* const entry = static_cast<LevelPlace*>(InlineArray_Push(&world->level->places));
    entry->position = position;
    entry->rotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    entry->tag = 0x400;
    entry->placeId = static_cast<uint32_t>(world->level->nextPlaceId++);
    entry->kind = 0;
    entry->avatar = nullptr;
    entry->isUsed = 0;
}

void SceneBegun(Entity* entity)
{
    EntityAvatarLOGsPalaceState& own = Palace(entity);
    Entity_RegisterBoltHead(entity, 1, 1, 0, 10.0f, 0.0f, 0);
    own.isBoltHeadActive = 1;
    if (own.stage != kObjects)
    {
        if (!own.stageObject && IsReady(own))
            EntityAvatarShowDownTownLOGsPalace_SpawnStageObject(entity);
        own.wasObjectWoken = 0;
        own.hasLeftPlace = 0;
        EntityAvatarShowDownTownLOGsPalace_TagObjectBody(entity);
    }
    if (!own.stageObject)
    {
        Entity_SetBoltHeadActive(entity, 0);
        own.isBoltHeadActive = 0;
    }
    AddShapeEntry(entity->world);
}

Matrix44 Projection(float scale, float z, float w)
{
    return Matrix44{
        {{scale, 0.0f, 0.0f, 0.0f}, {0.0f, scale, 0.0f, 0.0f}, {0.0f, 0.0f, z, -1.0f}, {0.0f, 0.0f, w, 0.0f}}};
}
} // namespace

// 0x82423410
void EntityAvatarShowDownTownLOGsPalace_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarShowDownTownLOGsPalaceParams);
}

// 0x8224AD58
const ObjectClass* EntityAvatarShowDownTownLOGsPalace_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarShowDownTownLOGsPalace_GetSize;
        table.init = EntityAvatarShowDownTownLOGsPalace_Init;
        table.destroy = EntityAvatarShowDownTownLOGsPalace_Destroy;
        table.handleMessage = EntityAvatarShowDownTownLOGsPalace_HandleMessage;
        table.step = EntityAvatarShowDownTownLOGsPalace_Step;
        table.stepAfterPhysics = EntityAvatarShowDownTownLOGsPalace_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82423428
int32_t EntityAvatarShowDownTownLOGsPalace_Init(Object* object, const ObjCreateParams* createParams)
{
    constexpr uint16_t kTaskIdMask = 0x1FFF;
    constexpr uint16_t kTaskKindObject = 0x4000; // with no id
    constexpr uint16_t kTaskInFrame = 0x8000;
    Entity* const entity = AsEntity(object);
    const auto* const params = static_cast<const EntityAvatarShowDownTownLOGsPalaceParams*>(createParams);
    EntityAvatarLOGsPalaceState& own = Palace(entity);
    auto* const world = reinterpret_cast<GameWorld*>(Caff_Pointer(params->worldAddress));
    if (const WorldPendingTask* const task = world->pendingTask)
    {
        const auto* entry = InlineArray_Begin<const WorldPendingTaskPlacement>(task->placements);
        const auto* const end = InlineArray_End<const WorldPendingTaskPlacement>(task->placements);
        while (entry < end && ((entry->elementIdAndKind & kTaskIdMask) || (entry->elementIdAndKind & ~kTaskIdMask) != kTaskKindObject))
            ++entry;
        if (entry < end)
        {
            own.leftPosition = Vec4{entry->position[0], entry->position[1], entry->position[2], 0.0f};
            own.leftRotation = Quaternion_Decompress32(&entry->rotation);
            if (entry->ageAndInFrame & kTaskInFrame)
                WorldPendingTask_MoveToPlayerFrame(world, task, &own.leftPosition, &own.leftRotation);
            own.hasLeftPlace = 1;
        }
    }
    for (int32_t i = 0; i < kObjects; ++i)
    {
        own.stages[i].gameFlag = GameFlagByName(params->stages[i].gameFlagName);
        own.stages[i].objectAsset = params->stages[i].objectAsset;
        own.stages[i].enoughJiggiesDialog = params->stages[i].enoughJiggiesDialog;
        own.stages[i].requiredJiggies = params->stages[i].requiredJiggies;
    }
    own.stage = 0;
    while (own.stage < kObjects && PlayerHasFlag(own.stages[own.stage].gameFlag))
        ++own.stage;

    if (ModelInstance* const model = Model(entity))
    {
        D3DTexture header;
        own.portraitTexture = *PostProcess_LargeBufferTexture(&header, kPictureSize, kPictureSize, kPictureFormat,
                                                    g_largeBufferSize - kPictureBytes, nullptr);
        model->renderGraph->attachmentTexture = &own.portraitTexture;
        own.portrait = new PalaceLogPortrait(world, entity, &own.portraitTexture);
    }
    return 1;
}

// 0x82423640
void EntityAvatarShowDownTownLOGsPalace_Destroy(Object* object)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarLOGsPalaceState& own = Palace(entity);
    if (ModelInstance* const model = Model(entity))
        model->renderGraph->attachmentTexture = nullptr;
    if (own.portrait)
    {
        own.portrait->texture = nullptr;
        own.portrait->isDone = 1;
        own.portrait = nullptr;
    }
}

// 0x82423678. The first object comes back by itself with kFlagFirstComesBack.
void EntityAvatarShowDownTownLOGsPalace_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarLOGsPalaceState& own = Palace(entity);
    if (own.isBoltHeadActive && FourthIsTaken(own))
    {
        Entity_SetBoltHeadActive(entity, 0);
        own.isBoltHeadActive = 0;
    }
    EntityAvatarShowDownTownLOGsPalace_UpdateIndicators(entity, world);
    const Entity* const avatar = World_GetLocalPlayerActor(world);
    Profile* const player = avatar ? avatar->player : nullptr;
    if (player)
    {
        if (avatar->position.y > kAchievementHeight)
            Player_AwardAchievement(player, kAchievementHigh);
        const uint8_t flags = player->flags->data[kFlagFirstComesBack >> 3];
        if (!own.stageObject && !own.stage && (flags & (1u << (kFlagFirstComesBack & 7))) && GroupRuns(world))
            EntityAvatarShowDownTownLOGsPalace_SpawnStageObject(entity);
    }
    avatar_Step(entity, world);
}

// 0x82423788
void EntityAvatarShowDownTownLOGsPalace_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarLOGsPalaceState& own = Palace(entity);
    if (own.stageObject && own.stageObject->world && !own.wasObjectWoken)
    {
        hkpEntity_Activate(own.stageObject->rigidBody);
        own.wasObjectWoken = 1;
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x82423800
void EntityAvatarShowDownTownLOGsPalace_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarLOGsPalaceState& own = Palace(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgGeneralActivate:
        if (own.stage != kObjects)
        {
            EntityAvatarShowDownTownLOGsPalace_SpawnStageObject(entity);
            Entity_RunCallouts(entity, kCalloutActivated, nullptr);
        }
        break;
    case kMsgGeneralReset:
    case kObjMsgBanjoJiggyBanked:
        EntityAvatarShowDownTownLOGsPalace_UpdateStage(entity);
        if (!own.stageObject && own.stage != kObjects && own.stages[own.stage].requiredJiggies == Jiggies() &&
            own.stages[own.stage].enoughJiggiesDialog)
            WorldScriptRequests_RequestScript(&entity->world->scriptRequests, &own.stages[own.stage].enoughJiggiesDialog, 2);
        break;
    case kObjMsgAvatarSerialise:
        if (own.stageObject && !FourthIsTaken(own))
        {
            const Vec4 position = own.stageObject->position;
            const Vec4 rotation = own.stageObject->rotation;
            const auto inContainer =
                static_cast<uint16_t>(World_IsEntityInVehicleContainer(own.stageObject->world, own.stageObject));
            WorldPendingTask_AddPlacement(static_cast<const WorldMessageSerialise*>(message)->task, &position, &rotation, 2,
                                 inContainer, 0, 0);
        }
        break;
    case kObjMsgSceneAvatarInserted:
        if (own.stageObject && static_cast<const WorldMessageAvatarInserted*>(message)->object == own.stageObject)
        {
            EntityAvatarShowDownTownLOGsPalace_TagObjectBody(entity);
            Entity_RunCallouts(own.stageObject, kCalloutActivated, nullptr);
        }
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (removed == own.stageObject)
            own.stageObject = nullptr;
        if (removed == entity && own.stageObject)
        {
            Entity_RemoveWithChildren(own.stageObject, 0);
            own.stageObject = nullptr;
        }
        break;
    }
    case kObjMsgSceneBegin:
        SceneBegun(entity);
        break;
    case kObjMsgBanjoBoltHeadActivated:
        if (own.stage != kObjects)
            EntityAvatarShowDownTownLOGsPalace_SpawnStageObject(entity);
        break;
    case kObjMsgBanjoShowdownTownCraneGlobeIsOnMagnet:
        own.isGlobeOnMagnet = 1;
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82423BC0. It goes where the world's pending task had it, or else to its place on the palace.
bool EntityAvatarShowDownTownLOGsPalace_SpawnStageObject(Entity* entity)
{
    constexpr Vec4 kOffset{23.93f, 8.93f, 3.8f, 0.0f};
    EntityAvatarLOGsPalaceState& own = Palace(entity);
    EntityAvatarShowDownTownLOGsPalace_UpdateStage(entity);
    if (own.stageObject)
    {
        Entity_RemoveWithChildren(own.stageObject, 0);
        own.stageObject = nullptr;
    }
    // Once all are done the Xbox reads an asset id past stages, which is isObjectIndicatorShown.
    if (FourthIsTaken(own) || own.stage >= kObjects)
        return false;
    auto* const params = static_cast<AvatarParams*>(Asset_AllocCopy(&own.stages[own.stage].objectAsset));
    if (!params)
        return false;

    Vec4 position;
    float angles[3];
    if (own.hasLeftPlace)
    {
        position = own.leftPosition;
        QuaternionToAngles(own.leftRotation, angles);
        own.hasLeftPlace = 0;
    }
    else
    {
        position = Vec4_Add(entity->position, kOffset);
        QuaternionToAngles(entity->rotation, angles);
        if (Entity_GetParentKind(entity))
        {
            float parent[3];
            Euler_FromMatrixNormalized(parent, entity->attachment->parentFrame);
            for (int32_t i = 0; i < 3; ++i)
                angles[i] += parent[i];
        }
    }
    params->position[0] = position.x;
    params->position[1] = position.y;
    params->position[2] = position.z;
    params->anglesAndScale[0] = angles[0];
    params->anglesAndScale[1] = angles[1];
    params->anglesAndScale[2] = angles[2];
    params->worldAddress = Caff_Address(entity->world);
    own.stageObject = AsEntity(Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr));
    Mem_Free(params);
    return own.stageObject != nullptr;
}

// 0x824240D8. Its bolt head is active while the next object can be had.
bool EntityAvatarShowDownTownLOGsPalace_UpdateStage(Entity* entity)
{
    EntityAvatarLOGsPalaceState& own = Palace(entity);
    bool moved = false;
    if (own.stage != kObjects && PlayerHasFlag(own.stages[own.stage].gameFlag))
    {
        own.stageObject = nullptr;
        ++own.stage;
        moved = true;
    }
    const int32_t ready = IsReady(own);
    Entity_SetBoltHeadActive(entity, ready);
    own.isBoltHeadActive = ready;
    return moved;
}

// 0x824241C0
void EntityAvatarShowDownTownLOGsPalace_TagObjectBody(Entity* entity)
{
    const EntityAvatarLOGsPalaceState& own = Palace(entity);
    void* const body = own.stageObject ? own.stageObject->rigidBody : nullptr;
    if (!body)
        return;
    const uint32_t flag = own.stage < kObjects ? own.stages[own.stage].gameFlag : 0;
    if (flag != kFlagWithoutProperty)
        hkpWorldObject_AddProperty(body, kPropertyFlag, flag);
    hkpWorldObject_AddProperty(body, 0x201D, 1);
    hkpWorldObject_AddProperty(body, 0x2023, 1);
}

// 0x82424270
void EntityAvatarShowDownTownLOGsPalace_UpdateIndicators(Entity* entity, GameWorld* world)
{
    EntityAvatarLOGsPalaceState& own = Palace(entity);
    Entity* const avatar = World_GetLocalPlayerActor(world);
    if (!avatar)
        return;
    HudIndicatorSet* const set = world->level->indicators.levelSet;
    const bool shown = own.stageObject && GroupRuns(world);
    const bool held = shown && PlayerHas(avatar, own.stageObject);
    if (held)
    {
        if (!own.isDockIndicatorShown)
        {
            MessageGetSphereDock message{};
            WorldMessage_Init(&message, kMsgGetSphereDock);
            message.gameFlag = own.stages[own.stage].gameFlag;
            auto* const end = InlineArray_End<WorldObjectEntry>(world->objects);
            for (auto* entry = InlineArray_Begin<WorldObjectEntry>(world->objects); entry < end; ++entry)
            {
                if (entry->type >= kFirstDockType && entry->type <= kLastDockType)
                    entry->object->HandleMessage(&message);
            }
            if (message.dock)
            {
                own.sphereDock = message.dock;
                HudIndicators_Add(world, set, avatar->player, own.sphereDock, nullptr, kIndicatorDock, 1, 0, nullptr,
                                  false);
                own.isDockIndicatorShown = 1;
            }
        }
    }
    else if (own.isDockIndicatorShown)
    {
        if (own.sphereDock)
            HudIndicators_Remove(set, avatar->player, own.sphereDock, nullptr);
        own.sphereDock = nullptr;
        own.isDockIndicatorShown = 0;
    }

    auto* const indicated = reinterpret_cast<Object*>(own.stageObject);
    if (shown && !held)
    {
        if (!own.isObjectIndicatorShown)
        {
            HudIndicators_Add(world, set, avatar->player, indicated, nullptr, kIndicatorObject, 1, 0, nullptr, false);
            own.isObjectIndicatorShown = 1;
        }
    }
    else if (own.isObjectIndicatorShown)
    {
        if (indicated)
            HudIndicators_Remove(set, avatar->player, indicated, nullptr);
        own.isObjectIndicatorShown = 0;
    }
}

// 0x82549AF0
int32_t World_IsEntityInVehicleContainer(GameWorld* world, Entity* object)
{
    WorldMessageCheckInContainer message{};
    WorldMessage_Init(&message, kObjMsgBanjoVehicleCheckInContainer);
    message.object = object;
    message.objectType = 0;
    const InlineArray& entities = world->level->vehicles;
    Entity** const end = InlineArray_End<Entity*>(entities);
    for (Entity** entity = InlineArray_Begin<Entity*>(entities); entity < end; ++entity)
        (*entity)->objectClass->handleMessage(reinterpret_cast<Object*>(*entity), &message);
    return message.isInside;
}

// 0x823040F0. Without an actor for LOG it sees him from three in front.
PalaceLogPortrait::PalaceLogPortrait(GameWorld* world, Entity* entity, D3DTexture* texture)
    : LinkedWorldObject(world, kWorldObjectBucket), palace(entity), texture(texture), actorType(kTypeLog), unk5C{}, isDone(0),
      unkE4{}, slotValues{}
{
    float sine;
    float cosine;
    if (LoadedDialogActor* const actor = LoadedDialogActor_CreateForObjectType(kTypeLog))
    {
        const auto* const asset = static_cast<const DialogActorAsset*>(actor->asset);
        const Vec4 eye{asset->faceCameraPosition[0], asset->faceCameraPosition[1], -asset->faceCameraPosition[2], 0.0f};
        view = Matrix44_LookTo(eye, Vec4{eye.x, 0.0f, eye.z, 0.0f}, kUnitY);
        Math_SinCosWrapped(&sine, &cosine, asset->verticalFov * 0.5f);
        const float z = asset->farPlane / (asset->nearPlane - asset->farPlane);
        projection = Projection(cosine / sine, z, z * asset->nearPlane);
        if (--actor->referenceCount == 0)
        {
            Asset_Release(actor->asset);
            Mem_Free(actor);
        }
    }
    else
    {
        const Vec4 eye{0.0f, 0.0f, -3.0f, 0.0f};
        view = Matrix44_LookTo(eye, eye, kUnitY);
        Math_SinCosWrapped(&sine, &cosine, 0.2f);
        projection = Projection(cosine / sine, -1.001001f, -0.1001001f);
    }
    center = Vec4_Through(entity->sphereCentre, entity->transform);
    radius = entity->sphereRadius * entity->modelScale * entity->scaleZ;
    flags = 2;
}

// 0x82304448
PalaceLogPortrait::~PalaceLogPortrait() = default;

// 0x821C2658
int32_t PalaceLogPortrait::Update(float, int32_t index)
{
    Values& values = slotValues[index];
    Entity* log = nullptr;
    auto* const end = InlineArray_End<WorldObjectEntry>(world->objects);
    for (auto* entry = InlineArray_Begin<WorldObjectEntry>(world->objects); entry < end; ++entry)
    {
        if (entry->type == actorType)
        {
            log = reinterpret_cast<Entity*>(entry->object);
            break;
        }
    }
    if (!log)
    {
        values.entryCount = 0;
        return isDone;
    }

    log->drawFlags |= kPosedFlag;
    values.entryCount = log->world && ModelDrawEntry_FillFromEntity(&values.modelEntry, log, 0.0f) ? 1 : 0;
    if (values.entryCount > 0)
    {
        values.modelEntry.transform = g_identityMatrix;
        values.modelEntry.transform.r[3].y -= 0.5f;
        values.modelEntry.transform.r[3].z += 1.0f;
    }
    values.centre = Vec4_Scaled(log->sphereCentre, log->modelScale * log->scaleZ);
    values.radius = log->sphereRadius * log->modelScale * log->scaleZ;
    return isDone;
}

// 0x823044A0
void PalaceLogPortrait::PrepareDraw(const RenderFrameMessage* message, int32_t slot)
{
    Values& values = slotValues[slot];
    if (values.entryCount <= 0)
        return;
    DrawContext* const context = message->drawContext;
    const Matrix44 savedView = context->view;
    DrawContext_SetView(context, &view);
    const Matrix44 savedProjection = context->projection;
    DrawContext_SetProjection(context, &projection);
    Vec4 frame[3];
    DrawContext_GetSphereFrame(values.radius, 0.0f, context, frame, values.centre);
    ModelDrawEntries_DrawToTexture(&values.modelEntry, values.entryCount, frame, message, texture, 0, 0, nullptr, 0);
    DrawContext_SetView(context, &savedView);
    DrawContext_SetProjection(context, &savedProjection);
}

// 0x82304578
void PalaceLogPortrait::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    if (base->type != kObjMsgSceneAvatarRemoved || !palace ||
        static_cast<const WorldMessageAvatarInserted*>(base)->object != palace)
        return;
    palace = nullptr;
    texture = nullptr;
    isDone = 1;
}
