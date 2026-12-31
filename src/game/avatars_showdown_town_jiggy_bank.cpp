#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <new>

#include "core/asset_id.h"
#include "core/asset_key.h"
#include "core/caff.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/achievements.h"
#include "game/actuator.h"
#include "game/avatar_callouts.h"
#include "game/avatar_effects.h"
#include "game/avatars_showdown_town.h"
#include "game/avatars_showdown_town_util.h"
#include "game/avatars_world_of_sport.h"
#include "game/camera.h"
#include "game/collision_info.h"
#include "game/collision_listener.h"
#include "game/cutscene.h"
#include "game/display.h"
#include "game/entity_phantom.h"
#include "game/game_hooks.h"
#include "game/global_shaders.h"
#include "game/hud_indicators.h"
#include "game/ingame_view.h"
#include "game/level_shapes.h"
#include "game/magnetic_action.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/player_camera.h"
#include "game/render_frame.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "libraries/d3d.h"

using namespace showdown_town;

namespace
{
constexpr int32_t kJiggiesCounter = 57; // counters index 57, offset 0xE4
constexpr int32_t kDigits = 4;
constexpr float kPi = 3.1415927f;
constexpr float kTwoPi = 6.2831855f;

constexpr uint16_t kPointJiggies = 0x10;
constexpr uint16_t kPointTop = 0x13;
constexpr uint16_t kPointIndicator = 0x14;

constexpr int32_t kTypeBoltHead = 221;
constexpr int32_t kTypes[] = {326, 307, 337}; // told of a jiggy banked
constexpr int32_t kTypeSuckedUp = 326;        // told as one starts

constexpr int32_t kCalloutBegin = 193;
constexpr int32_t kCalloutOccupied = 196;
constexpr int32_t kCalloutBody = 236;
constexpr int32_t kCalloutBanked = 237;
constexpr int32_t kCalloutSuckedUp = 238;
constexpr float kCalloutInterval = 4.0f;
constexpr int32_t kSoundOccupied = 4;

constexpr float kPullTime = 5.0f;
constexpr float kTakeOutDelay = 1.0f;
constexpr uint32_t kLayerMask = 0x3F;
constexpr uint32_t kLayerPulled = 17;

constexpr int32_t kActionMemoryClass = 41;
constexpr int32_t kIndicatorBank = 126;

constexpr float kDigitScale = 13.4f; // 0x821029C0, the same for any number of digits
constexpr float kDigitSpacing = 3.24f;

// 0x82102A90, the count a demo's ending shows, against its first 12 seconds.
constexpr int32_t kCountKeys = 17;
constexpr float kCountCurve[kCountKeys * 2] = {
    0.0f,  1.0f,    0.1f,  2.0f,    0.15f, 5.0f,    0.2f, 10.0f,   0.25f, 20.0f,   0.3f,  40.0f,
    0.35f, 100.0f,  0.4f,  200.0f,  0.45f, 400.0f,  0.5f, 1000.0f, 0.55f, 1900.0f, 0.6f,  1990.0f,
    0.65f, 1998.0f, 0.7f,  1998.0f, 0.8f,  2008.0f, 0.85f, 2008.0f, 1.0f, 2008.0f};

EntityAvatarJiggyBankState& Bank(Entity* entity)
{
    return entity->jiggyBank;
}

int32_t& JiggyCount()
{
    return g_session.players[0]->counters[kJiggiesCounter];
}

uint32_t PowerOf10(int32_t power)
{
    uint32_t value = 1;
    for (int32_t i = 0; i < power; ++i)
        value *= 10;
    return value;
}

// Whether the count reaches the digit; the units always show.
bool DigitShown(const EntityAvatarJiggyBankState& own, int32_t digit)
{
    return digit == 0 || own.shownCount >= PowerOf10(digit);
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

void HoldGroups(Entity* entity)
{
    EntityGroupPauses_HoldOrRelease(&entity->world->holds, kAllGroups, 0);
    ++Bank(entity).groupHoldCount;
}

// Gives a pulled jiggy's body its collision layer back and forgets the jiggy.
void StopPulling(Entity* entity, const void* jiggy)
{
    InlineArray* const pulled = &Bank(entity).pulledJiggies;
    for (auto* entry = InlineArray_Begin<JiggyBankPulled>(*pulled); entry < InlineArray_End<JiggyBankPulled>(*pulled);
         ++entry)
    {
        if (entry->jiggy != jiggy)
            continue;
        void* const body = entry->jiggy->rigidBody;
        HavokEntity_SetFilterInfo(body, entry->previousFilterInfo);
        hkpWorld_UpdateCollisionFilterOnEntity(t_threadContext.world, body, 0, 1);
        hkpEntity_Activate(body);
        InlineArray_Remove(pulled, entry);
        return;
    }
}

// Takes the action out of the world and drops it.
template <typename T>
void DropAction(Entity* entity, T*& action)
{
    if (HavokAction_World(action))
        WorldPhysics_RemoveAction(&entity->world->physics, action);
    HavokReferencedObject_RemoveReference(action);
    action = nullptr;
}

// Banks the jiggy of the bolt head that was turned.
void DepositBoltHeadJiggy(Entity* entity)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    EntityAvatarShowDownTownJiggyBank_DepositJiggy(entity, nullptr);
    Player_SetFlag(g_session.players[0], 0, own.boltHeadJiggies[own.bankingJiggy - 1].jiggyFlag, true);
    own.bankingJiggy = 0;
}

void BoltHeadActivated(Entity* entity, WorldMessageBoltHeadActivated* message)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    GameWorld* const world = entity->world;
    message->canTurnAgain = 0;
    if (!own.boltHeadFlag || !PlayerHasFlag(own.boltHeadFlag))
    {
        if (own.boltHeadLockedScript)
            WorldScriptRequests_RequestDialog(&world->scriptRequests, &own.boltHeadLockedScript, 0);
        return;
    }
    if (own.boltHeadScript)
        WorldScriptRequests_RequestDialog(&world->scriptRequests, &own.boltHeadScript, 0);
    for (int32_t i = 0; i < 6; ++i)
    {
        if (!message->boltHeadId || message->boltHeadId != own.boltHeadJiggies[i].boltHeadId || PlayerHasFlag(own.boltHeadJiggies[i].jiggyFlag))
            continue;
        own.bankingJiggy = i + 1;
        if (own.boltHeadCutscene)
        {
            own.playingCutscene = CutscenePlayer_Play(world->cutscenePlayer, &own.boltHeadCutscene, 0, 1, 1);
            HoldGroups(entity);
        }
        else
        {
            DepositBoltHeadJiggy(entity);
        }
        return;
    }
}

