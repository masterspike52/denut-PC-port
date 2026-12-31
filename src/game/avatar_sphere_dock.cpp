#include "game/avatar_sphere_dock.h"

#include <algorithm>
#include <cstring>
#include <iterator>

#include "assets/d3d_texture.h"
#include "core/asset_id.h"
#include "core/asset_key.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/asset_database.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/math.h"
#include "core/thread_context.h"
#include "game/achievements.h"
#include "game/anim_layers.h"
#include "game/animation.h"
#include "game/asset_handlers.h"
#include "game/avatar_callouts.h"
#include "game/avatar_projectile.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_showdown_town.h"
#include "game/cutscene.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/entity_phantom.h"
#include "game/game_callback3.h"
#include "game/game_mode.h"
#include "game/level_script.h"
#include "game/magnetic_action.h"
#include "game/props.h"
#include "game/session.h"
#include "game/vehicle_messages.h"
#include "game/world_query.h"
#include "game/worlds.h"

using namespace avatars_misc;

namespace
{
enum State : uint32_t
{
    kWaiting,
    kDrawingIn,
    kMoving,
    kDone,
};

// What the next Slot6 has to do.
constexpr uint32_t kAddBall = 1;
constexpr uint32_t kRemoveAction = 2;
constexpr uint32_t kFindBall = 4;

constexpr int32_t kMsgGeneralReset = 3;    // objMsgId_General_Reset
constexpr int32_t kMsgGetSphereDock = 285; // objMsgId_Banjo_ShowdownTown_GetSphereDock
constexpr int32_t kToldTypes[2] = {307, 337};
constexpr int32_t kCalloutBallFound = 9;
constexpr int32_t kCalloutDone = 195;
constexpr int32_t kCalloutBallIn = 237;
constexpr uint32_t kEntityAttachable = 0x10; // in bodyFlags
constexpr float kRadiusOnceMoving = 10.0f;
constexpr float kRise = 8.5f;

struct MessageGetSphereDock : WorldMessage // 12 bytes on the Xbox
{
    uint32_t gameFlag; // 0x04, the flag it's for
    Entity* dock;      // 0x08, the answer: the dock
};

EntityAvatarSphereDockState& Fields(Entity* entity)
{
    return entity->sphereDock;
}

// What the entity's first animation slot plays, or null.
const Animation* Playing(const Entity* entity)
{
    return entity->animSlots ? entity->animSlots->slots[0]->animation : nullptr;
}

bool HeldStill(const Entity* entity)
{
    return entity->animSlots && entity->animSlots->slots[0]->isHeldStill;
}

// Sets the dock's flag, and gives the achievement that goes with it.
void SetFlag(uint32_t flag)
{
    if (!flag)
        return;
    Profile* const player = g_session.players[0];
    Player_SetFlag(player, 0, flag, true);
    if (!player)
        return;
    switch (flag)
    {
    case 1810:
        Player_AwardAchievement(player, 4);
        break;
    case 1811:
        Player_AwardAchievement(player, 3);
        break;
    case 1812:
        Player_AwardAchievement(player, 2);
        break;
    case 1814:
        Player_AwardAchievement(player, 6);
        break;
    case 1816:
        Player_AwardAchievement(player, 5);
        break;
    default:
        break;
    }
}

void TellOthers(const Entity* entity)
{
    VehicleMessageInt message;
    WorldMessage_Init(&message, kMsgGeneralReset);
    for (const int32_t type : kToldTypes)
        World_SendToObjectsOfType(entity->world, &message, type);
}

// Gives its own body the shape it has once done.
void UseOpenShape(Entity* entity)
{
    void* const body = entity->rigidBody;
    auto* const shape = reinterpret_cast<HavokReferencedObject*>(Caff_Pointer(Fields(entity).doneShape->mainObject));
    HavokRigidBody_SetShape(body, shape);
    hkpWorld_UpdateCollisionFilterOnEntity(HavokEntity_World(body), body, 0, 1);
    hkpEntity_Activate(body);
}

// Has the ball's model rest on the locator, turned the way that points.
void PlaceModel(EntityAvatarSphereDockState& own)
{
    float angles[3] = {};
    Vector3_ToPitchYaw(&angles[0], &angles[1], own.globeDirection);
    own.shownBallTransform = Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromEuler(angles)));
    const Vec4 position = Vec4_AddScaled(own.globePosition, kUnitY, own.shownBallRadius);
    own.shownBallTransform.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
}

