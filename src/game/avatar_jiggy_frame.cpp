#include "game/avatar_jiggy_frame.h"

#include <algorithm>
#include <cstring>
#include <iterator>

#include "core/caff.h"
#include "core/math.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/anim_layers.h"
#include "game/animation.h"
#include "game/avatars_misc_util.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/multiplayer.h"
#include "game/scene_control_common.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/state_common.h"
#include "game/ui.h"
#include "game/world_clock.h"
#include "game/world_effects.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kPlaces = 6;
constexpr const char* kLocator = "transformLocator1";

EntityAvatarJiggyFrameState& Fields(Entity* entity)
{
    return entity->jiggyFrame;
}

// The object swells once as its animation starts, and by its own scale.
void GrowBounds(EntityAvatarJiggyFrameState::Part* part)
{
    constexpr float kGrowth = 10.0f;
    Entity* const made = part->entity;
    if (!made->isShownInSlot[0] || part->hasGrownBounds)
        return;
    made->sphereRadius = made->modelScale * made->sphereRadius * made->scaleZ * kGrowth;
    part->hasGrownBounds = 1;
}

bool AnimationOver(const Entity* made)
{
    const Animation* const animation = made->animSlots ? made->animSlots->slots[0]->animation : nullptr;
    return !animation || Animation_IsFinished(animation);
}

// Makes the object and has it appear out of squares.
void Appear(Entity* entity, int32_t place, int32_t part, const uint32_t* cue)
{
    constexpr int32_t kTextureSize = 0x200;
    constexpr float kRise = 20.0f; // flt_821024E4
    EntityAvatarJiggyFrameState& own = Fields(entity);
    EntityAvatarJiggyFrame_CreatePlaceObject(entity, place, part);
    Entity* const made = own.places[place].parts[part].entity;
    EntityAvatarJiggyFrame_PlayObjectAnimation(entity, made);
    EntityAvatarJiggyFrame_ShowObjectLocator(entity, made, true);
    if (GameWorld* const world = entity->world)
        new EntityGenerateEffect(world, made, nullptr, own.squareSpread, own.squareTime, 0.0f, kTextureSize, kRise, 1);
    own.places[place].stateTimeLeft = own.squareTime + own.squareSpread;
    EntityAvatarJiggyFrame_PlayCue(entity, cue);
}

// Makes the object if it isn't there and puts it in its place.
Entity* PutInPlace(Entity* entity, int32_t place, int32_t part)
{
    EntityAvatarJiggyFrame_CreatePlaceObject(entity, place, part);
    const EntityAvatarJiggyFrameState::Place& slot = Fields(entity).places[place];
    MoveTo(slot.parts[part].entity, Vec4_Through(slot.offset, entity->transform));
    return slot.parts[part].entity;
}

void PlayDialog(Entity* entity, const char* name, uint32_t flag)
{
    Profile* const player = g_session.players[0];
    const AssetId dialog = AssetId_FromName(name, 0);
    Dialog_QueueAsset(entity->world->level->dialogQueue, &dialog, nullptr, player, "", 1, nullptr, 0, nullptr, 0, 0,
                         0, 0);
    Player_SetFlag(player, 0, flag, true);
}
} // namespace

// 0x824060C0
const ObjectClass* EntityAvatarJiggyFrame_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarJiggyFrame_GetSize;
        table.init = EntityAvatarJiggyFrame_Init;
        table.destroy = EntityAvatarJiggyFrame_Destroy;
        table.handleMessage = EntityAvatarJiggyFrame_HandleMessage;
        table.step = EntityAvatarJiggyFrame_Step;
        table.stepAfterPhysics = EntityAvatarJiggyFrame_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x824060A8. The Xbox's own entity is 3312 bytes.
void EntityAvatarJiggyFrame_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarJiggyFrameParams);
}

