#include <algorithm>
#include <cmath>
#include <iterator>

#include "assets/d3d_texture.h"
#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/achievements.h"
#include "game/actor_mind.h"
#include "game/asset_handlers.h"
#include "game/audio.h"
#include "game/avatar_callouts.h"
#include "game/avatars_showdown_town.h"
#include "game/avatars_showdown_town_util.h"
#include "game/avatars_world_of_sport.h"
#include "game/camera.h"
#include "game/cutscene.h"
#include "game/effect_manager.h"
#include "game/hud_indicators.h"
#include "game/level_elements.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/player_camera.h"
#include "game/ui.h"
#include "game/vehicle_core.h"
#include "game/world_effects.h"
#include "game/world_effects_gate.h"

using namespace showdown_town;

namespace
{
constexpr int32_t kMsgJiggyDisintegrate = 268; // objMsgId_Banjo_Jiggy_Disintegrate

struct MessageJiggyDisintegrate : WorldMessage
{
    Entity* jiggy; // 0x04, the jiggy
};

constexpr int32_t kCounterBase = 58;     // the counters a Jig-O-Vend can have start here
constexpr int32_t kCounterSpecial = 61;  // its cutscene hides the player
constexpr int32_t kSavedPerMachine = 50; // element ids each machine's jiggies can have

constexpr int32_t kTypeJiggy = 327;
constexpr int32_t kTypePlayerVehicle = 385;
constexpr uint16_t kPointDigits = 0x10;
constexpr uint16_t kPointSquares = 0x25;
constexpr const char* kLocator = "jiggySpawnLocator";

constexpr uint32_t kFlagIndicatorOther = 1722;
constexpr uint32_t kFlagTimedOutSeen = 1786;
constexpr int32_t kIndicatorBefore = 37;
constexpr int32_t kIndicatorAfter = 124;
constexpr int32_t kCalloutOut = 9;

constexpr float kGrowTime = 2.0f;
constexpr float kSquaresTime = 3.3f;
constexpr uint32_t kSquaresColour = 0xFFFF3232;
constexpr uint32_t kLayerGrowing = 17;
constexpr uint32_t kLayerOut = 2;
constexpr float kDigitScale = 2.1f;

EntityAvatarJigOVendState& Vend(Entity* entity)
{
    return entity->jigOVend;
}

uint32_t& Counter(const EntityAvatarJigOVendState& own)
{
    return reinterpret_cast<uint32_t&>(g_session.players[0]->counters[own.counter]);
}

// How many it has yet to turn out: the counter goes down only as they're banked.
uint32_t Left(const EntityAvatarJigOVendState& own)
{
    const uint32_t count = Counter(own);
    return count >= own.jiggiesOut.count ? count - own.jiggiesOut.count : 0;
}

bool IsRunning(const EntityAvatarJigOVendState& own)
{
    return !own.readyFlag || PlayerHasFlag(own.readyFlag);
}

JigOVendJiggy* Begin(const EntityAvatarJigOVendState& own)
{
    return InlineArray_Begin<JigOVendJiggy>(own.jiggiesOut);
}

JigOVendJiggy* End(const EntityAvatarJigOVendState& own)
{
    return InlineArray_End<JigOVendJiggy>(own.jiggiesOut);
}

JigOVendJiggy* Find(const EntityAvatarJigOVendState& own, const void* jiggy)
{
    JigOVendJiggy* const end = End(own);
    JigOVendJiggy* const found =
        std::find_if(Begin(own), end, [jiggy](const JigOVendJiggy& entry) { return entry.jiggy == jiggy; });
    return found == end ? nullptr : found;
}

ModelInstance* Model(Entity* entity)
{
    return reinterpret_cast<ModelInstance*>(entity->model);
}

// Sets the body's collision layer; its owner keeps it in savedFilterInfo.
void SetLayer(Entity* jiggy, uint32_t layer)
{
    if (void* const body = jiggy->rigidBody)
    {
        HavokEntity_SetFilterInfo(body, layer);
        hkpWorld_UpdateCollisionFilterOnEntity(t_threadContext.world, body, 0, 1);
    }
    jiggy->savedFilterInfo = layer;
}

// Plays the script the first time, which the flag stands for.
void PlayOnce(Entity* entity, const AssetId* script, uint32_t flag)
{
    if (!*script)
        return;
    WorldScriptRequests_RequestDialog(&entity->world->scriptRequests, script, 0);
    if (flag)
        Player_SetFlag(g_session.players[0], 0, flag, true);
}

// Ends the hologram of the count.
void DropHologram(EntityAvatarJigOVendState& own)
{
    if (!own.countHologram)
        return;
    own.countHologram->isStopped = 1;
    own.countHologram = nullptr;
}

bool FindLocator(Entity* entity)
{
    EntityAvatarJigOVendState& own = Vend(entity);
    if (!own.spawnLocator)
        own.spawnLocator = LocatorList_FindByName(&Model(entity)->effects, kLocator); // its position is scaled by one
    return own.spawnLocator != nullptr;
}

// Where the indicator goes: half up and five in front.
Vec4 IndicatorPosition(Entity* entity)
{
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    return Vec4_Add(entity->position, Vector3_RotateByEuler(angles, Vec4{0.0f, 0.5f, 5.0f, 0.0f}));
}

Matrix44 DigitMatrix(const float* angles, const Vec4& position)
{
    Matrix44 matrix = Matrix44_Multiply(Matrix44_Scaling(kDigitScale, kDigitScale, kDigitScale),
                                        Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromEuler(angles))));
    matrix.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
    return matrix;
}