// The radius of the model's bounding sphere.
float ModelRadius(const ModelInstance* model)
{
    constexpr int kSizeSlot = 5;
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
    float radius;
    std::memcpy(&radius, static_cast<const uint8_t*>(chunks->chunks[kSizeSlot]) + 0x10, sizeof(radius));
    return radius;
}

// The first ball of its type in the phantom that nothing stands before, or null.
Entity* FindBall(Entity* entity)
{
    EntityAvatarSphereDockState& own = Fields(entity);
    projectile::Query query(entity->world);
    Entity* const* const end = InlineArray_End<Entity*>(own.reachPhantom.entities);
    for (Entity* const* ball = InlineArray_Begin<Entity*>(own.reachPhantom.entities); ball < end; ++ball)
    {
        Vec4 to = (*ball)->position;
        if ((*ball)->tag == own.ballType && WorldQuery_CastRay(query.entry, &own.globePosition, &to, 0xFFFFFFFF, 0, 0) &&
            query.entry->resultCount == 1 && query.First(0).entity == *ball)
            return *ball;
    }
    return nullptr;
}

// Moves the second body to its place, and takes it out of the world once that's over.
void StepBody(Entity* entity, GameWorld* world)
{
    EntityAvatarSphereDockState& own = Fields(entity);
    own.carrierStayTimeLeft = std::max(own.carrierStayTimeLeft - entity->frameTime, 0.0f);
    void* const body = own.carrierBody;
    if (!body)
        return;
    if (own.isCarrierMoving && own.carrierStayTimeLeft > 0.0f)
    {
        if (!HavokEntity_World(body))
            WorldPhysics_AddBody(&world->physics, body, 1);
        own.carrierPosition = HavokRigidBody_GetCurrentPosition(body);
        own.carrierMoveTimeLeft = std::max(own.carrierMoveTimeLeft - entity->frameTime, 0.0f);
        const Vec4 target = own.carrierTarget;
        hkpKeyFrameUtility_applyHardKeyFrame(&target, &kIdentityRotation, own.carrierMoveTimeLeft > 0.0f ? 1.0f / own.carrierMoveTimeLeft : 0.0f, body);
    }
    else if (HavokEntity_World(body) && own.carrierStayTimeLeft == 0.0f)
    {
        WorldPhysics_RemoveBody(&world->physics, world, body, 0);
        if (own.doneShape)
            UseOpenShape(entity);
        own.carrierMoveTimeLeft = 0.0f;
        own.isCarrierMoving = 0;
    }
}

void AvatarRemoved(Entity* entity, const WorldMessageAvatarInserted& removed)
{
    EntityAvatarSphereDockState& own = Fields(entity);
    EntityPhantom_DropEntity(&own.reachPhantom, removed.object);
    if (removed.object == entity)
    {
        EntityPhantom_TearDown(&own.reachPhantom);
        if (own.magnetAction)
        {
            HavokArrayAction_RemoveAndClear(own.magnetAction);
            HavokReferencedObject_RemoveReference(own.magnetAction);
            own.magnetAction = nullptr;
        }
        if (own.carrierBody)
        {
            if (HavokEntity_World(own.carrierBody))
                WorldPhysics_RemoveBody(&removed.world->physics, removed.world, own.carrierBody, 1);
            hkReferencedObject_removeReference(own.carrierBody);
            own.carrierBody = nullptr;
        }
    }
    if (own.ball && removed.object == own.ball)
    {
        if (own.magnetAction)
            HavokArrayAction_RemoveBody(own.magnetAction, own.ball->rigidBody);
        own.ball = nullptr;
    }
}