void SceneInserted(Entity* entity)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    const ModelNode* const top = Entity_FindModelNode(entity, kPointTop);
    ModelNode_GetLocalPosition(top, entity, &own.reachTop);
    own.reachMiddle = own.reachTop;
    own.reachMiddle.y -= own.reachDepth * 0.5f;
    Entity_GetPointLocalPosition(entity, kPointJiggies, &own.jiggyOffset);
    Entity_GetPointLocalPosition(entity, kPointIndicator, &own.indicatorOffset);
    EntityPhantom_SetUpCylinder(&own.reachPhantom, entity, -own.reachDepth, own.reachRadius, top, nullptr, 0, 0);
    EntityPhantom_AddToWorld(&own.reachPhantom);
    *static_cast<int32_t*>(InlineArray_Push(&own.reachPhantom.takenTags)) = own.bankedType;
}

void SceneBegun(Entity* entity)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    const Vec4 up = Vector3_RotateByEuler(angles, kUnitY);
    own.jiggyPosition = Vec4_Through(own.jiggyOffset, entity->transform);

    void* memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokActionJiggyBank), kActionMemoryClass);
    own.insideAction = new (memory) HavokActionJiggyBank(up, own.jiggyPosition);
    own.insideAction->memSizeAndFlags = sizeof(HavokActionJiggyBank);

    memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokActionMagnetic), kActionMemoryClass);
    own.magnetAction = new (memory)
        HavokActionMagnetic(Vec4_AddScaled(own.jiggyPosition, kUnitY, -9.5f), kUnitY, 2.3f, 50.0f, 2.5f, 10.0f);
    own.magnetAction->memSizeAndFlags = sizeof(HavokActionMagnetic);

    EntityAvatarShowDownTownJiggyBank_CreateBankedBodies(entity);
    const WorldEnvironment* const environment = entity->world->environment;
    std::memcpy(own.savedEnvironment, environment->records[environment->recordIndex].bloomValues, sizeof(own.savedEnvironment));
    EntityAvatarShowDownTownJiggyBank_RegisterBoltHeads(entity);
    Entity_RunCallouts(entity, kCalloutBegin, nullptr);
}

void Removed(Entity* entity)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    GameWorld* const world = entity->world;
    EntityPhantom_TearDown(&own.reachPhantom);
    if (own.insideAction)
    {
        DropAction(entity, own.insideAction);
        JiggyBankBody* const end = InlineArray_End<JiggyBankBody>(own.insideJiggies);
        for (auto* record = InlineArray_Begin<JiggyBankBody>(own.insideJiggies); record < end; ++record)
        {
            CalloutEffects_Stop(entity, &record->effects);
            WorldPhysics_RemoveBody(&world->physics, world, record->body, 1);
            hkReferencedObject_removeReference(record->body);
            record->body = nullptr;
        }
    }
    if (own.magnetAction)
        DropAction(entity, own.magnetAction);
}

// The body for the asset loaded; without a mass it stays fixed.
void* MakeBody(HavokAsset* asset, float mass, float friction, float restitution, const Vec4& position, const Vec4& rotation)
{
    constexpr int32_t kLoadedShapes = 1;
    constexpr int32_t kLoadedMesh = 3;
    constexpr int32_t kLoadedPackfile = 4;
    constexpr uint32_t kFilterInfo = 2;
    const auto* const shape = reinterpret_cast<const HavokReferencedObject*>(Caff_Pointer(asset->mainObject));
    if (!shape)
        return nullptr;
    if (mass == 0.0f)
        return RigidBody_CreateFixed(shape, nullptr, friction, restitution, position, rotation);
    HavokMassProperties properties{};
    switch (asset->loaderKind)
    {
    case kLoadedShapes:
        HavokShapesChunk_GetMassProperties(HavokAsset_FindShapesChunk(asset), &properties, mass);
        break;
    case kLoadedMesh:
    {
        HavokMassProperties unit; // a unit mass's, 0x30 into the chunk
        std::memcpy(&unit, reinterpret_cast<const uint8_t*>(HavokAsset_FindMeshChunk(asset)) + 0x30, sizeof(unit));
        properties.volume = unit.volume;
        properties.mass = mass;
        properties.centerOfMass = unit.centerOfMass;
        properties.inertiaTensor[0].x = unit.inertiaTensor[0].x * mass;
        properties.inertiaTensor[1].y = unit.inertiaTensor[1].y * mass;
        properties.inertiaTensor[2].z = unit.inertiaTensor[2].z * mass;
        break;
    }
    case kLoadedPackfile:
        HavokPackfileChunk_GetMassProperties(HavokAsset_FindPackfileChunk(asset), &properties, mass);
        break;
    default:
        return nullptr;
    }
    return RigidBody_CreateDynamic(shape, nullptr, kFilterInfo, &properties, friction, restitution, position, rotation);
}
} // namespace

// 0x8241C9C0
void EntityAvatarShowDownTownJiggyBank_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarShowDownTownJiggyBankParams);
}

// 0x82223DC8
const ObjectClass* EntityAvatarShowDownTownJiggyBank_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarShowDownTownJiggyBank_GetSize;
        table.init = EntityAvatarShowDownTownJiggyBank_Init;
        table.destroy = EntityAvatarShowDownTownJiggyBank_Destroy;
        table.handleMessage = EntityAvatarShowDownTownJiggyBank_HandleMessage;
        table.step = EntityAvatarShowDownTownJiggyBank_Step;
        table.stepAfterPhysics = EntityAvatarShowDownTownJiggyBank_StepAfterPhysics;
        table.addToDrawList = EntityAvatarShowDownTownJiggyBank_AddToDrawList;
        return table;
    }();
    return &objectClass;
}