// 0x82406150
int32_t EntityAvatarJiggyFrame_Init(Object* object, const ObjCreateParams* params)
{
    constexpr uint16_t kFirstPlaceNode = 37;
    Entity* const entity = AsEntity(object);
    EntityAvatarJiggyFrameState& own = Fields(entity);
    const auto& ownParams = *static_cast<const EntityAvatarJiggyFrameParams*>(params);
    for (int32_t i = 0; i < kPlaces; ++i)
    {
        EntityAvatarJiggyFrameState::Place& place = own.places[i];
        place.wonCount = 0;
        place.state = 0;
        place.stateTimeLeft = 0.0f;
        for (int32_t part = 0; part < 2; ++part)
        {
            place.parts[part].entity = nullptr;
            place.parts[part].modelAsset = ownParams.partModels[part][i];
            place.parts[part].gameFlag = GameFlagByName(ownParams.partFlagNames[part][i]);
            place.parts[part].hasGrownBounds = 0;
        }
        if (ownParams.usesModelNodes)
        {
            const ModelNode* const node =
                avatar_FindModelNodeById(entity, static_cast<uint16_t>(kFirstPlaceNode + i));
            place.offset = node ? Vec4{node->x, node->y, node->z, 0.0f} : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        }
        else
        {
            place.offset = Vec4_FromFloats(ownParams.placePositions[i]);
        }
    }
    own.unk1E0 = ownParams.unk54C;
    own.unk1F0 = Vec4_FromFloats(ownParams.unk540);
    own.squareSpread = ownParams.squareSpread;
    own.squareTime = ownParams.squareTime;
    own.unk208 = ownParams.unk550;
    own.unk20C = ownParams.unk55C;
    own.firstPlacedCue = ownParams.firstPlacedCue;
    own.secondPlacedCue = ownParams.secondPlacedCue;
    own.firstAppearCue = ownParams.firstAppearCue;
    own.secondAppearCue = ownParams.secondAppearCue;
    own.animation = ownParams.animation;
    own.animationEvents = ownParams.animationEvents;
    return 1;
}

// 0x82406780
void EntityAvatarJiggyFrame_Destroy(Object* object)
{
    for (EntityAvatarJiggyFrameState::Place& place : Fields(AsEntity(object)).places)
    {
        for (EntityAvatarJiggyFrameState::Part& part : place.parts)
        {
            if (part.entity)
                Entity_RemoveWithChildren(part.entity, 0);
            part.entity = nullptr;
        }
    }
}

// 0x824067D8
void EntityAvatarJiggyFrame_Step(Entity* entity, GameWorld* world)
{
    constexpr float kGlowTime = 1.2f;       // flt_8210389C
    constexpr float kGlowTurn = 2.6179938f; // flt_8210A550, half a turn in that time
    constexpr float kGlowStrength = 0.15f;  // flt_821003D8
    constexpr uint32_t kWhite = 0xFFFFFFFF;
    constexpr uint32_t kSeeThrough = 0x20;
    for (int32_t i = 0; i < kPlaces; ++i)
    {
        EntityAvatarJiggyFrameState::Place& place = Fields(entity).places[i];
        Entity* const first = place.parts[0].entity;
        Entity* const second = place.parts[1].entity;
        switch (place.state)
        {
        case 1:
        case 6:
            if (WorldClock_CountDown(&world->clock, &place.stateTimeLeft))
                EntityAvatarJiggyFrame_SetPlaceState(entity, i, place.state + 1);
            break;
        case 2:
            GrowBounds(&place.parts[0]);
            if (AnimationOver(first))
                EntityAvatarJiggyFrame_SetPlaceState(entity, i, 3);
            break;
        case 3:
        case 8:
            if (WorldClock_CountDown(&world->clock, &place.stateTimeLeft))
            {
                EntityAvatarJiggyFrame_SetPlaceState(entity, i, place.state + 1);
            }
            else if (place.stateTimeLeft < kGlowTime)
            {
                const float swell = Math_PolynomialSin(place.stateTimeLeft * kGlowTurn);
                if (place.state == 3)
                    Entity_SetTintAndGlow(first, 1, kWhite, 0.0f, 1.0f, swell + 1.0f, 1, 1);
                else
                    Entity_SetTintAndGlow(second, 1, kWhite, swell * kGlowStrength, 1.0f, swell + 1.0f, 1, 1);
            }
            break;
        case 7:
        {
            GrowBounds(&place.parts[1]);
            if (AnimationOver(second))
            {
                EntityAvatarJiggyFrame_SetPlaceState(entity, i, 8);
                break;
            }
            // The first object fades out over the end of the second one's animation.
            const float left = 1.0f - Actor_GetPrimaryAnimTime(second);
            if (left < 0.4f && first)
            {
                const float opacity = Clamp01(left * 2.5f);
                first->colourWeight = 1.0f;
                first->colour.w = opacity;
                if (opacity >= 1.0f)
                    first->drawFlags &= ~kSeeThrough;
                else
                    first->drawFlags |= kSeeThrough;
            }
            break;
        }
        default:
            break;
        }
    }
    avatar_Step(entity, world);
}