void SceneBegun(Entity* entity)
{
    EntityAvatarJigOVendState& own = Vend(entity);
    own.isBoltHeadActive = Left(own) != 0;
    Entity_RegisterBoltHead(entity, own.isBoltHeadActive, 0, 0, 0.0f, 0.0f, 0);
    FindLocator(entity);
    if (!own.digitPoint)
        own.digitPoint = Entity_FindModelNode(entity, kPointDigits);
    own.squaresEndCue = entity->world->objectHolder->prizeCue;
}

// The jiggy starts small, among nothing.
void JiggyInserted(Entity* entity, Entity* jiggy)
{
    if (jiggy->tag != kTypeJiggy)
        return;
    const EntityAvatarJigOVendState& own = Vend(entity);
    JigOVendJiggy* const end = End(own);
    for (JigOVendJiggy* entry = Begin(own); entry < end; ++entry)
    {
        if (entry->jiggy != jiggy || entry->outTime >= kGrowTime)
            continue;
        Entity_RunCallouts(jiggy, kCalloutOut, nullptr);
        Entity_SetScale(jiggy, 0.01f, 0);
        SetLayer(jiggy, kLayerGrowing);
    }
}

// Once the squares are done with, the machine runs.
void StepSquares(Entity* entity, GameWorld* world)
{
    EntityAvatarJigOVendState& own = Vend(entity);
    if (!own.squares)
        return;
    own.squaresTime += entity->frameTime;
    if (own.squaresTime < kSquaresTime)
        return;
    own.squares->isStopped = 1;
    own.squaresTime = 0.0f;
    own.squares = nullptr;
    own.haveSquaresEnded = 1;
    if (own.squaresEndCue && (!own.readyFlag || !PlayerHasFlag(own.readyFlag)))
    {
        Audio_PlayCueHash(&own.squaresEndCue, entity->world->audioWorkspace, 1.0f);
        LevelScript_RecordCue(nullptr, &own.squaresEndCue, nullptr, nullptr, entity->world->audioWorkspace, false, nullptr, 1.0f);
    }
    if (own.readyFlag)
        Player_SetFlag(g_session.players[0], 0, own.readyFlag, true);
}
} // namespace