// 0x8241C9D8
int32_t EntityAvatarShowDownTownJiggyBank_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity* const entity = AsEntity(object);
    const auto* const params = static_cast<const EntityAvatarShowDownTownJiggyBankParams*>(createParams);
    EntityAvatarJiggyBankState& own = Bank(entity);
    entity->gridEntry.skipsAutoUpdate = 1;
    own.bankedType = ObjType_FindByName(params->bankedTypeName);
    own.reachRadius = params->reachRadius;
    own.reachDepth = params->reachDepth;
    own.bankDistance = params->bankDistance;
    own.maxShownJiggies = params->maxShownJiggies;
    own.endingTime = -1.0f;
    own.bankedCount = 0;
    own.shownCount = 0;
    own.boltHeadCutscene = params->boltHeadCutscene;
    own.boltHeadLockedScript = params->boltHeadLockedScript;
    own.boltHeadScript = params->boltHeadScript;
    if (g_demoFlag[0])
    {
        AssetId logo = 0;
        NamedAssets_Find("demo_logo_texture", &logo);
        if (logo)
            own.demoLogo = static_cast<TextureAsset*>(Asset_Get(&logo, 0));
        own.unk4C4 = 0;
        own.endingCutscene = params->endingCutscene;
    }
    own.jiggyHavokAsset = nullptr;
    own.jiggyAsset = params->jiggyAsset;
    own.insideAction = nullptr;
    own.magnetAction = nullptr;
    own.jiggyTracker = static_cast<EntityPresenceTracker*>(Mem_Alloc(sizeof(EntityPresenceTracker)));
    if (EntityPresenceTracker* const tracker = own.jiggyTracker)
    {
        tracker->reportsAtOnce = 0;
        tracker->onEnter = EntityAvatarShowDownTownJiggyBank_StartPulling;
        tracker->onStay = nullptr;
        tracker->onLeave = nullptr; // it does nothing on the Xbox
        tracker->owner = entity;
        InlineArray_Init(&tracker->entries, sizeof(TrackedPresence), 0, 0);
    }
    InlineArray_Init(&own.pulledJiggies, sizeof(JiggyBankPulled), 0, 0);
    InlineArray_Init(&own.insideJiggies, sizeof(JiggyBankBody), 0, 0);

    auto* const jiggy = static_cast<AvatarParams*>(Asset_Get(&own.jiggyAsset, 0));
    if (jiggy)
    {
        jiggy->notNetworked = 0;
        jiggy->assetId = own.jiggyAsset;
    }
    own.jiggyModel = ModelInstance_Create(&jiggy->modelId, 0, nullptr, nullptr);
    Asset_Release(jiggy);
    for (int32_t i = 0; i < 10; ++i)
        own.digitModels[i] = ModelInstance_Create(&params->digitModels[i], 0, nullptr, nullptr);

    ++entity->noCarryCount;
    own.digitTime = 0.0f;
    for (int32_t i = 0; i < 6; ++i)
    {
        own.boltHeadJiggies[i].boltHeadId = params->boltHeadJiggies[i].boltHeadId;
        own.boltHeadJiggies[i].jiggyFlag = GameFlagByName(params->boltHeadJiggies[i].jiggyFlagName);
    }
    own.boltHeadFlag = GameFlagByName(params->boltHeadFlagName);
    return 1;
}

// 0x8241CC50
void EntityAvatarShowDownTownJiggyBank_Destroy(Object* object)
{
    EntityAvatarJiggyBankState& own = Bank(AsEntity(object));
    InlineArray_Free(&own.pulledJiggies);
    InlineArray_Free(&own.insideJiggies);
    DelayedRelease_Free(own.jiggyModel);
    if (own.jiggyHavokAsset)
        Asset_Release(own.jiggyHavokAsset);
    for (ModelInstance* const digit : own.digitModels)
    {
        if (digit)
            DelayedRelease_Free(digit);
    }
    if (own.jiggyTracker)
    {
        InlineArray_Free(&own.jiggyTracker->entries);
        Mem_Free(own.jiggyTracker);
    }
    if (own.demoLogo)
        Asset_Release(own.demoLogo);
}

// 0x8241CCE0. In a demo the first jiggy starts its ending.
void EntityAvatarShowDownTownJiggyBank_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    const float deltaTime = Entity_GetUnpausedFrameTime(entity);
    EntityAvatarShowDownTownJiggyBank_UpdateVisitorEffects(entity);
    EntityAvatarShowDownTownJiggyBank_UpdateIndicator(entity, world);
    if (g_demoFlag[0] && own.endingTime < 0.0f && JiggyCount() == 1)
    {
        own.endingTime = 0.0f;
        own.shownCount = static_cast<uint32_t>(JiggyCount());
        if (own.endingCutscene)
            CutscenePlayer_Play(world->cutscenePlayer, &own.endingCutscene, 0, 0, 0);
        EntityGroupPauses_HoldOrRelease(&world->holds, kAllGroups, 0);
        ++own.groupHoldCount;
    }
    EntityAvatarShowDownTownJiggyBank_PlaceDigits(entity);
    own.timeSinceCallout += deltaTime;
    ++own.stepCount;
    if (own.removalDelayLeft != 0.0f)
        own.removalDelayLeft = std::max(own.removalDelayLeft - entity->frameTime, 0.0f);
    avatar_Step(entity, world);
}