// 0x82406AD0
void EntityAvatarJiggyFrame_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    for (int32_t i = 0; i < kPlaces; ++i)
    {
        const int32_t state = Fields(entity).places[i].state;
        if (state == 4 || state == 9)
            EntityAvatarJiggyFrame_SetPlaceState(entity, i, state + 1);
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x82406B40
void EntityAvatarJiggyFrame_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarJiggyFrameState& own = Fields(entity);
    uint32_t place = kPlaces;
    int32_t award = 0;
    bool shown = false;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgGeneralActivate:
    case kObjMsgAvatarExplode:
        EntityAvatarJiggyFrame_SyncSlotsFromPlayerFlags(entity, true);
        avatar_HandleMessage(object, message);
        return;
    case kObjMsgAvatarSceneInsert:
        avatar_HandleMessage(object, message);
        EntityAvatarJiggyFrame_SyncSlotsFromPlayerFlags(entity, false);
        return;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        for (EntityAvatarJiggyFrameState::Place& slot : own.places)
        {
            for (EntityAvatarJiggyFrameState::Part& part : slot.parts)
            {
                if (part.entity == removed)
                    part.entity = nullptr;
            }
        }
        avatar_HandleMessage(object, message);
        return;
    }
    case kObjMsgBanjoJiggyFrameAward:
    {
        const auto& awarded = *static_cast<const WorldMessageJiggyFrameAward*>(message);
        place = awarded.place;
        award = awarded.isSecond ? 2 : 1;
        shown = awarded.isShown != 0;
        break;
    }
    case kObjMsgBanjoJiggyFrameAwardBasedOnFlag:
    {
        const auto& awarded = *static_cast<const WorldMessageJiggyFrameAwardFlag*>(message);
        shown = awarded.isShown != 0;
        for (uint32_t i = 0; i < kPlaces && !award; ++i)
        {
            for (int32_t part = 0; part < 2 && !award; ++part)
            {
                if (own.places[i].parts[part].gameFlag != awarded.gameFlag)
                    continue;
                place = i;
                award = part + 1;
            }
        }
        break;
    }
    default:
        avatar_HandleMessage(object, message);
        return;
    }

    if (place >= kPlaces || award <= own.places[place].wonCount)
        return;
    own.places[place].wonCount = award;
    if (award == 1)
        EntityAvatarJiggyFrame_SetPlaceState(entity, static_cast<int32_t>(place), shown ? 1 : 5);
    else
        EntityAvatarJiggyFrame_SetPlaceState(entity, static_cast<int32_t>(place), shown ? 6 : 10);
}

// 0x82406D00
void EntityAvatarJiggyFrame_SetPlaceState(Entity* entity, int32_t place, int32_t state)
{
    constexpr float kGlowDelay = 2.2f; // flt_8210A248
    EntityAvatarJiggyFrameState& own = Fields(entity);
    EntityAvatarJiggyFrameState::Place& slot = own.places[place];
    if (state <= slot.state)
        return;
    switch (slot.state)
    {
    case 1:
        EntityAvatarJiggyFrame_ShowObjectLocator(entity, slot.parts[0].entity, false);
        break;
    case 2:
        Avatar_ClearAnimLayer(slot.parts[0].entity, 0);
        break;
    case 6:
        EntityAvatarJiggyFrame_ShowObjectLocator(entity, slot.parts[1].entity, false);
        break;
    case 7:
        Avatar_ClearAnimLayer(slot.parts[1].entity, 0);
        break;
    default:
        break;
    }
    slot.state = state;
    switch (state)
    {
    case 1:
        Appear(entity, place, 0, &own.firstAppearCue);
        break;
    case 2:
        Avatar_ReleaseAnimLayer(PutInPlace(entity, place, 0), 0);
        break;
    case 3:
        slot.stateTimeLeft = kGlowDelay;
        EntityAvatarJiggyFrame_PlayCue(entity, &own.firstPlacedCue);
        break;
    case 4:
    case 5:
        PutInPlace(entity, place, 0);
        EntityAvatarJiggyFrame_PlayCarparkCompletionDialog(entity);
        break;
    case 6:
        Appear(entity, place, 1, &own.secondAppearCue);
        break;
    case 7:
        Avatar_ReleaseAnimLayer(PutInPlace(entity, place, 1), 0);
        break;
    case 8:
        slot.stateTimeLeft = kGlowDelay;
        EntityAvatarJiggyFrame_PlayCue(entity, &own.secondPlacedCue);
        break;
    case 9:
    case 10:
        if (slot.parts[0].entity)
            Entity_RemoveWithChildren(slot.parts[0].entity, 0);
        PutInPlace(entity, place, 1);
        EntityAvatarJiggyFrame_PlayCarparkCompletionDialog(entity);
        break;
    default:
        break;
    }
}