// 0x8241FED0
void EntityAvatarShowDownTownJigOVend_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarShowDownTownJigOVendParams);
}

// 0x8221E620
const ObjectClass* EntityAvatarShowDownTownJigOVend_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarShowDownTownJigOVend_GetSize;
        table.init = EntityAvatarShowDownTownJigOVend_Init;
        table.destroy = EntityAvatarShowDownTownJigOVend_Destroy;
        table.handleMessage = EntityAvatarShowDownTownJigOVend_HandleMessage;
        table.step = EntityAvatarShowDownTownJigOVend_Step;
        table.stepAfterPhysics = EntityAvatarShowDownTownJigOVend_StepAfterPhysics;
        table.addToDrawList = EntityAvatarShowDownTownJigOVend_AddToDrawList;
        return table;
    }();
    return &objectClass;
}

// 0x8241FEE8
int32_t EntityAvatarShowDownTownJigOVend_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity* const entity = AsEntity(object);
    const auto* const params = static_cast<const EntityAvatarShowDownTownJigOVendParams*>(createParams);
    EntityAvatarJigOVendState& own = Vend(entity);
    entity->gridEntry.skipsAutoUpdate = 1;
    own.counter = WorldChallenges_FindGameCounter(params->counterName);
    own.jiggyLifetime = params->jiggyLifetime;
    own.haveSquaresEnded = 0;
    own.jiggySpeed = params->jiggySpeed;
    own.squaresTime = 0.0f;
    own.jiggyAsset = params->jiggyAsset;
    own.digitPoint = nullptr;
    own.readyFlag = GameFlagByName(params->readyFlagName);
    own.readyCutscene = params->readyCutscene;
    own.heldScript = params->heldScript;
    own.nearScript = params->nearScript;
    own.heldFlag = GameFlagByName(params->heldFlagName);
    own.nearFlag = GameFlagByName(params->nearFlagName);
    own.nearDistanceSquared = params->nearDistance * params->nearDistance;
    own.isIndicatorShown = 0;
    InlineArray_Init(&own.jiggiesOut, sizeof(JigOVendJiggy), 0, 0);
    for (int32_t i = 0; i < 10; ++i)
        own.digitModels[i] = ModelInstance_Create(&params->digitModels[i], 0, nullptr, nullptr);
    own.digitTime = 0.0f;
    if (params->modelTexture)
    {
        if (ModelInstance* const model = Model(entity))
        {
            own.modelTexture = static_cast<TextureAsset*>(Asset_Get(&params->modelTexture, 0));
            D3DTexture* texture = nullptr;
            TextureResource_D3DTexture(own.modelTexture, &texture);
            model->renderGraph->attachmentTexture = texture;
        }
    }
    EntityAvatarShowDownTownJigOVend_RestoreJiggies(
        entity, reinterpret_cast<GameWorld*>(Caff_Pointer(params->worldAddress)));
    return 1;
}

// 0x824200A8
void EntityAvatarShowDownTownJigOVend_Destroy(Object* object)
{
    EntityAvatarJigOVendState& own = Vend(AsEntity(object));
    for (ModelInstance* const digit : own.digitModels)
    {
        if (digit)
            DelayedRelease_Free(digit);
    }
    if (own.modelTexture)
        Asset_Release(own.modelTexture);
    DropHologram(own);
    InlineArray_Free(&own.jiggiesOut);
}