// 0x8241CE28. Finds the jiggies under it, pulls them, and moves the effects of those inside along.
void EntityAvatarShowDownTownJiggyBank_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    own.hasVisitor = 0;
    EntityPhantom_Update(&own.reachPhantom, nullptr, nullptr);
    for (Entity** found = InlineArray_Begin<Entity*>(own.reachPhantom.entities);
         found < InlineArray_End<Entity*>(own.reachPhantom.entities); ++found)
    {
        if (!*found || *found == entity || !(*found)->collidesCount)
            continue;
        if ((*found)->rigidBody)
            EntityPresenceTracker_ReportEntity(own.jiggyTracker, found);
        own.hasVisitor = 1;
    }

    EntityPresenceTracker* const tracker = own.jiggyTracker;
    auto* end = InlineArray_End<TrackedPresence>(tracker->entries);
    for (auto* entry = InlineArray_Begin<TrackedPresence>(tracker->entries); entry < end; ++entry)
    {
        switch (entry->state)
        {
        case 0:
            if (tracker->onLeave)
                tracker->onLeave(tracker->owner, entry->entity);
            InlineArray_Remove(&tracker->entries, entry);
            --entry;
            --end;
            break;
        case 1:
            if (tracker->onStay)
                tracker->onStay(tracker->owner, entry->entity);
            entry->state = 0;
            break;
        case 2:
            if (!tracker->reportsAtOnce && tracker->onEnter)
                tracker->onEnter(tracker->owner, entry->entity);
            entry->state = 0;
            break;
        default:
            break;
        }
    }

    EntityAvatarShowDownTownJiggyBank_BankPulledJiggies(entity, entity->frameTime);
    JiggyBankBody* const lastBody = InlineArray_End<JiggyBankBody>(own.insideJiggies);
    for (auto* record = InlineArray_Begin<JiggyBankBody>(own.insideJiggies); record < lastBody; ++record)
    {
        hkpEntity_Activate(record->body);
        record->transform = HavokRigidBody_GetTransformNow(record->body);
        CalloutEffects_MoveTo(entity, &record->effects, &record->transform.r[3]);
    }
    if (own.removalDelayLeft == 0.0f && own.maxShownJiggies && own.insideJiggies.count > own.maxShownJiggies)
        EntityAvatarShowDownTownJiggyBank_RemoveFarthestUnseen(entity);
    avatar_StepAfterPhysics(entity, world);
}

// 0x8241D0A8
void EntityAvatarShowDownTownJiggyBank_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarJiggyBankState& own = Bank(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgGeneralActivate:
        if (own.bankingJiggy)
            DepositBoltHeadJiggy(entity);
        break;
    case kObjMsgAvatarSceneInsert:
        SceneInserted(entity);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (static_cast<const Entity*>(removed)->tag == own.bankedType)
            StopPulling(entity, removed);
        EntityPhantom_DropEntity(&own.reachPhantom, removed);
        if (removed == entity)
            Removed(entity);
        break;
    }
    case kObjMsgSceneBegin:
        SceneBegun(entity);
        break;
    case kObjMsgSceneCutsceneFree:
        if (static_cast<const WorldMessageObject*>(message)->object == own.playingCutscene)
        {
            own.playingCutscene = nullptr;
            --own.groupHoldCount;
            EntityGroupPauses_HoldOrRelease(&entity->world->holds, kAllGroups, 1);
        }
        break;
    case kObjMsgSceneEnd:
        CalloutEffects_Stop(entity, &own.visitorEffects);
        break;
    case kObjMsgBanjoBoltHeadActivated:
        BoltHeadActivated(entity, static_cast<WorldMessageBoltHeadActivated*>(message));
        break;
    case kObjMsgBanjoJiggyBankSuckingUp:
        static_cast<WorldMessageValue*>(message)->answer = own.pulledJiggies.data != own.pulledJiggies.end;
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8241D870. Adds the bank, the jiggies inside and the digits to the draw list.
WorldDrawEntry* EntityAvatarShowDownTownJiggyBank_AddToDrawList(Entity* entity, void* const* localPlayers,
                                                                      WorldDrawList* list)
{
    const EntityAvatarJiggyBankState& own = Bank(entity);
    const float jiggyRadius = ModelRadius(own.jiggyModel);
    WorldDrawEntry* entry = entity->model ? Entity_AddToDrawList(entity, localPlayers, list) : nullptr;
    const JiggyBankBody* const end = InlineArray_End<JiggyBankBody>(own.insideJiggies);
    for (const auto* record = InlineArray_Begin<JiggyBankBody>(own.insideJiggies); record < end; ++record)
    {
        entry = WorldDrawList_AddEntry(list);
        std::fill(std::begin(entry->color), std::end(entry->color), 1.0f);
        entry->model = own.jiggyModel;
        *entry->frames = record->transform;
        entry->center = record->transform.r[3];
        entry->radius = jiggyRadius;
    }
    if (!entry)
        return nullptr;
    if (!own.areDigitsPlaced)
        return entry;
    for (int32_t i = 0; i < kDigits && DigitShown(own, i); ++i)
    {
        entry = WorldDrawList_AddEntry(list);
        if (!entry)
            return nullptr;
        const EntityAvatarJiggyBankDigit& digit = own.digits[i];
        *entry->frames = digit.transform;
        std::fill(std::begin(entry->color), std::end(entry->color), 1.0f);
        entry->model = own.digitModels[digit.digit];
        entry->radius = ModelRadius(entry->model) * digit.scale;
        entry->center = digit.transform.r[3];
    }
    return entry;
}

// 0x8241DAA0. Banks the pulled jiggies that are near enough; those that took too long are put there.
void EntityAvatarShowDownTownJiggyBank_BankPulledJiggies(Entity* entity, float time)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    const Vec4 target = Vec4_Through(own.jiggyOffset, entity->transform);
    auto* end = InlineArray_End<JiggyBankPulled>(own.pulledJiggies);
    for (auto* entry = InlineArray_Begin<JiggyBankPulled>(own.pulledJiggies); entry < end; ++entry)
    {
        Entity* const jiggy = entry->jiggy;
        hkpEntity_Activate(jiggy->rigidBody);
        entry->timeLeft -= time;
        const float distance = Vec4_Distance3(jiggy->position, target);
        if (entry->timeLeft <= 0.0f)
        {
            entry->timeLeft = 0.0f;
            if (!entry->wasMoved)
            {
                new EntityBreakUpEffect(jiggy->world, jiggy, 0, 0, nullptr, nullptr, nullptr, nullptr);
                MoveTo(jiggy, target);
                entry->wasMoved = 1;
            }
        }
        if (distance >= own.bankDistance)
            continue;
        void* const body = EntityAvatarShowDownTownJiggyBank_DepositJiggy(entity, jiggy);
        own.removalDelayLeft = kTakeOutDelay;
        --entry;
        --end;
        if (!body || !own.magnetAction)
            continue;
        if (HavokAction_World(own.magnetAction) && own.magnetAction->entityCount == 1)
            WorldPhysics_RemoveAction(&entity->world->physics, own.magnetAction);
        hkpArrayAction_RemoveEntity(own.magnetAction, body);
    }
}