void Inserted(Entity* entity)
{
    constexpr float kLength = 4.0f;
    constexpr float kRadius = 4.6f;
    constexpr uint32_t kPhantomFilter = 2;
    constexpr uint32_t kFlagProperty = 0x201B;
    constexpr uint32_t kBodyFilter = 3;
    EntityAvatarSphereDockState& own = Fields(entity);
    own.globeLocator = LocatorList_FindByName(&Model(entity)->effects, "GameGlobeLocator");
    if (own.globeLocator && own.state != kDone)
    {
        const Vec4 offset = own.globeLocator->position;
        EntityPhantom_SetUpCylinder(&own.reachPhantom, entity, kLength, kRadius, nullptr, &offset, 0, kPhantomFilter);
        EntityPhantom_AddToWorld(&own.reachPhantom);
    }
    void* const body = entity->rigidBody;
    if (!body)
        return;
    if (own.state == kDone && own.doneShape)
        UseOpenShape(entity);
    hkpWorldObject_AddProperty(body, kFlagProperty, own.gameFlag);
    HavokEntity_SetFilterInfo(body, kBodyFilter);
}

void SceneBegun(Entity* entity)
{
    constexpr Vec4 kDown = {0.0f, -1.0f, 0.0f, 0.0f};
    EntityAvatarSphereDockState& own = Fields(entity);
    EntityAvatarSphereDock_FindGlobePlace(entity);
    if (own.isGlobePlaceKnown)
    {
        own.magnetAction = NewAction<HavokActionMagnetic>(own.globePosition, kDown, 0.1f, 4000.0f, 10.0f, 10.0f);
        own.magnetAction->skipsAxisSide = 0;
        if (own.carrierBody)
        {
            own.carrierStart = Vec4_AddScaled(own.globePosition, kUnitY, -own.carrierSizeX);
            own.carrierTarget = Vec4_AddScaled(own.carrierStart, kUnitY, kRise);
            const Vec4 position = own.carrierStart;
            hkpRigidBody_setPosition(own.carrierBody, &position);
        }
        if (PlayerHasFlag(own.gameFlag))
            Entity_RunCallouts(entity, kCalloutDone, nullptr);
    }
    if (own.state == kDone && own.ballParams)
        EntityAvatarSphereDock_CreateModelInstance(entity);
}
} // namespace

// 0x8222D230
const ObjectClass* EntityAvatarSphereDock_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarSphereDock_GetSize;
        table.init = EntityAvatarSphereDock_Init;
        table.destroy = EntityAvatarSphereDock_Destroy;
        table.handleMessage = EntityAvatarSphereDock_HandleMessage;
        table.step = EntityAvatarSphereDock_Step;
        table.stepAfterPhysics = EntityAvatarSphereDock_StepAfterPhysics;
        table.addToDrawList = EntityAvatarSphereDock_AddToDrawList;
        return table;
    }();
    return &objectClass;
}

// 0x82429618. The Xbox's own entity is 3312 bytes.
void EntityAvatarSphereDock_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarSphereDockParams);
}