// 0x82420118
void EntityAvatarShowDownTownJigOVend_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarJigOVendState& own = Vend(entity);
    if (!IsRunning(own) && Left(own) && own.readyCutscene && !own.playingCutscene && !world->holds.holdCounts[1] &&
        world->holds.releaseTimers[1] <= 0.0f)
    {
        own.playingCutscene = CutscenePlayer_Play(world->cutscenePlayer, &own.readyCutscene, 0, 0, 1);
        EntityGroupPauses_HoldOrRelease(&world->holds, kAllGroups, 0);
        if (own.counter == kCounterSpecial)
            EntityAvatarShowDownTownJigOVend_HidePlayerAndVehicle(world, 1);
    }
    else if (own.nearFlag && !PlayerHasFlag(own.nearFlag) && Left(own))
    {
        if (const Entity* const avatar = World_GetLocalPlayerActor(world))
        {
            const Vec4 offset = Vec4_Sub(avatar->position, entity->position);
            if (Vec4_Dot3(offset, offset) < own.nearDistanceSquared)
                PlayOnce(entity, &own.nearScript, own.nearFlag);
        }
    }
    StepSquares(entity, world);

    const int32_t active = Left(own) != 0;
    if (own.isBoltHeadActive != active)
    {
        Entity_SetBoltHeadActive(entity, active);
        own.isBoltHeadActive = active;
    }
    EntityAvatarShowDownTownJigOVend_UpdateIndicatorAndHologram(entity, world);
    avatar_Step(entity, world);
    EntityAvatarShowDownTownJigOVend_UpdateSpawnedJiggies(entity);
    EntityAvatarShowDownTownJigOVend_UpdateDigits(entity);
    own.haveSquaresEnded = 0;
}

// 0x824204C0. The avatar's own step isn't called.
void EntityAvatarShowDownTownJigOVend_StepAfterPhysics(Entity* entity, GameWorld*)
{
    const EntityAvatarJigOVendState& own = Vend(entity);
    JigOVendJiggy* const end = End(own);
    for (JigOVendJiggy* entry = Begin(own); entry < end; ++entry)
    {
        if (!entry->isHalfSize || entry->collides)
            continue;
        SetLayer(entry->jiggy, kLayerOut);
        if (void* const body = entry->jiggy->rigidBody)
        {
            hkpWorldObject_AddProperty(body, 0x201D, 1);
            hkpWorldObject_AddProperty(body, 0x2023, 1);
        }
        entry->collides = 1;
    }
}