// 0x8241DD18
void* EntityAvatarShowDownTownJiggyBank_DepositJiggy(Entity* entity, Entity* jiggy)
{
    constexpr struct
    {
        int32_t count;
        uint32_t achievement;
    } kAchievements[] = {{0, 7}, {10, 8}, {30, 9}, {60, 10}, {131, 11}};
    EntityAvatarJiggyBankState& own = Bank(entity);
    Profile* const player = g_session.players[0];
    if (jiggy)
    {
        StopPulling(entity, jiggy);
        ++jiggy->noCarryCount;
    }
    ++own.insideCount;
    ++own.bankedCount;
    ++player->counters[kJiggiesCounter];
    Player_NoteProgressTime(player);
    const auto count = static_cast<uint32_t>(player->counters[kJiggiesCounter]);
    for (const auto& entry : kAchievements)
    {
        if (count >= static_cast<uint32_t>(entry.count))
            Player_AwardAchievement(player, entry.achievement);
    }

    WorldMessageObject message{};
    WorldMessage_Init(&message, kObjMsgBanjoJiggyBanked);
    message.object = jiggy;
    void* body = nullptr;
    if (jiggy)
    {
        body = EntityAvatarShowDownTownJiggyBank_TakeJiggyBody(entity, jiggy);
        EntityAvatarShowDownTownJiggyBank_AddInsideBody(entity, body);
    }
    for (const int32_t type : kTypes)
        World_SendToObjectsOfType(entity->world, &message, type);
    if (jiggy)
    {
        Entity_RemoveWithChildren(jiggy, 0);
    }
    else if (own.timeSinceCallout > kCalloutInterval)
    {
        Entity_RunCallouts(entity, kCalloutSuckedUp, nullptr);
        own.timeSinceCallout = 0.0f;
    }
    Entity_RunCallouts(entity, kCalloutBanked, nullptr);
    const int32_t after = player->counters[kJiggiesCounter];
    IngameView_ShowNotesDisplay(Session_GetLocalPlayerInSlot(0, false), 1, 9, 1, -1, -1, -1, after - 1, after, 1.0f,
                                1.0f, 0.2f, 1);
    return body;
}

// 0x8241DF70
void EntityAvatarShowDownTownJiggyBank_UpdateVisitorEffects(Entity* entity)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    if (CalloutEffects_HasRunning(entity, &own.visitorEffects))
    {
        const Vec4 position = Vec4_Through(own.indicatorOffset, entity->transform);
        CalloutEffects_PlaceAlong(entity, &own.visitorEffects, &position, &kUnitY);
    }
    if (own.hasVisitor)
    {
        if (!CalloutEffects_HasRunning(entity, &own.visitorEffects) && entity->world)
            AvatarCallout_RunWithId(entity->callouts, kCalloutOccupied, AvatarCallout_RunKeepingEffects, nullptr, entity, &own.visitorEffects);
    }
    else
    {
        CalloutEffects_Stop(entity, &own.visitorEffects);
        AudioEmitter_Release(&entity->soundSlots[kSoundOccupied].handle, true, 0);
    }
}

// 0x8241E088. The bodies start at random places and turns round the middle.
void EntityAvatarShowDownTownJiggyBank_CreateBankedBodies(Entity* entity)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    const Vec4 middle = Vec4_Through(own.jiggyOffset, entity->transform);
    auto count = static_cast<uint32_t>(JiggyCount());
    if (own.maxShownJiggies && count > own.maxShownJiggies)
        count = own.maxShownJiggies;
    for (; count; --count)
    {
        const float range = own.bankDistance - 4.0f;
        Vec4 position = middle;
        position.x += (BlockMath::RandomUnit() * 2.0f - 1.0f) * range;
        position.y += (BlockMath::RandomUnit() * 2.0f - 1.0f) * range;
        position.z += (BlockMath::RandomUnit() * 2.0f - 1.0f) * range;
        float angles[3];
        for (float& angle : angles)
            angle = BlockMath::RandomUnit() * kTwoPi;
        const Vec4 rotation = Quat_Normalize(Quat_FromEuler(angles));

        auto* const params = static_cast<AvatarParams*>(Asset_Get(&own.jiggyAsset, 0));
        if (params)
        {
            params->notNetworked = 0;
            params->assetId = own.jiggyAsset;
        }
        void* const body = own.jiggyHavokAsset
                               ? RigidBody_CreateFromAsset(own.jiggyHavokAsset, params->mass, params->friction,
                                                                   params->restitution, position, rotation)
                               : RigidBody_CreateFromAssetId(&own.jiggyHavokAsset, &params->modelId, params->mass,
                                                                      params->friction, params->restitution, position,
                                                                      rotation);
        HavokEntity_SetUserData(body, entity);
        Asset_Release(params);
        WorldPhysics_AddBody(&entity->world->physics, body, 1);
        EntityAvatarShowDownTownJiggyBank_AddInsideBody(entity, body);
    }
}