// 0x82407120
void EntityAvatarJiggyFrame_CreatePlaceObject(Entity* entity, int32_t place, int32_t part)
{
    constexpr int32_t kAvatarType = 2; // the avatar class
    EntityAvatarJiggyFrameState::Place& slot = Fields(entity).places[place];
    EntityAvatarJiggyFrameState::Part& made = slot.parts[part != 0];
    if (made.entity)
        return;

    const Vec4 position = Vec4_Through(slot.offset, entity->transform);
    float angles[3];
    QuaternionToAngles(entity->rotation, angles);
    if (Entity_GetParentKind(entity))
    {
        float parent[3];
        Euler_FromMatrixNormalized(parent, entity->attachment->parentFrame);
        for (int32_t i = 0; i < 3; ++i)
            angles[i] += parent[i];
    }

    AvatarParams params;
    AvatarParams_InitDefaults(&params);
    String_Printf(params.definitionName, sizeof(params.definitionName), "objDefId_%s", ObjectType_Name(kAvatarType));
    params.worldAddress = Caff_Address(entity->world);
    params.position[0] = position.x;
    params.position[1] = position.y;
    params.position[2] = position.z;
    std::memcpy(params.anglesAndScale, angles, sizeof(angles));
    params.modelId = made.modelAsset;
    params.takesBodyFromAsset = 0;
    params.mass = 1.0f;
    made.entity = AsEntity(Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(&params)), &params, nullptr));
}

// 0x82407508
void EntityAvatarJiggyFrame_PlayCue(Entity* entity, const uint32_t* cue)
{
    if (entity->world && cue && *cue)
        scene_control::PlayCue(entity->world, cue);
}

// 0x82407590
void EntityAvatarJiggyFrame_SyncSlotsFromPlayerFlags(Entity* entity, bool shown)
{
    if (!g_session.hasFirstPlayer)
        return;
    for (int32_t i = 0; i < kPlaces; ++i)
    {
        EntityAvatarJiggyFrameState::Place& place = Fields(entity).places[i];
        if (PlayerHasFlag(place.parts[1].gameFlag))
        {
            if (place.wonCount >= 2)
                continue;
            place.wonCount = 2;
            EntityAvatarJiggyFrame_SetPlaceState(entity, i, shown ? 6 : 10);
        }
        else if (PlayerHasFlag(place.parts[0].gameFlag) && place.wonCount < 1)
        {
            place.wonCount = 1;
            EntityAvatarJiggyFrame_SetPlaceState(entity, i, shown ? 1 : 5);
        }
    }
}

// 0x82407688
void EntityAvatarJiggyFrame_ShowObjectLocator(Entity* entity, Entity* made, bool shown)
{
    const GameWorld* const world = entity->world;
    if (!world || !made->model || !world->effectManager)
        return;
    Effect* const locator = LocatorList_FindByName(&Model(made)->effects, kLocator);
    if (!locator)
        return;
    if (shown)
        Effect_Activate(locator);
    else
        Effect_Deactivate(locator);
}

// 0x82407700
void EntityAvatarJiggyFrame_PlayObjectAnimation(Entity* entity, Entity* made)
{
    const EntityAvatarJiggyFrameState& own = Fields(entity);
    AnimMixParams mix;
    mix.blendType = 32;
    mix.layerFade = 0.2f;
    mix.wrapMode = 1;
    mix.endMode = 64;
    mix.playFade = 0.2f;
    mix.eventsId = own.animationEvents;
    avatar_PlayAnimInSlot(made, 0, &mix, &own.animation);
    Avatar_HoldAnimLayer(made, 0);
}

// 0x824077B0
void EntityAvatarJiggyFrame_PlayCarparkCompletionDialog(Entity* entity)
{
    constexpr uint32_t kFlagAllFirst = 1255;
    constexpr uint32_t kFlagAllSecond = 1256;
    constexpr uint32_t kFlagAny = 1257;
    const auto hasAll = [entity](int32_t part) {
        const auto& places = Fields(entity).places;
        return std::all_of(std::begin(places), std::end(places), [part](const EntityAvatarJiggyFrameState::Place& place) {
            return place.parts[part].gameFlag && PlayerHasFlag(place.parts[part].gameFlag);
        });
    };
    if (!PlayerHasFlag(kFlagAny))
        PlayDialog(entity, "aid_dialog_banjoxdlc_carpark_wonfirstbaw", kFlagAny);
    else if (!hasAll(0))
        return;
    else if (!PlayerHasFlag(kFlagAllFirst))
        PlayDialog(entity, "aid_dialog_banjoxdlc_carpark_wonallbaw", kFlagAllFirst);
    else if (hasAll(1) && !PlayerHasFlag(kFlagAllSecond))
        PlayDialog(entity, "aid_dialog_banjoxdlc_carpark_wonallcolour", kFlagAllSecond);
}