// 0x82420580
void EntityAvatarShowDownTownJigOVend_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarJigOVendState& own = Vend(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgGeneralActivate:
        if ((!own.readyFlag || !PlayerHasFlag(own.readyFlag)) && Left(own))
            EntityAvatarShowDownTownJigOVend_StartSquares(entity);
        break;
    case kObjMsgAvatarSerialise:
        EntityAvatarShowDownTownJigOVend_SaveJiggies(entity, static_cast<const WorldMessageSerialise*>(message));
        break;
    case kObjMsgSceneAvatarInserted:
        JiggyInserted(entity, static_cast<Entity*>(static_cast<const WorldMessageAvatarInserted*>(message)->object));
        break;
    case kObjMsgSceneAvatarRemoved:
        if (JigOVendJiggy* const entry =
                Find(own, static_cast<const WorldMessageAvatarInserted*>(message)->object))
            InlineArray_RemoveUnordered(&own.jiggiesOut, entry);
        break;
    case kObjMsgSceneBegin:
        SceneBegun(entity);
        break;
    case kObjMsgSceneCutsceneFree:
        if (static_cast<const WorldMessageObject*>(message)->object == own.playingCutscene)
        {
            own.playingCutscene = nullptr;
            EntityGroupPauses_HoldOrRelease(&entity->world->holds, kAllGroups, 1);
            if (own.counter == kCounterSpecial)
                EntityAvatarShowDownTownJigOVend_HidePlayerAndVehicle(entity->world, 0);
        }
        break;
    case kObjMsgBanjoBoltHeadActivated:
    {
        EntityAvatarShowDownTownJigOVend_SpawnJiggyAtLocator(entity);
        auto* const activated = static_cast<WorldMessageBoltHeadActivated*>(message);
        activated->canTurnAgain = Left(own) != 0;
        activated->releasesTurner = !activated->canTurnAgain;
        break;
    }
    case kObjMsgBanjoBoltHeadLockOn:
        static_cast<WorldMessageBoltHeadLockOn*>(message)->canBeTurned = 1;
        if (own.heldFlag && !PlayerHasFlag(own.heldFlag))
            PlayOnce(entity, &own.heldScript, own.heldFlag);
        break;
    case kObjMsgBanjoJiggyBanked:
        if (JigOVendJiggy* const entry = Find(own, static_cast<const WorldMessageObject*>(message)->object))
        {
            --Counter(own);
            Player_NoteProgressTime(g_session.players[0]);
            InlineArray_RemoveUnordered(&own.jiggiesOut, entry);
        }
        break;
    case kObjMsgBanjoJiggyBeingSuckedUp:
        if (JigOVendJiggy* const entry = Find(own, static_cast<const WorldMessageObject*>(message)->object))
            entry->isBanked = 1;
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82420AD8. The digits take over entries made for the machine itself.
WorldDrawEntry* EntityAvatarShowDownTownJigOVend_AddToDrawList(Entity* entity, void* const* localPlayers,
                                                                     WorldDrawList* list)
{
    const EntityAvatarJigOVendState& own = Vend(entity);
    if (!entity->model)
        return nullptr;
    Entity_AddToDrawList(entity, localPlayers, list);
    WorldDrawEntry* entry = Entity_AddToDrawList(entity, localPlayers, list);
    if (!entry)
        return nullptr;
    entry->model = own.digitModels[own.digits[1].digit];
    *entry->frames = own.digits[1].transform;
    if (own.digits[0].digit)
    {
        entry = Entity_AddToDrawList(entity, localPlayers, list);
        entry->model = own.digitModels[own.digits[0].digit];
        *entry->frames = own.digits[0].transform;
    }
    return entry;
}

// 0x82420BE8
void EntityAvatarShowDownTownJigOVend_SpawnJiggyAtLocator(Entity* entity)
{
    EntityAvatarJigOVendState& own = Vend(entity);
    Vec4 position{};
    Vec4 axis{};
    float angles[3]{};
    EntityAvatarShowDownTownJigOVend_GetSpawnLocatorTransform(entity, &position, angles, &axis);
    angles[0] -= 4.712389f;
    Entity* const jiggy =
        AsEntity(World_CreateObjectAt(entity->world, &own.jiggyAsset, &position, angles, 1.0f, 0, 0, 0));
    if (!jiggy)
        return;
    const float length = Vec4_Length3(axis);
    jiggy->velocity = length == 0.0f ? Vec4{} : Vec4_Scaled(axis, own.jiggySpeed / length);
    auto* const entry = static_cast<JigOVendJiggy*>(InlineArray_PushZeroed(&own.jiggiesOut));
    entry->jiggy = jiggy;
    entry->isOut = 1;
}

// 0x82420D00. They grow to their size in two seconds, and go once they have been out too long.
void EntityAvatarShowDownTownJigOVend_UpdateSpawnedJiggies(Entity* entity)
{
    EntityAvatarJigOVendState& own = Vend(entity);
    const float time = entity->frameTime;
    JigOVendJiggy* end = End(own);
    for (JigOVendJiggy* entry = Begin(own); entry < end; ++entry)
    {
        entry->outTime += time;
        if (entry->outTime >= kGrowTime)
        {
            if (!entry->isFullSize)
            {
                entry->isFullSize = 1;
                Entity_SetScale(entry->jiggy, 1.0f, 1);
            }
        }
        else
        {
            const float scale = std::max(entry->outTime * 0.5f, 0.001f);
            Entity_SetScale(entry->jiggy, scale, 1);
            if (scale > 0.5f)
                entry->isHalfSize = 1;
            entry->jiggy->savedFilterInfo = kLayerGrowing;
        }

        if (entry->isLeaving)
        {
            entry->leavingTime += time;
            if (entry->leavingTime > kSquaresTime || own.haveSquaresEnded)
            {
                entry->isOut = 0;
                InlineArray_Remove(&own.jiggiesOut, entry);
                --end;
                --entry;
            }
        }
        else if (entry->isOut && entry->outTime > own.jiggyLifetime && !entry->isBanked)
        {
            MessageJiggyDisintegrate message{};
            WorldMessage_Init(&message, kMsgJiggyDisintegrate);
            message.jiggy = entry->jiggy;
            EntityAvatarShowDownTownJigOVend_StartSquares(entity);
            WorldMessages_Post(entity->world, &message);
            entry->jiggy->objectClass->handleMessage(reinterpret_cast<Object*>(entry->jiggy), &message);
            if (!PlayerHasFlag(kFlagTimedOutSeen))
            {
                AssetId dialog = 0;
                if (NamedAssets_Find("instructions_jiggytimedout", &dialog))
                    Dialog_QueueAsset(entity->world->level->dialogQueue, &dialog,
                                         reinterpret_cast<SceneListObject*>(entity), g_session.players[0], "",
                                         1, nullptr, 0, nullptr, 0, 0, 0, 0);
                Player_SetFlag(g_session.players[0], 0, kFlagTimedOutSeen, true);
            }
            entry->leavingTime = 0.0f;
            entry->isLeaving = 1;
        }
    }
}

// 0x82420F50
int32_t EntityAvatarShowDownTownJigOVend_StartSquares(Entity* entity)
{
    EntityAvatarJigOVendState& own = Vend(entity);
    if (own.squares)
        return 0;
    Vec4 point{};
    Entity_GetPointLocalPosition(entity, kPointSquares, &point);
    own.squares = new FallingSquaresEffect(entity->world, Vec4_Through(point, entity->transform), kSquaresColour);
    Entity_RunCallouts(entity, kCalloutOut, nullptr);
    own.haveSquaresEnded = 0;
    own.squaresTime = 0.0f;
    return 1;
}

// 0x82421040
int32_t EntityAvatarShowDownTownJigOVend_GetSpawnLocatorTransform(Entity* entity, Vec4* position, float* angles,
                                                                  Vec4* axis)
{
    if (!FindLocator(entity))
        return 0;
    const Effect* const locator = Vend(entity).spawnLocator;
    if (position)
        *position = locator->placedPosition;
    if (axis)
        *axis = locator->placedAxis;
    if (angles)
    {
        float pitch = 0.0f;
        float yaw = 0.0f;
        Vector3_ToPitchYaw(&pitch, &yaw, locator->placedAxis);
        angles[0] = pitch;
        angles[1] = yaw;
        angles[2] = 0.0f;
    }
    return 1;
}

// 0x82421138
int32_t EntityAvatarShowDownTownJigOVend_GetModelNode(Entity* entity,
                                                                           const ModelNode** point, Vec4* out,
                                                                           uint16_t id)
{
    if (!*point && id)
        *point = Entity_FindModelNode(entity, id);
    if (!*point)
    {
        if (out)
            *out = Vec4{};
        return 0;
    }
    if (out)
        ModelNode_GetPosition(*point, &entity->transform, vehicle_core::BoneSlot(entity), out);
    return 1;
}

// 0x82421240. The digits face the camera and bob, 99 at the most.
void EntityAvatarShowDownTownJigOVend_UpdateDigits(Entity* entity)
{
    EntityAvatarJigOVendState& own = Vend(entity);
    const uint32_t left = IsRunning(own) ? Left(own) : 0;
    own.digitTime += entity->frameTime;
    float base[3];
    Entity_GetWorldAngles(entity, base);
    EntityAvatarJiggyBankDigit& tens = own.digits[0];
    EntityAvatarJiggyBankDigit& units = own.digits[1];
    tens.offset.x = -0.3f;
    tens.offset.y = 0.0f;
    tens.offset.z = 0.0f;
    units.offset.x = left >= 10 ? 0.3f : 0.0f;
    units.offset.y = 0.0f;
    units.offset.z = 0.0f;
    float camera[3];
    QuaternionToAngles(g_currentCamera->rotation, camera);

    Vec4 middle;
    if (EntityAvatarShowDownTownJigOVend_GetModelNode(entity, &own.digitPoint, &middle, 0))
    {
        const float angles[3] = {Math_PolynomialSin(own.digitTime) * 0.2f + base[0],
                                 Math_PolynomialCos(own.digitTime) * -0.2f + camera[1],
                                 Math_PolynomialCos(own.digitTime) * 0.1f + base[2]};
        for (EntityAvatarJiggyBankDigit& digit : own.digits)
        {
            std::copy(std::begin(angles), std::end(angles), digit.angles);
            digit.transform = DigitMatrix(angles, Vec4_Add(Vector3_RotateByEuler(angles, digit.offset), middle));
        }
        units.digit = static_cast<uint8_t>(left % 10);
        tens.digit = static_cast<uint8_t>(std::min(left / 10, 9u));
    }
    if (units.digit >= 10 || tens.digit >= 10)
        return;
    ModelInstance_Update(own.digitModels[units.digit], &g_identityMatrix, -1, entity->frameTime);
    if (tens.digit != units.digit && left > 9)
        ModelInstance_Update(own.digitModels[tens.digit], &g_identityMatrix, -1, entity->frameTime);
}

// 0x82422048
void EntityAvatarShowDownTownJigOVend_SaveJiggies(Entity* entity, const WorldMessageSerialise* message)
{
    const EntityAvatarJigOVendState& own = Vend(entity);
    auto id = static_cast<uint16_t>((own.counter - kCounterBase) * kSavedPerMachine);
    JigOVendJiggy* const end = End(own);
    for (const JigOVendJiggy* entry = Begin(own); entry < end; ++entry, ++id)
    {
        if (!entry->isOut || entry->outTime < kGrowTime || entry->outTime >= own.jiggyLifetime)
            continue;
        const Vec4 position = entry->jiggy->position;
        const Vec4 rotation = entry->jiggy->rotation;
        const auto age = static_cast<uint16_t>(static_cast<int32_t>(std::floor(entry->outTime)));
        const auto inContainer =
            static_cast<uint16_t>(World_IsEntityInVehicleContainer(entry->jiggy->world, entry->jiggy));
        WorldPendingTask_AddPlacement(message->task, &position, &rotation, 1, inContainer, id, age);
    }
}

// 0x82422148
void EntityAvatarShowDownTownJigOVend_RestoreJiggies(Entity* entity, GameWorld* world)
{
    constexpr uint16_t kTaskIdMask = 0x1FFF;
    constexpr uint16_t kTaskKindJiggy = 0x2000;
    constexpr uint16_t kTaskInFrame = 0x8000;
    EntityAvatarJigOVendState& own = Vend(entity);
    const WorldPendingTask* const task = world->pendingTask;
    if (!task)
        return;
    const auto first = static_cast<uint16_t>((own.counter - kCounterBase) * kSavedPerMachine);
    const auto last = static_cast<uint16_t>(first + kSavedPerMachine);
    const auto* const end = InlineArray_End<const WorldPendingTaskPlacement>(task->placements);
    for (uint16_t id = first; id < last; ++id)
    {
        const auto* saved = InlineArray_Begin<const WorldPendingTaskPlacement>(task->placements);
        while (saved < end &&
               ((saved->elementIdAndKind & kTaskIdMask) != id || (saved->elementIdAndKind & ~kTaskIdMask) != kTaskKindJiggy))
            ++saved;
        if (saved >= end)
            return;
        Vec4 position{saved->position[0], saved->position[1], saved->position[2], 0.0f};
        Vec4 rotation = Quaternion_Decompress32(&saved->rotation);
        if (saved->ageAndInFrame & kTaskInFrame)
            WorldPendingTask_MoveToPlayerFrame(world, task, &position, &rotation);
        float angles[3];
        QuaternionToAngles(rotation, angles);
        Entity* const jiggy = AsEntity(World_CreateObjectAt(world, &own.jiggyAsset, &position, angles, 1.0f, 0, 0, 0));
        if (!jiggy)
            continue;
        auto* const entry = static_cast<JigOVendJiggy*>(InlineArray_Push(&own.jiggiesOut));
        *entry = JigOVendJiggy{};
        entry->jiggy = jiggy;
        entry->outTime = static_cast<float>(saved->ageAndInFrame & 0x7FFF);
        entry->isOut = 1;
        entry->isFullSize = 1;
        entry->isHalfSize = 1;
        entry->collides = 1;
    }
}

// 0x82422408
void EntityAvatarShowDownTownJigOVend_HidePlayerAndVehicle(GameWorld* world, int32_t hide)
{
    Entity* hidden = nullptr;
    auto* const end = InlineArray_End<WorldObjectEntry>(world->objects);
    for (auto* entry = InlineArray_Begin<WorldObjectEntry>(world->objects); entry < end; ++entry)
    {
        if (entry->type == kTypePlayerVehicle)
        {
            hidden = reinterpret_cast<Entity*>(entry->object);
            break;
        }
    }
    const auto set = [hide](Entity* entity) {
        if (!entity)
            return;
        if (hide && !entity->hiddenCount)
            Hide(entity);
        else if (!hide && entity->hiddenCount)
            Unhide(entity);
    };
    set(hidden);
    set(World_GetLocalPlayerActor(world));
}

// 0x82422528. With over 99 left the hologram is made again each step, as hologramCount keeps the 99 it shows.
void EntityAvatarShowDownTownJigOVend_UpdateIndicatorAndHologram(Entity* entity, GameWorld* world)
{
    constexpr int32_t kMostShown = 99;
    EntityAvatarJigOVendState& own = Vend(entity);
    auto left = static_cast<int32_t>(Left(own));
    if (Entity* const avatar = World_GetLocalPlayerActor(world))
    {
        HudIndicatorSet* const set = world->level->indicators.levelSet;
        bool shown = left > 0;
        const bool after = PlayerHasFlag(kFlagIndicatorOther);
        if (!after)
        {
            own.awaitsIndicatorChange = 1;
        }
        else if (own.awaitsIndicatorChange)
        {
            shown = false; // for a step, so the indicator changes
            own.awaitsIndicatorChange = 0;
        }
        if (shown)
        {
            if (!own.isIndicatorShown)
            {
                const Vec4 position = IndicatorPosition(entity);
                HudIndicators_Add(world, set, avatar->player, nullptr, &position,
                                  after ? kIndicatorAfter : kIndicatorBefore, 1, 0, nullptr, false);
                own.isIndicatorShown = 1;
            }
        }
        else
        {
            if (own.isIndicatorShown)
            {
                const Vec4 position = IndicatorPosition(entity);
                HudIndicators_Remove(set, avatar->player, nullptr, &position);
                own.isIndicatorShown = 0;
            }
            DropHologram(own);
        }
    }

    if (left <= 0)
    {
        DropHologram(own);
        return;
    }
    if (own.hologramCount != left)
        DropHologram(own);
    if (own.countHologram)
        return;
    left = std::min(left, kMostShown);
    const int32_t tens = left / 10;
    Vec4 position = entity->position;
    position.y += 3.0f;
    own.countHologram = new HologramEffect(world, nullptr, nullptr, nullptr, tens > 0 ? own.digitModels[tens] : nullptr,
                                   own.digitModels[left % 10], 250.0f, 10.0f, 500.0f, 3.0f, 30.0f, position, 1, 1, 0);
    own.hologramCount = left;
}