// 0x8241E7D0
void EntityAvatarShowDownTownJiggyBank_RemoveFarthestUnseen(Entity* entity)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    const Vec4 eye = g_currentCamera ? g_currentCamera->position : Vec4{};
    if (Vec4_Dot3(g_cameraForward, Vec4_Sub(own.jiggyPosition, eye)) > 0.0f)
        return;
    JiggyBankBody* farthest = nullptr;
    float farthestSq = 0.0f;
    JiggyBankBody* const end = InlineArray_End<JiggyBankBody>(own.insideJiggies);
    for (auto* record = InlineArray_Begin<JiggyBankBody>(own.insideJiggies); record < end; ++record)
    {
        const Vec4 offset = Vec4_Sub(record->transform.r[3], eye);
        const float distanceSq = Vec4_Dot3(offset, offset);
        if (!farthest || distanceSq > farthestSq)
        {
            farthest = record;
            farthestSq = distanceSq;
        }
    }
    --own.insideCount;
    CalloutEffects_Stop(entity, &farthest->effects);
    hkpArrayAction_RemoveEntity(own.insideAction, farthest->body);
    WorldPhysics_RemoveBody(&entity->world->physics, entity->world, farthest->body, 1);
    hkReferencedObject_removeReference(farthest->body);
    farthest->body = nullptr;
    InlineArray_Remove(&own.insideJiggies, farthest);
}

// 0x8241E960. The digits face the camera and bob.
void EntityAvatarShowDownTownJiggyBank_PlaceDigits(Entity* entity)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    float camera[3];
    QuaternionToAngles(g_currentCamera->rotation, camera);
    if (own.endingTime < 0.0f)
        own.shownCount = static_cast<uint32_t>(JiggyCount());
    EntityAvatarShowDownTownJiggyBank_StepDemoEnding(entity);

    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    const Vec4 middle = Vec4_Through(own.jiggyOffset, entity->transform);
    own.digitTime += entity->frameTime;
    angles[0] += Math_PolynomialSin(own.digitTime) * 0.2f;
    angles[1] = camera[1] + Math_PolynomialCos(own.digitTime) * -0.2f;
    angles[2] += Math_PolynomialCos(own.digitTime) * 0.1f;

    int32_t shown = 1;
    for (int32_t i = 0; i < kDigits; ++i)
    {
        if (DigitShown(own, i))
            shown = i + 1;
    }
    const float half = (static_cast<float>(shown) - 1.0f) * 0.5f * kDigitSpacing;
    for (int32_t i = 0; i < kDigits; ++i)
    {
        if (!DigitShown(own, i))
            continue;
        EntityAvatarJiggyBankDigit& digit = own.digits[i];
        digit.offset.x = -(static_cast<float>(i) * kDigitSpacing - half);
        digit.offset.y = 0.0f;
        digit.offset.z = 0.0f;
        digit.scale = kDigitScale;
        const Vec4 position = Vec4_Add(Vector3_RotateByEuler(angles, digit.offset), middle);
        std::copy(std::begin(angles), std::end(angles), digit.angles);
        Matrix44 matrix = Matrix44_Multiply(Matrix44_Scaling(digit.scale, digit.scale, digit.scale),
                                            Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromEuler(angles))));
        matrix.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
        digit.transform = matrix;
        digit.digit = static_cast<uint8_t>(own.shownCount % PowerOf10(i + 1) / PowerOf10(i) % 10);
    }

    for (int32_t i = 0; i < kDigits; ++i)
    {
        if (!DigitShown(own, i))
            continue;
        bool updated = false;
        for (int32_t j = 0; j < i; ++j)
            updated |= own.digits[j].digit == own.digits[i].digit;
        if (!updated)
            ModelInstance_Update(own.digitModels[own.digits[i].digit], &g_identityMatrix, -1, entity->frameTime);
    }
    own.areDigitsPlaced = 1;
}

// 0x8241F400
JiggyBankBody* EntityAvatarShowDownTownJiggyBank_AddInsideBody(Entity* entity, void* body)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    auto* const record = static_cast<JiggyBankBody*>(InlineArray_Push(&own.insideJiggies));
    *record = JiggyBankBody{};
    record->body = body;
    record->transform = HavokRigidBody_GetTransformNow(body);
    if (entity->world)
        AvatarCallout_RunWithId(entity->callouts, kCalloutBody, AvatarCallout_RunKeepingEffects, nullptr, entity, &record->effects);
    CalloutEffects_MoveTo(entity, &record->effects, &record->transform.r[3]);
    hkpArrayAction_AddEntity(own.insideAction, body);
    if (!HavokAction_World(own.insideAction))
        AddAction(&entity->world->physics, own.insideAction);
    return record;
}

// 0x8241F558. The jiggy goes on without its body, and the first one's Havok asset is kept.
void* EntityAvatarShowDownTownJiggyBank_TakeJiggyBody(Entity* entity, Entity* jiggy)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    void* const body = jiggy->rigidBody;
    if (!own.jiggyHavokAsset)
    {
        AssetId id = 0;
        {
            std::lock_guard guard(g_fileManager->streamer.lock);
            if (const StreamerEntry* const loaded =
                    FileStreamer_FindByData(&g_fileManager->streamer, jiggy->havokAsset))
                id = loaded->key->Key();
        }
        own.jiggyHavokAsset = static_cast<HavokAsset*>(Asset_Get(&id, 0));
    }
    CollisionInfo_DetachFromBody(&jiggy->collisionInfo, body, jiggy->world);
    Entity_RemovePartsFromPhysics(jiggy);
    if (jiggy->actuator)
    {
        WorldPhysics_RemoveAction(&jiggy->world->physics, jiggy->actuator);
        HavokReferencedObject_RemoveReference(jiggy->actuator);
        jiggy->actuator = nullptr;
    }
    Entity_StopProbe(jiggy);

    WorldMessageRigidBody message{};
    WorldMessage_Init(&message, kObjMsgSceneRigidBodyRemoved);
    message.owner = jiggy;
    message.body = body;
    World_SendToObjects(jiggy->world, &message);
    jiggy->rigidBody = nullptr;
    HavokEntity_SetUserData(body, entity);
    return body;
}