// 0x82429630
int32_t EntityAvatarSphereDock_Init(Object* object, const ObjCreateParams* params)
{
    constexpr int32_t kMotionKeyframed = 6;
    constexpr uint32_t kPosedFlag = 0x40000;
    Entity* const entity = AsEntity(object);
    EntityAvatarSphereDockState& own = Fields(entity);
    const auto& ownParams = *static_cast<const EntityAvatarSphereDockParams*>(params);
    own.stepRequests = 0;
    own.gameFlag = GameFlagByName(ownParams.gameFlagName);
    own.ballType = ObjType_FindByName(ownParams.ballTypeName);
    own.shownBallTransform = g_identityMatrix;
    if (ownParams.doneShape)
    {
        AssetId id = ownParams.doneShape;
        AssetId_SetType(&id, AssetType_Havok);
        const AssetKey key(id);
        if (FileManager_Contains(&key, kAssetDatabaseAny))
            own.doneShape = static_cast<HavokAsset*>(Asset_Get(&id, 0));
    }
    if (ownParams.carrierShape)
    {
        own.carrierBody = RigidBody_CreateFromAssetId(&own.carrierShape, &ownParams.carrierShape, 0.0f, 0.5f, 0.5f, entity->position,
                                                          entity->rotation);
        if (own.carrierBody)
        {
            // The Xbox reads a sphere's radius itself, to the same result.
            const Matrix44 identity{{{1.0f, 0.0f, 0.0f, 0.0f},
                                     {0.0f, 1.0f, 0.0f, 0.0f},
                                     {0.0f, 0.0f, 1.0f, 0.0f},
                                     {0.0f, 0.0f, 0.0f, 0.0f}}};
            Vec4 aabb[2];
            HavokShape_GetAabb(HavokEntity_Shape(own.carrierBody), &identity, 0.0f, aabb);
            own.carrierSizeX = aabb[1].x;
            HavokEntity_SetFrictionAndRestitution(own.carrierBody, 0.0f, HavokEntity_Restitution(own.carrierBody));
            HavokEntity_SetUserData(own.carrierBody, entity);
            hkpRigidBody_SetMotionType(static_cast<HavokRigidBody*>(own.carrierBody), kMotionKeyframed, 1, 0);
        }
    }
    own.cutscene = ownParams.cutscene;
    own.doneScript = ownParams.doneScript;
    own.ballParams = ownParams.ballParams;
    InlineArray_Init(&own.unk68, 4, 0, 0);
    entity->drawFlags |= kPosedFlag;
    Avatar_SetAnimLayerWrapMode(entity, 0, 1);
    Avatar_HoldAnimLayer(entity, 0);
    if (ownParams.modelTexture)
    {
        if (ModelInstance* const model = Model(entity))
        {
            own.modelTexture = static_cast<TextureAsset*>(Asset_Get(&ownParams.modelTexture, 0));
            D3DTexture* texture = nullptr;
            TextureResource_D3DTexture(own.modelTexture, &texture);
            model->renderGraph->attachmentTexture = texture;
        }
    }
    if (PlayerHasFlag(own.gameFlag))
    {
        Avatar_SetAnimLayerTime(entity, 0, 1.0f);
        own.state = kDone;
        entity->bodyFlags &= ~kEntityAttachable;
        entity->sphereRadius = kRadiusOnceMoving;
    }
    else
    {
        EntityAvatarSphereDock_SetState(entity, kWaiting);
    }
    return 1;
}

// 0x824299D8
void EntityAvatarSphereDock_Destroy(Object* object)
{
    EntityAvatarSphereDockState& own = Fields(AsEntity(object));
    if (own.shownBallModel)
        DelayedRelease_Free(own.shownBallModel);
    if (own.doneShape)
        Asset_Release(own.doneShape);
    if (own.carrierShape)
        Asset_Release(own.carrierShape);
    if (own.modelTexture)
        Asset_Release(own.modelTexture);
}

// 0x82429A40
void EntityAvatarSphereDock_Step(Entity* entity, GameWorld* world)
{
    constexpr float kNear = 0.85f;
    EntityAvatarSphereDockState& own = Fields(entity);
    switch (own.state)
    {
    case kWaiting:
        if (PlayerHasFlag(own.gameFlag) && g_pendingLoads <= 0 && g_pendingUnloads <= 0)
            EntityAvatarSphereDock_SetState(entity, kDone);
        break;
    case kDrawingIn:
        if (own.isGlobePlaceKnown)
        {
            // The ball's middle is its own radius over the locator once it's in.
            // The Xbox doesn't check for a missing ball.
            const Entity* const ball = own.ball;
            bool near = false;
            if (ball)
            {
                const Vec4 place = Vec4_AddScaled(own.globePosition, kUnitY, ball->modelScale * ball->sphereRadius * ball->scaleZ);
                near = Vec4_Distance3(place, ball->position) <= kNear;
            }
            bool expired = false;
            if (own.ballWaitLeft != 0.0f)
            {
                own.ballWaitLeft = std::max(own.ballWaitLeft - entity->frameTime, 0.0f);
                expired = own.ballWaitLeft == 0.0f;
            }
            if (!near && !expired)
                break;
            if (own.cutscene)
                own.playingCutscene = CutscenePlayer_Play(world->cutscenePlayer, &own.cutscene, 1, 1, 1);
        }
        else
        {
            SetFlag(own.gameFlag);
        }
        EntityAvatarSphereDock_SetState(entity, kMoving);
        break;
    case kMoving:
    {
        if (HeldStill(entity))
        {
            Avatar_ReleaseAnimLayer(entity, 0);
            entity->sphereRadius = kRadiusOnceMoving;
        }
        const Animation* const animation = Playing(entity);
        if (!animation || Animation_IsFinished(animation))
            EntityAvatarSphereDock_SetState(entity, kDone);
        break;
    }
    default:
        break;
    }
    avatar_Step(entity, world);
    const Animation* const animation = Playing(entity);
    if ((animation && !HeldStill(entity) && !Animation_IsFinished(animation)) || own.refindsGlobePlace)
    {
        EntityAvatarSphereDock_FindGlobePlace(entity);
        own.refindsGlobePlace = 0;
    }
}