// 0x8241F690. A jiggy already on its way is left alone.
void EntityAvatarShowDownTownJiggyBank_StartPulling(Entity* entity, Entity* jiggy)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    for (const auto* known = InlineArray_Begin<JiggyBankPulled>(own.pulledJiggies);
         known < InlineArray_End<JiggyBankPulled>(own.pulledJiggies); ++known)
    {
        if (known->jiggy == jiggy)
            return;
    }
    auto* const entry = static_cast<JiggyBankPulled*>(InlineArray_Push(&own.pulledJiggies));
    entry->jiggy = jiggy;
    entry->wasMoved = 0;
    entry->timeLeft = kPullTime;
    entry->isPulled = 0;
    entry->previousFilterInfo = HavokEntity_FilterInfo(jiggy->rigidBody) & kLayerMask;
    Entity_RunCallouts(jiggy, kCalloutSuckedUp, nullptr);
    if (own.timeSinceCallout > kCalloutInterval)
    {
        Entity_RunCallouts(entity, kCalloutSuckedUp, nullptr);
        own.timeSinceCallout = 0.0f;
    }
    WorldMessageObject message{};
    WorldMessage_Init(&message, kObjMsgBanjoJiggyBeingSuckedUp);
    message.object = jiggy;
    World_SendToObjectsOfType(entity->world, &message, kTypeSuckedUp);

    void* const body = jiggy->rigidBody;
    ++jiggy->noCarryCount;
    entry->previousFilterInfo = HavokEntity_FilterInfo(body) & kLayerMask;
    HavokEntity_SetFilterInfo(body, kLayerPulled);
    hkpWorld_UpdateCollisionFilterOnEntity(t_threadContext.world, body, 0, 1);
    hkpEntity_Activate(body);
    if (!own.magnetAction)
        return;
    hkpArrayAction_AddEntity(own.magnetAction, body);
    entry->isPulled = 1;
    if (!HavokAction_World(own.magnetAction))
        AddAction(&entity->world->physics, own.magnetAction);
}

// 0x8241F838. The count runs up, the environment changes and the logo fades in, then it's back to the main menu.
void EntityAvatarShowDownTownJiggyBank_StepDemoEnding(Entity* entity)
{
    constexpr float kEnding[5] = {3.0f, 3.0f, 1.0f, 2.0f, 0.4f}; // the environment record's bloomValues at the end
    EntityAvatarJiggyBankState& own = Bank(entity);
    float* const values = entity->world->environment->records[0].bloomValues;
    if (own.endingTime < 0.0f)
    {
        std::copy(std::begin(own.savedEnvironment), std::end(own.savedEnvironment), values);
        return;
    }
    own.endingTime += entity->frameTime;
    if (own.endingTime <= 12.0f)
    {
        const float x = Math_Remap(own.endingTime, 0.0f, 12.0f, 0.0f, 1.0f);
        own.shownCount = static_cast<uint32_t>(static_cast<int64_t>(Curve_Evaluate(x, kCountCurve, kCountKeys, false)));
        std::copy(std::begin(own.savedEnvironment), std::end(own.savedEnvironment), values);
        return;
    }

    const float turn = Math_PolynomialCos(Math_Remap(own.endingTime, 12.0f, 15.0f, 0.0f, 1.0f) * kPi);
    const float blend = (1.0f - turn) * 0.5f;
    for (int32_t i = 0; i < 5; ++i)
        values[i] = Math_Remap(blend, 0.0f, 1.0f, own.savedEnvironment[i], kEnding[i]);

    const float alpha = Math_EaseInOutSine(Math_Remap(own.endingTime, 13.0f, 17.0f, 0.0f, 1.0f));
    if (alpha > 0.0f && own.demoLogo)
    {
        const float min[2] = {0.0f, 0.0f};
        const float max[2] = {static_cast<float>(static_cast<int32_t>(g_displaySettings.width)),
                              static_cast<float>(static_cast<int32_t>(g_displaySettings.height))};
        Screen_DrawTexturedRect(min, max);
        g_drawsOverlay = 1;
        g_overlayAlpha = alpha;
        std::copy(min, min + 2, g_overlayLow);
        std::copy(max, max + 2, g_overlayHigh);
        g_overlayTexture = reinterpret_cast<TextureRecord*>(own.demoLogo);
    }
    if (own.endingTime <= 27.0f)
        return;
    Game_GoToMainMenu();
    if (JiggyCount())
    {
        JiggyCount() = 0;
        Player_NoteProgressTime(g_session.players[0]);
    }
}

// 0x8241FAF0
void EntityAvatarShowDownTownJiggyBank_RegisterBoltHeads(Entity* entity)
{
    for (const auto& boltHead : Bank(entity).boltHeadJiggies)
    {
        if (!boltHead.boltHeadId)
            continue;
        WorldMessageBoltHeadRegister message{};
        WorldMessage_Init(&message, kObjMsgBanjoBoltHeadRegister);
        message.boltHeadId = boltHead.boltHeadId;
        message.canBeTurned = !PlayerHasFlag(boltHead.jiggyFlag);
        message.releasesAfterTurn = 1;
        message.combination = 0;
        message.isSilent = 0;
        message.turnedEntity = entity;
        message.boltHead = nullptr;
        World_SendToObjectsOfType(entity->world, &message, kTypeBoltHead);
    }
}

// 0x8241FBA8. Shows its indicator while the player carries what it banks, by hand or in a vehicle.
void EntityAvatarShowDownTownJiggyBank_UpdateIndicator(Entity* entity, GameWorld* world)
{
    EntityAvatarJiggyBankState& own = Bank(entity);
    Entity* const avatar = World_GetLocalPlayerActor(world);
    if (!avatar)
        return;
    bool carries = false;
    if (!world->holds.holdCounts[1] && world->holds.releaseTimers[1] <= 0.0f)
    {
        carries = avatar->carriedEntity && avatar->carriedEntity->tag == own.bankedType;
        if (!carries && avatar->ride)
        {
            WorldMessageCheckInContainer message{};
            WorldMessage_Init(&message, kObjMsgBanjoVehicleCheckInContainer);
            message.objectType = own.bankedType;
            avatar->ride->objectClass->handleMessage(reinterpret_cast<Object*>(avatar->ride), &message);
            carries = message.isInside != 0;
        }
    }
    HudIndicatorSet* const set = world->level->indicators.levelSet;
    if (carries && !own.isIndicatorShown)
    {
        own.indicatorPosition = Vec4_Through(own.indicatorOffset, entity->transform);
        HudIndicators_Add(world, set, avatar->player, nullptr, &own.indicatorPosition, kIndicatorBank, 1, 0, nullptr, false);
        own.isIndicatorShown = 1;
    }
    else if (!carries && own.isIndicatorShown)
    {
        HudIndicators_Remove(set, avatar->player, nullptr, &own.indicatorPosition);
        own.isIndicatorShown = 0;
    }
}

// 0x822E0708
void Screen_DrawTexturedRect(const float* min, const float* max)
{
    constexpr uint32_t kQuadList = 13;
    D3DDevice* const device = g_device;
    const float w = static_cast<float>(static_cast<int64_t>(static_cast<int32_t>(g_displaySettings.width)));
    const float h = static_cast<float>(static_cast<int64_t>(static_cast<int32_t>(g_displaySettings.height)));
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    device->depthEnabled = 0;
    device->depthStencil &= ~2u;
    device->dirtyStates |= 0x20800;
    device->halfPixelOffset |= 1;
    device->dirtyMiscStates |= 1ull << 35;
    device->vertexDeclaration = g_position2ColourTextureDecl;
    device->dirtyStates |= 0x80000;

    // Pixel positions map to clip space, transposed into four constant registers.
    const float invW = 1.0f / w;
    const float invH = 1.0f / -h;
    const Matrix44 rows{{{invW * 2.0f, 0.0f, 0.0f, 0.0f},
                         {0.0f, invH * 2.0f, 0.0f, 0.0f},
                         {0.0f, 0.0f, -0.005f, 0.0f},
                         {-(invW * w), -(invH * h), 0.5f, 1.0f}}};
    const Matrix44 constants = Matrix44_Transpose(Matrix44_Multiply(g_identityMatrix, rows));
    D3DDevice_SetVertexShaderConstantF(device, 0, &constants.r[0].x, 4, 1ull << 63);

    // Four vertices of x, y, colour, u, v.
    if (auto* const vertices = static_cast<uint32_t*>(D3DDevice_BeginVertices(device, kQuadList, 4, 20)))
    {
        const auto put = [&](int32_t index, float x, float y) {
            const float u = invW * x;
            const float v = 1.0f / h * y;
            uint32_t* const vertex = vertices + index * 5;
            std::memcpy(&vertex[0], &x, 4);
            std::memcpy(&vertex[1], &y, 4);
            vertex[2] = 0xFFFFFFFF;
            std::memcpy(&vertex[3], &u, 4);
            std::memcpy(&vertex[4], &v, 4);
        };
        put(0, min[0], max[1]);
        put(1, max[0], max[1]);
        put(2, max[0], min[1]);
        put(3, min[0], min[1]);
        device->commandPosition = device->verticesEnd;
    }

    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    device->halfPixelOffset &= ~1u;
    device->dirtyMiscStates |= 1ull << 35;
}

// 0x823A8D40
int32_t Entity_GetPointLocalPosition(const Entity* entity, uint16_t id, Vec4* out)
{
    const ModelNode* const point = Entity_FindModelNode(entity, id);
    if (!point)
        return 0;
    ModelNode_GetLocalPosition(point, entity, out);
    return 1;
}

// 0x823FA928
void EntityPresenceTracker_ReportEntity(EntityPresenceTracker* tracker, Entity* const* entity)
{
    for (auto* entry = InlineArray_Begin<TrackedPresence>(tracker->entries);
         entry < InlineArray_End<TrackedPresence>(tracker->entries); ++entry)
    {
        if (entry->entity != *entity)
            continue;
        entry->state = 1;
        if (tracker->reportsAtOnce && tracker->onStay)
            tracker->onStay(tracker->owner, *entity);
        return;
    }
    if (auto* const entry = static_cast<TrackedPresence*>(InlineArray_Push(&tracker->entries)))
    {
        entry->state = 2;
        entry->entity = *entity;
    }
    if (tracker->reportsAtOnce && tracker->onEnter)
        tracker->onEnter(tracker->owner, *entity);
}

// 0x82548688
void* RigidBody_CreateFromAssetId(HavokAsset** out, const AssetId* id, float mass, float friction, float restitution,
                                           const Vec4& position, const Vec4& rotation)
{
    AssetId asset = *id;
    if (asset)
        AssetId_SetType(&asset, AssetType_Havok);
    const AssetKey key(asset);
    if (!FileManager_Contains(&key, kAssetDatabaseAny))
        return nullptr;
    *out = static_cast<HavokAsset*>(Asset_Get(&asset, 0));
    return MakeBody(*out, mass, friction, restitution, position, rotation);
}

// 0x825489B8
void* RigidBody_CreateFromAsset(HavokAsset* asset, float mass, float friction, float restitution, const Vec4& position,
                                        const Vec4& rotation)
{
    return MakeBody(asset, mass, friction, restitution, position, rotation);
}

// 0x82244DA0
const ObjectClass* EntityAvatarShowDownTownJiggyTamperer_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarShowDownTownLaserGate_GetSize;
        table.init = EntityAvatarShowDownTownLaserGate_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarShowDownTownJiggyTamperer_HandleMessage;
        table.step = avatar_Step;
        table.stepAfterPhysics = avatar_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8241FD28
void EntityAvatarShowDownTownJiggyTamperer_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kCalloutRunning = 248;
    Entity* const entity = AsEntity(object);
    const uint32_t flag = entity->jiggyTamperer.offFlag;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgGeneralActivate:
    case kObjMsgSceneCutsceneFree:
        EntityAvatarShowDownTownJiggyTamperer_StopOnceOff(entity);
        break;
    case kObjMsgSceneBegin:
        if (!flag || !PlayerHasFlag(flag))
            Entity_RunCallouts(entity, kCalloutRunning, nullptr);
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8241FDE0
void EntityAvatarShowDownTownJiggyTamperer_StopOnceOff(Entity* entity)
{
    constexpr int32_t kSoundRunning = 4;
    const uint32_t flag = entity->jiggyTamperer.offFlag;
    if (!g_session.hasFirstPlayer || !flag || !PlayerHasFlag(flag) || !HasSlotAnim(entity))
        return;
    Avatar_HoldAnimLayer(entity, 0);
    StopSound(entity, kSoundRunning);
}