// 0x82429D48
void EntityAvatarSphereDock_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarSphereDockState& own = Fields(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgGeneralActivate:
        if (own.hasStartedScript)
        {
            TellOthers(entity);
            own.hasStartedScript = 0;
        }
        break;
    case kObjMsgAvatarSceneInsert:
        avatar_HandleMessage(object, message);
        Inserted(entity);
        return;
    case kObjMsgSceneAvatarRemoved:
        AvatarRemoved(entity, *static_cast<const WorldMessageAvatarInserted*>(message));
        break;
    case kObjMsgSceneBegin:
        SceneBegun(entity);
        break;
    case kObjMsgSceneCutsceneFree:
        if (own.playingCutscene && static_cast<const WorldMessageObject*>(message)->object == own.playingCutscene)
            own.playingCutscene = nullptr;
        break;
    case kMsgGetSphereDock:
    {
        auto* const dock = static_cast<MessageGetSphereDock*>(message);
        if (dock->gameFlag == own.gameFlag)
            dock->dock = entity;
        break;
    }
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8242A1D0. With nothing in stepRequests it skips the avatars' own step.
void EntityAvatarSphereDock_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    constexpr uint32_t kBallFilter = 17;
    EntityAvatarSphereDockState& own = Fields(entity);
    StepBody(entity, world);
    if (!own.stepRequests)
        return;
    if ((own.stepRequests & kAddBall) && own.ball && own.magnetAction)
    {
        hkpArrayAction_AddEntity(own.magnetAction, own.ball->rigidBody);
        if (!HavokAction_World(own.magnetAction))
            AddAction(&world->physics, own.magnetAction);
        own.stepRequests &= ~kAddBall;
    }
    if (own.stepRequests & kRemoveAction)
    {
        own.stepRequests &= ~kRemoveAction;
        if (own.magnetAction && HavokAction_World(own.magnetAction))
        {
            HavokArrayAction_RemoveAndClear(own.magnetAction);
            WorldPhysics_RemoveAction(&world->physics, own.magnetAction);
        }
    }
    if (own.stepRequests & kFindBall)
    {
        EntityPhantom_Update(&own.reachPhantom, nullptr, nullptr);
        own.ball = FindBall(entity);
        if (own.ball && World_CanTakeScriptRequest(world))
        {
            void* const body = own.ball->rigidBody;
            HavokEntity_SetFilterInfo(body, kBallFilter);
            hkpWorld_UpdateCollisionFilterOnEntity(t_threadContext.world, body, 0, 1);
            EntityAvatarSphereDock_SetState(entity, kDrawingIn);
        }
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x8242A738
WorldDrawEntry* EntityAvatarSphereDock_AddToDrawList(Entity* entity, void* const* localPlayers,
                                                           WorldDrawList* list)
{
    const EntityAvatarSphereDockState& own = Fields(entity);
    WorldDrawEntry* entry = entity->model ? Entity_AddToDrawList(entity, localPlayers, list) : nullptr;
    if (own.shownBallModel && !entity->hiddenCount)
    {
        entry = WorldDrawList_AddEntry(list);
        std::fill(std::begin(entry->color), std::end(entry->color), 1.0f);
        entry->model = own.shownBallModel;
        *entry->frames = own.shownBallTransform;
        entry->center = own.shownBallTransform.r[3];
        entry->radius = own.shownBallRadius;
    }
    return entry;
}

// 0x8242A838. States 1 and 2 hold the world's groups.
void EntityAvatarSphereDock_SetState(Entity* entity, uint32_t state)
{
    EntityAvatarSphereDockState& own = Fields(entity);
    GameWorld* const world = entity->world;
    if (own.state == kDrawingIn || own.state == kMoving)
        EntityGroupPauses_HoldOrRelease(&world->holds, kAllGroups, 1);
    switch (state)
    {
    case kWaiting:
        own.stepRequests = kFindBall;
        entity->bodyFlags |= kEntityAttachable;
        break;
    case kDrawingIn:
        own.ball->ball.isBodyCentred = 0;
        own.stepRequests = kAddBall;
        own.ballWaitLeft = 3.0f;
        EntityGroupPauses_HoldOrRelease(&world->holds, kAllGroups, 0);
        Entity_RunCallouts(entity, kCalloutBallFound, nullptr);
        break;
    case kMoving:
        own.isCarrierMoving = 1;
        own.stepRequests = kRemoveAction;
        own.carrierMoveTimeLeft = 0.7f;
        own.carrierStayTimeLeft = 1.5f;
        own.carrierTarget = Vec4_AddScaled(own.carrierStart, kUnitY, kRise);
        EntityGroupPauses_HoldOrRelease(&world->holds, kAllGroups, 0);
        if (own.ball)
        {
            Entity_RemoveWithChildren(own.ball, 0);
            own.ball = nullptr;
        }
        Entity_RunCallouts(entity, kCalloutBallIn, nullptr);
        EntityAvatarSphereDock_CreateModelInstance(entity);
        break;
    case kDone:
        SetFlag(own.gameFlag);
        Avatar_SetAnimLayerTime(entity, 0, 1.0f);
        EntityAvatarSphereDock_CreateModelInstance(entity);
        if (void* const script = Asset_Get(&own.doneScript, 0))
        {
            World_PushScriptOnNewStack(world, script, 1);
            WorldScriptRequests_NoteStartedScript(&world->scriptRequests, script, &own.doneScript);
            own.hasStartedScript = 1;
        }
        else
        {
            TellOthers(entity);
        }
        entity->bodyFlags &= ~kEntityAttachable;
        Entity_RunCallouts(entity, kCalloutDone, nullptr);
        break;
    default:
        break;
    }
    own.state = static_cast<int32_t>(state);
    own.refindsGlobePlace = 1;
}

// 0x8242AAC8
void EntityAvatarSphereDock_CreateModelInstance(Entity* entity)
{
    EntityAvatarSphereDockState& own = Fields(entity);
    if (own.shownBallModel || !own.ballParams)
        return;
    auto* const params = static_cast<PropsParams*>(Asset_Get(&own.ballParams, 0));
    own.shownBallModel = ModelInstance_Create(&params->modelId, 0, nullptr, nullptr);
    if (params->setsModelValues)
        ModelObjectValues_Set(&own.shownBallModel->objectValues, params->firstModelValueSlot, params->firstModelValue);
    Asset_Release(params);
    own.shownBallRadius = ModelRadius(own.shownBallModel);
    PlaceModel(own);
}

// 0x8242AD98
void EntityAvatarSphereDock_FindGlobePlace(Entity* entity)
{
    EntityAvatarSphereDockState& own = Fields(entity);
    own.isGlobePlaceKnown = 0;
    Effect* const locator = own.globeLocator;
    if (!locator)
        return;
    locator->transform = entity->transform;
    locator->transformChanged = 1;
    EffectInstance_UpdatePlacement(locator->instance, entity->world, true);
    own.globePosition = locator->placedPosition;
    own.globeDirection = locator->placedAxis;
    own.isGlobePlaceKnown = 1;
    PlaceModel(own);
}

// 0x823A94F0
int32_t HavokArrayAction_RemoveBody(HavokArrayAction* action, void* body)
{
    void** const end = action->entities + action->entityCount;
    if (std::find(action->entities, end, body) == end)
        return 0;
    void* const world = HavokAction_World(action);
    if (action->entityCount == 1 && world)
        hkpWorld_RemoveAction(world, action);
    hkpArrayAction_RemoveEntity(action, body);
    return 1;
}
