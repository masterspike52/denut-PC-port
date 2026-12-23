#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

#include "core/asset_id.h"
#include "core/frame_timer.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/achievements.h"
#include "game/avatar_callouts.h"
#include "game/avatars_showdown_town.h"
#include "game/avatars_showdown_town_util.h"
#include "game/cutscene.h"
#include "game/effect_manager.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/magnetic_action.h"
#include "game/model_instance.h"
#include "game/r1_audio.h"
#include "game/script_conditions.h"
#include "game/state_common.h"

using namespace showdown_town;

namespace
{
// Both cranes' states.
constexpr int32_t kStateRest = 0;
constexpr int32_t kStateEnd = 1;    // at the end of its animation, waiting for the button
constexpr int32_t kStateTurned = 2; // following the bolt head
constexpr int32_t kStateGoingBack = 3;
constexpr int32_t kStateLettingGo = 4;

constexpr uint32_t kButtonRelease = 0x4000;
constexpr int32_t kButtonMenuRelease = 512;
constexpr int32_t kSoundTurned = 4;
constexpr int32_t kSoundGoingBack = 7;
constexpr int32_t kCalloutTurned = 248;
constexpr int32_t kCalloutGoingBack = 247;
constexpr int32_t kTypeLOGsPalace = 337;
constexpr float kLeastTime = 2.0e-7f;
constexpr float kLeastTurn = 0.008f;
constexpr float kIdleTime = 0.5f; // without a turn for this long it goes back

constexpr uint32_t kAttachmentUpdatesInstance = 0x40000000;
constexpr uint32_t kAttachmentHeld = 0x08000000;

constexpr int32_t kActionMemoryClass = 41;
constexpr int32_t kPhantomMemoryClass = 49;
constexpr int32_t kPhantomSize = sizeof(HavokAabbPhantom); // 208 on the Xbox

Entity_AC0Crane& Crane(Entity* entity)
{
    return entity->crane;
}

Entity_AC0CraneSmall& CraneSmall(Entity* entity)
{
    return entity->craneSmall;
}

ModelInstance* Model(const Entity* entity)
{
    return reinterpret_cast<ModelInstance*>(entity->model);
}

// The model whose attachments the cranes look through, the avatar entity's of the world.
ModelInstance* WorldModel(const Entity* entity)
{
    return Model(static_cast<const Entity*>(entity->world->background));
}

// Whether the player presses the button that lets go; the avatar takes note of it being asked for.
bool ReleasePressed(GameWorld* world)
{
    Entity* const avatar = Common_util_821F4D38(world);
    const WorldPad* const pad = avatar->pad;
    if (!pad)
        return false;
    avatar->blockedButtons |= kButtonRelease;
    return (pad->state.samples[pad->state.latestIndex].pressed & kButtonRelease) != 0;
}

void ShowReleaseButton(GameWorld* world, int32_t& shown, Profile*& player)
{
    if (shown)
        return;
    player = Common_util_821F4D38(world)->player;
    IngameView_ShowButtonMenu(player, kButtonMenuRelease);
    Common_util_825525F0(player, "crane_release");
    shown = 1;
}

void StopSounds(Entity* entity)
{
    StopSound(entity, kSoundTurned);
    StopSound(entity, kSoundGoingBack);
}

void StopCutscene(Entity* entity, Cutscene*& cutscene)
{
    if (!cutscene)
        return;
    CutscenePlayer_Stop(entity->world->cutscenePlayer, cutscene);
    cutscene = nullptr;
}

// Puts the player's camera where its cutscene has it.
void PlaceCutsceneCamera(Entity* entity)
{
    if (CutscenePlayer* const player = entity->world->cutscenePlayer)
        WorldHook4_util_82265440(player->current, &player->camera);
}

// A step of going back: the speed grows towards a tenth a second as it goes on.
void StepBack(float deltaTime, float& time, float& speed, float& goingBack)
{
    const float falloff = std::exp(goingBack * -4.0f);
    goingBack += deltaTime;
    speed = (1.0f - falloff) * -0.099999994f;
    time = Clamp01(speed * deltaTime + time);
    if (time < kLeastTime)
        time = 0.0f;
}

// Starts, slides or stops the sounds of the state.
void UpdateSounds(Entity* entity, int32_t state, float speed, float& slider)
{
    AudioEmitterHandle* const turned = &entity->soundSlots[kSoundTurned].handle;
    if (state != kStateTurned)
    {
        StopSound(entity, kSoundTurned);
    }
    else if (!AudioEmitter_IsPlaying(turned))
    {
        Common_util_82223698(entity, kCalloutTurned, nullptr);
    }
    else
    {
        const float share = Frame_ShareOver(0.5f, g_frameTime);
        slider = std::clamp((Clamp01(speed * 3.5f) * 100.0f - slider) * share + slider, 0.0f, 100.0f);
        AudioEmitter_SetSliderValue(turned->emitter, "crane_speed", slider);
        VehicleEngine_util(turned->emitter, "crane_speed");
    }

    AudioEmitterHandle* const goingBack = &entity->soundSlots[kSoundGoingBack].handle;
    if (state != kStateGoingBack)
    {
        StopSound(entity, kSoundGoingBack);
    }
    else if (!AudioEmitter_IsPlaying(goingBack))
    {
        Common_util_82223698(entity, kCalloutGoingBack, nullptr);
    }
    else
    {
        slider = Clamp01(std::fabs(speed)) * 100.0f;
        AudioEmitter_SetSliderValue(goingBack->emitter, "crane_speed", slider);
        VehicleEngine_util(goingBack->emitter, "crane_speed");
    }
}

void SetAttachmentTime(const ModelInstanceAttachment* attachment, float time)
{
    const AnimSlot* const slot = FirstSlot(attachment->animSlots);
    if (!slot->eventAnimation)
        return;
    AnimClipNode_SetTime(slot->eventAnimation, time, false);
    ModelAttachments_util(&slot->eventAnimation->clip, AnimPlayhead_GetTime_thisadj(&slot->eventAnimation->clip));
}

float AttachmentTime(const ModelInstanceAttachment* attachment)
{
    const Animation* const animation = FirstSlot(attachment->animSlots)->animation;
    return animation ? AnimPlayhead_GetTime_thisadj(&animation->clip) : 0.0f;
}

Vec4 HeldPosition(const Entity_AC0Crane& own)
{
    return Vec4_Add(own.magnetPosition, own.cargoOffset);
}

// Whether the magnet looks for something: at rest, holding nothing, and nothing taken before.
bool MagnetIdle(const Entity_AC0Crane& own)
{
    return own.state == kStateRest && !PlayerHasFlag(own.holdingFlag) && !own.cargo;
}

void LowerGroups(Entity* entity, int32_t& raised)
{
    if (!raised)
        return;
    Common_util_82383B88(&entity->world->holds, kAllGroups, 1);
    raised = 0;
}
} // namespace

// 0x8241A8D8
void EntityAvatarShowDownTownCrane_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarShowDownTownCraneParams);
}

// 0x8224CEE0
const ObjectClass* EntityAvatarShowDownTownCrane_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarShowDownTownCrane_GetSize;
        table.init = EntityAvatarShowDownTownCrane_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarShowDownTownCrane_HandleMessage;
        table.step = EntityAvatarShowDownTownCrane_Slot5;
        table.stepAfterPhysics = EntityAvatarShowDownTownCrane_Slot6;
        return table;
    }();
    return &objectClass;
}

// 0x8241A8F0. Once its last cutscene has been seen what it held no longer counts as taken.
int32_t EntityAvatarShowDownTownCrane_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity* const entity = AsEntity(object);
    const auto* const params = static_cast<const EntityAvatarShowDownTownCraneParams*>(createParams);
    Entity_AC0Crane& own = Crane(entity);
    own.cargoAsset = params->cargoAsset;
    if (void* const asset = Asset_Get(&own.cargoAsset, 0))
    {
        own.cargoType = ObjType_FindByName(static_cast<const char*>(asset) + 2);
        Asset_Release(asset);
    }
    own.doneFlag = GameFlagByName(params->doneFlagName);
    own.holdingFlag = GameFlagByName(params->holdingFlagName);
    own.parentAsset = params->parentAsset;
    own.attachmentAsset = params->attachmentAsset;
    own.magnetPosition = Vec4{};
    own.cargoOffset = Vec4{};
    own.unkA4 = params->unk28C;
    own.isBoltHeadHeld = 0;
    own.magnetLocator = nullptr;
    own.showsReleaseButton = 0;
    own.magnetAction = nullptr;
    own.reachHalfWidth = params->reachHalfWidth;
    own.reachDepth = params->reachDepth;
    own.reachPhantom = nullptr;
    own.maxTurns = params->maxTurns;
    own.buttonProfile = nullptr;
    own.moveCutscene = params->moveCutscene;
    own.releaseCutscene = params->releaseCutscene;
    own.goingBackTime = 0.0f;
    own.replacementType = ObjType_FindByName(params->replacementTypeName);
    Common_util_8229B1C8(entity, 0, 1);
    Common_util_8229B5A8(entity, 0);
    if (PlayerHasFlag(own.doneFlag) && PlayerHasFlag(own.holdingFlag))
        Player_ClearProgressBit(g_session.players[0], 0, own.holdingFlag);
    EntityAvatarShowDownTownCrane_SetState(entity, kStateRest);
    return 1;
}

// 0x8241AAB8
void EntityAvatarShowDownTownCrane_Slot5(Entity* entity, GameWorld* world)
{
    Entity_AC0Crane& own = Crane(entity);
    EntityAvatarShowDownTownCrane_GetClass_callback_helper(entity);
    EntityAvatarShowDownTownCrane_GetClass_callback_helper_8241B598(entity);
    avatar_Slot5(entity, world);
    own.turnStep = 0.0f;
    if (!own.cargo)
        return;
    if (own.state == kStateTurned || own.state == kStateGoingBack)
        EntityAvatarShowDownTownCrane_util_8241BB70(entity, 1);
    if (!own.isPulling)
        MoveTo(own.cargo, HeldPosition(own));
}

// 0x8241AB80
void EntityAvatarShowDownTownCrane_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0Crane& own = Crane(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
        avatar_HandleMessage(object, message);
        own.magnetLocator = LocatorList_FindByName(&Model(entity)->effects, "MagnetLocator");
        if (PlayerHasFlag(own.holdingFlag))
            UsesStr_Magnetic_attract_to_action_helper_8241BC20(entity);
        UsesStr_Magnetic_attract_to_action_helper_8241C120(entity);
        return;
    case kObjMsgSceneAvatarRemoved:
    {
        const auto* const removed = static_cast<const WorldMessageAvatarInserted*>(message);
        if (removed->object == entity)
        {
            if (g_session.hasFirstPlayer)
            {
                if (own.cargo)
                    Player_SetFlag(g_session.players[0], 0, own.holdingFlag, true);
                else
                    Player_ClearProgressBit(g_session.players[0], 0, own.holdingFlag);
            }
            if (HavokPhantom_World(own.reachPhantom))
                Common_util_8238EB90(&removed->world->physics, own.reachPhantom, 1);
            hkReferencedObject_removeReference(own.reachPhantom);
            own.reachPhantom = nullptr;
            EntityAvatarShowDownTownCrane_util(own.magnetAction);
            HavokReferencedObject_RemoveReference(own.magnetAction);
            own.magnetAction = nullptr;
        }
        else if (removed->object == own.cargo)
        {
            if (own.magnetLocator)
                own.magnetPosition = own.magnetLocator->placedPosition;
            own.cargo = nullptr;
            Player_ClearProgressBit(g_session.players[0], 0, own.holdingFlag);
            own.cargoOffset = Vec4{};
        }
        else if (removed->object == own.replacement)
        {
            own.replacement = nullptr;
        }
        break;
    }
    case kObjMsgSceneBegin:
    {
        EntityAvatarShowDownTownCrane_util_8241BB70(entity, 1);
        Common_util_82542F10(entity, 1, 0, 0, 0.0f, -1.0f, 1);
        own.replacement = nullptr;
        const InlineArray& objects = entity->world->objects;
        for (const auto* entry = InlineArray_Begin<WorldObjectEntry>(objects);
             entry < InlineArray_End<WorldObjectEntry>(objects); ++entry)
        {
            if (entry->type == own.replacementType)
            {
                own.replacement = reinterpret_cast<Entity*>(entry->object);
                break;
            }
        }
        if (own.cargo)
            MoveTo(own.cargo, HeldPosition(own));

        void* memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokActionMagnetic), kActionMemoryClass);
        own.magnetAction = new (memory) HavokActionMagnetic(own.magnetPosition, kUnitY, 1.5f, 40.0f, 3.0f, 10.0f);
        own.magnetAction->memSizeAndFlags = sizeof(HavokActionMagnetic);

        const Vec4 high = Vec4_Add(own.magnetPosition, Vec4{own.reachHalfWidth, 0.0f, own.reachHalfWidth, 0.0f});
        const Vec4 low = Vec4_Add(own.magnetPosition, Vec4{-own.reachHalfWidth, -own.reachDepth, -own.reachHalfWidth, 0.0f});
        const Vec4 aabb[2] = {low, high};
        memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kPhantomSize, kPhantomMemoryClass);
        own.reachPhantom = new (memory) HavokAabbPhantom(aabb, 1);
        own.reachPhantom->memSizeAndFlags = kPhantomSize;
        break;
    }
    case kObjMsgSceneCutsceneFree:
    {
        const void* const cutscene = static_cast<const WorldMessageObject*>(message)->object;
        if (cutscene == own.playingReleaseCutscene)
        {
            own.playingReleaseCutscene = nullptr;
            if (own.doneFlag && g_session.hasFirstPlayer)
                Player_SetFlag(g_session.players[0], 0, own.doneFlag, true);
            if (own.hidesReplacement && own.replacement)
            {
                Unhide(own.replacement);
                own.hidesReplacement = 0;
            }
            LowerGroups(entity, own.holdsGroupsRaised);
        }
        if (cutscene == own.playingMoveCutscene)
            own.playingMoveCutscene = nullptr;
        break;
    }
    case kObjMsgBanjoBoltHeadLockOn:
        static_cast<WorldMessageBoltHeadLockOn*>(message)->canBeTurned =
            UsesStr_Magnetic_attract_to_action_helper_8241C070(entity);
        break;
    case kObjMsgBanjoBoltHeadRelease:
        own.isBoltHeadHeld = 0;
        own.turnStep = 0.0f;
        own.turnedAmount = 0.0f;
        LowerGroups(entity, own.holdsGroupsRaised);
        StopCutscene(entity, own.playingMoveCutscene);
        break;
    case kObjMsgBanjoBoltHeadProgress:
    {
        const float turn = static_cast<const WorldMessageBoltHeadProgress*>(message)->turns - own.turnedAmount;
        own.turnStep = 0.0f;
        own.turnedAmount += turn;
        if (turn > kLeastTurn)
            own.turnStep = turn;
        break;
    }
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8241B0F0. At rest its phantom looks for something to pull; what it pulls stays put once within 4 metres.
void EntityAvatarShowDownTownCrane_Slot6(Entity* entity, GameWorld* world)
{
    Entity_AC0Crane& own = Crane(entity);
    if (MagnetIdle(own))
    {
        if (!HavokPhantom_World(own.reachPhantom))
            Common_util_8238EB08(&world->physics, own.reachPhantom, 0);
    }
    else if (HavokPhantom_World(own.reachPhantom))
    {
        Common_util_8238EB90(&world->physics, own.reachPhantom, 0);
    }

    if (MagnetIdle(own))
    {
        const int32_t count = HavokPhantom_OverlapCount(own.reachPhantom);
        for (int32_t i = 0; i < count; ++i)
        {
            auto* const found = static_cast<Entity*>(HavokPhantom_OverlapUserData(own.reachPhantom, i));
            if (!found || found->tag != own.cargoType)
                continue;
            EntityAvatarShowDownTownCrane_util_8241BA48(entity, found);
            EntityAvatarShowDownTownCrane_GetClass_callback_helper_8241BFC0(entity, 1);
            own.magnetAction->point = HeldPosition(own);
            break;
        }
    }

    if (!own.isPulling || Vec4_Distance3(own.cargo->position, HeldPosition(own)) > 4.0f)
        return;
    EntityAvatarShowDownTownCrane_util(own.magnetAction);
    own.isPulling = 0;
    if (!own.cargo->keyframedCount)
        HoldBody(own.cargo);
    MoveTo(own.cargo, HeldPosition(own));
}

// 0x8241B360
void Group8241B360(Entity* entity, float time)
{
    if (HasSlotAnim(entity))
        Common_util_822084C8(entity, 0, time);
    const ModelInstanceAttachment* const attachment = Crane(entity).attachment;
    if (attachment && attachment->animSlots)
        SetAttachmentTime(attachment, time);
}

// 0x8241B440
void EntityAvatarShowDownTownCrane_GetClass_callback_helper(Entity* entity)
{
    Entity_AC0Crane& own = Crane(entity);
    const float time = Actor_GetPrimaryAnimTime(entity);
    switch (own.state)
    {
    case kStateRest:
        if (own.turnStep > 0.0f)
            EntityAvatarShowDownTownCrane_SetState(entity, kStateTurned);
        break;
    case kStateTurned:
        if (time == 1.0f)
        {
            if (own.cargo && !own.isPulling)
            {
                EntityAvatarShowDownTownCrane_SetState(entity, kStateEnd);
                break;
            }
            Common_util_82542FC8(entity, 0);
            Common_util_82542FC8(entity, 1);
            StopCutscene(entity, own.playingMoveCutscene);
            EntityAvatarShowDownTownCrane_SetState(entity, kStateGoingBack);
        }
        else if (own.turnStep <= 0.0f)
        {
            own.unturnedTime += entity->frameTime;
            if (own.unturnedTime >= kIdleTime)
                EntityAvatarShowDownTownCrane_SetState(entity, kStateGoingBack);
        }
        break;
    case kStateLettingGo:
        if (!own.doneFlag || PlayerHasFlag(own.doneFlag))
            EntityAvatarShowDownTownCrane_SetState(entity, kStateGoingBack);
        break;
    default:
        break;
    }
}

// 0x8241B598
void EntityAvatarShowDownTownCrane_GetClass_callback_helper_8241B598(Entity* entity)
{
    Entity_AC0Crane& own = Crane(entity);
    const float time = Actor_GetPrimaryAnimTime(entity);
    const float deltaTime = entity->frameTime;
    switch (own.state)
    {
    case kStateEnd:
        StopSounds(entity);
        if (own.showsReleaseButton && ReleasePressed(entity->world))
            EntityAvatarShowDownTownCrane_SetState(entity, kStateLettingGo);
        return;
    case kStateTurned:
    {
        if (own.turnStep <= 0.0f)
            return;
        own.unturnedTime = 0.0f;
        const float step = own.turnStep / static_cast<float>(own.maxTurns);
        own.animationSpeed = step / deltaTime;
        own.animationShare = Clamp01(own.animationShare + step);
        break;
    }
    case kStateGoingBack:
        if (own.turnStep > 0.0f)
        {
            EntityAvatarShowDownTownCrane_SetState(entity, kStateTurned);
            return;
        }
        StepBack(deltaTime, own.animationShare, own.animationSpeed, own.goingBackTime);
        if (time == 0.0f)
        {
            StopSounds(entity);
            if (!own.isBoltHeadHeld)
                EntityAvatarShowDownTownCrane_SetState(entity, kStateRest);
        }
        break;
    default:
        return;
    }
    UsesStr_crane_speed(entity);
}

// 0x8241B808
void UsesStr_crane_speed(Entity* entity)
{
    Entity_AC0Crane& own = Crane(entity);
    if (own.animationShare <= kLeastTime)
        own.animationShare = 0.0f;
    if (HasSlotAnim(entity))
        Group8241B360(entity, own.animationShare);
    if (own.playingMoveCutscene)
        Cutscene_SeekNormalized(own.playingMoveCutscene, own.animationShare, true);
    UpdateSounds(entity, own.state, own.animationSpeed, own.soundSpeed);
}

// 0x8241BA48
void EntityAvatarShowDownTownCrane_util_8241BA48(Entity* entity, Entity* held)
{
    Entity_AC0Crane& own = Crane(entity);
    if (own.magnetLocator)
        own.magnetPosition = own.magnetLocator->placedPosition;
    own.cargo = held;
    if (!held)
    {
        Player_ClearProgressBit(g_session.players[0], 0, own.holdingFlag);
        own.cargoOffset = Vec4{};
        return;
    }
    Player_SetFlag(g_session.players[0], 0, own.holdingFlag, true);
    own.cargoOffset = Vec4{0.0f, -(held->modelScale * held->sphereRadius * held->scaleZ), 0.0f, 0.0f};
    TreeNode_RemovePromoteChildren(&held->node);
    AppendChild(&entity->node, &held->node);
}

// 0x8241BB70. Takes the magnet's position from its locator, placed anew when asked.
int32_t EntityAvatarShowDownTownCrane_util_8241BB70(Entity* entity, int32_t place)
{
    Entity_AC0Crane& own = Crane(entity);
    if (!own.magnetLocator)
        return 0;
    if (place)
    {
        own.magnetLocator->transform = entity->transform;
        own.magnetLocator->transformChanged = 1;
        Common_util_82220E40(own.magnetLocator->instance, entity->world, true);
    }
    own.magnetPosition = own.magnetLocator->placedPosition;
    return 1;
}

// 0x8241BC20
void UsesStr_Magnetic_attract_to_action_helper_8241BC20(Entity* entity)
{
    Entity_AC0Crane& own = Crane(entity);
    const float angles[3] = {};
    Object* const made = Common_util_82384028(entity->world, &own.cargoAsset, &own.magnetPosition, angles, 1.0f, 0, 0, 0);
    EntityAvatarShowDownTownCrane_util_8241BA48(entity, AsEntity(made));
    WorldMessageObject message;
    WorldMessage_Init(&message, kObjMsgBanjoShowdownTownCraneGlobeIsOnMagnet);
    Common_util_82395100(entity->world, &message, kTypeLOGsPalace);
    HoldBody(own.cargo);
    MoveTo(own.cargo, HeldPosition(own));
}

// 0x8241BCF8
void EntityAvatarShowDownTownCrane_SetState(Entity* entity, int32_t state)
{
    Entity_AC0Crane& own = Crane(entity);
    if (own.state == state)
        return;
    if (own.state == kStateEnd && own.showsReleaseButton)
    {
        IngameView_HideButtonMenu(own.buttonProfile, kButtonMenuRelease, 0);
        own.showsReleaseButton = 0;
    }
    own.animationSpeed = 0.0f;
    own.goingBackTime = 0.0f;
    own.unturnedTime = 0.0f;
    GameWorld* const world = entity->world;
    switch (state)
    {
    case kStateRest:
        own.animationShare = 0.0f;
        StopCutscene(entity, own.playingMoveCutscene);
        Group8241B360(entity, 0.0f);
        if (own.cargo)
        {
            if (!own.cargo->keyframedCount)
                HoldBody(own.cargo);
            MoveTo(own.cargo, HeldPosition(own));
        }
        break;
    case kStateEnd:
        own.animationShare = 1.0f;
        Group8241B360(entity, 1.0f);
        EntityAvatarShowDownTownCrane_util_8241BB70(entity, 1);
        if (!own.holdsGroupsRaised)
        {
            Common_util_82383B88(&world->holds, kAllGroups, 0);
            own.holdsGroupsRaised = 1;
        }
        ShowReleaseButton(world, own.showsReleaseButton, own.buttonProfile);
        break;
    case kStateLettingGo:
        if (own.playingReleaseCutscene)
            CutscenePlayer_Stop(world->cutscenePlayer, own.playingReleaseCutscene);
        if (own.playingMoveCutscene)
            CutscenePlayer_Stop(world->cutscenePlayer, own.playingMoveCutscene);
        own.isBoltHeadHeld = 0;
        if (own.cargo && own.cargo->keyframedCount)
            FreeBody(own.cargo);
        if (own.releaseCutscene)
        {
            own.playingReleaseCutscene = CutscenePlayer_Play(world->cutscenePlayer, &own.releaseCutscene, 1, 0, 1);
            if (own.cargo)
            {
                Common_util_82384340(own.cargo, 0);
                own.cargo = nullptr;
            }
            if (own.replacement)
            {
                Hide(own.replacement);
                own.hidesReplacement = 1;
            }
        }
        else if (own.cargo && own.replacement)
        {
            MoveTo(own.cargo, Vec4_AddScaled(own.replacement->position, kUnitY, 5.0f));
        }
        break;
    default:
        break;
    }
    own.state = state;
}

// 0x8241BFC0
void EntityAvatarShowDownTownCrane_GetClass_callback_helper_8241BFC0(Entity* entity, int32_t pull)
{
    Entity_AC0Crane& own = Crane(entity);
    if (!pull)
    {
        EntityAvatarShowDownTownCrane_util(own.magnetAction);
        own.isPulling = 0;
        return;
    }
    hkpArrayAction_AddEntity(own.magnetAction, own.cargo->rigidBody);
    if (!HavokAction_World(own.magnetAction))
        AddAction(&entity->world->physics, own.magnetAction);
    own.isPulling = 1;
}

// 0x8241C070
int32_t UsesStr_Magnetic_attract_to_action_helper_8241C070(Entity* entity)
{
    Entity_AC0Crane& own = Crane(entity);
    if (own.playingMoveCutscene)
        return 0;
    own.isBoltHeadHeld = 1;
    own.turnStep = 0.0f;
    own.turnedAmount = 0.0f;
    if (!own.moveCutscene)
        return 1;
    own.playingMoveCutscene = CutscenePlayer_Play(entity->world->cutscenePlayer, &own.moveCutscene, 1, 0, 0);
    if (own.playingMoveCutscene)
    {
        EntityAvatarShowDownTownCraneSmall_util(own.playingMoveCutscene, 1);
        PlaceCutsceneCamera(entity);
    }
    return 1;
}

// 0x8241C120
int32_t UsesStr_Magnetic_attract_to_action_helper_8241C120(Entity* entity)
{
    Entity_AC0Crane& own = Crane(entity);
    if (!own.parentAsset || !own.attachmentAsset)
        return 0;
    const ModelInstance* const model = WorldModel(entity);
    for (int32_t i = 0; i < model->attachmentCount; ++i)
    {
        const ModelInstanceAttachment& outer = model->attachments[i];
        if (!Movie_SameAsset(&outer.instance->assetId, &own.parentAsset))
            continue;
        if (!(outer.flags & kAttachmentUpdatesInstance))
            return 0;
        for (int32_t j = 0; j < outer.instance->attachmentCount; ++j)
        {
            ModelInstanceAttachment& inner = outer.instance->attachments[j];
            if (!Movie_SameAsset(&inner.instance->assetId, &own.attachmentAsset))
                continue;
            if (!inner.animSlots)
                return 0;
            own.attachment = &inner;
            HoldAnim(FirstSlot(inner.animSlots));
            return 1;
        }
    }
    return 0;
}

// 0x82424EC8
void EntityAvatarShowDownTownCraneSmall_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarShowDownTownCraneSmallParams);
}

// 0x821E27E8
const ObjectClass* EntityAvatarShowDownTownCraneSmall_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarShowDownTownCraneSmall_GetSize;
        table.init = EntityAvatarShowDownTownCraneSmall_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarShowDownTownCraneSmall_HandleMessage;
        table.step = EntityAvatarShowDownTownCraneSmall_Slot5;
        table.stepAfterPhysics = EntityAvatarShowDownTownCraneSmall_Slot6;
        return table;
    }();
    return &objectClass;
}

// 0x82424EE0
int32_t EntityAvatarShowDownTownCraneSmall_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity* const entity = AsEntity(object);
    const auto* const params = static_cast<const EntityAvatarShowDownTownCraneSmallParams*>(createParams);
    Entity_AC0CraneSmall& own = CraneSmall(entity);
    if (!params->attachmentAsset || !params->attachmentName[0])
        return 0;
    own.attachmentAsset = params->attachmentAsset;
    std::memcpy(own.attachmentName, params->attachmentName, sizeof(own.attachmentName));
    own.attachment = nullptr;
    own.crateType = ObjType_FindByName(params->crateTypeName);
    own.maxTurns = params->maxTurns;
    own.moveCutscene = params->moveCutscene;
    own.releaseCutscene = params->releaseCutscene;
    EntityAvatarShowDownTownCraneSmall_SetState(entity, kStateRest);
    return 1;
}

// 0x82424FB0
void EntityAvatarShowDownTownCraneSmall_Slot5(Entity* entity, GameWorld* world)
{
    Entity_AC0CraneSmall& own = CraneSmall(entity);
    EntityAvatarShowDownTownCraneSmall_GetClass_callback_helper(entity);
    EntityAvatarShowDownTownCraneSmall_GetClass_callback_helper_824255F0(entity);
    avatar_Slot5(entity, world);
    own.turnStep = 0.0f;
    if (!own.crate)
        return;
    if (own.state == kStateEnd || own.state == kStateTurned || own.state == kStateGoingBack ||
        (own.state == kStateRest && own.isBoltHeadHeld))
    {
        if (own.crateLocator)
            EntityAvatarShowDownTownCraneSmall_shared(entity);
        MoveTo(own.crate, own.cratePosition, own.crateAngles);
        Common_util_82217AC8(own.crate);
    }
}

// 0x82425078
void EntityAvatarShowDownTownCraneSmall_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0CraneSmall& own = CraneSmall(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgGeneralActivate:
        EntityAvatarShowDownTownCraneSmall_util_82425BA8(entity);
        break;
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == own.crate)
            own.crate = nullptr;
        break;
    case kObjMsgSceneBegin:
        Common_util_82542F10(entity, 1, 0, 0, 0.0f, 0.0f, 1);
        EntityAvatarShowDownTownCraneSmall_FindCrateLocator(entity);
        if (!own.attachment)
        {
            Common_util_82384340(entity, 0);
        }
        else
        {
            if (own.crateLocator)
                EntityAvatarShowDownTownCraneSmall_shared(entity);
            own.crate = Common_util_8239D8C8(entity->world, entity, &own.cratePosition, own.crateType, 2.0f);
            if (own.crate)
            {
                TreeNode_RemovePromoteChildren(&own.crate->node);
                AppendChild(&entity->node, &own.crate->node);
            }
        }
        if (!own.crate)
            Common_util_82542FC8(entity, 0);
        break;
    case kObjMsgSceneCutsceneFree:
    {
        const void* const cutscene = static_cast<const WorldMessageObject*>(message)->object;
        if (cutscene == own.playingReleaseCutscene)
        {
            own.attachment->flags &= ~kAttachmentHeld;
            if (own.blocksAvatar)
            {
                if (Entity* const avatar = Common_util_821F4D38(entity->world))
                {
                    --avatar->body->noInputCount;
                    own.blocksAvatar = 0;
                }
            }
            Common_util_82542FC8(entity, 0);
            Common_util_82542FC8(entity, 1);
            Common_util_82542FC8(entity, 0);
            if (own.crate)
            {
                if (own.hidesCrate)
                    Unhide(own.crate);
                EntityAvatarShowDownTownCraneSmall_util_82425FF0(entity, 1);
                own.crate = nullptr;
            }
            own.playingReleaseCutscene = nullptr;
        }
        if (cutscene == own.playingMoveCutscene)
            own.playingMoveCutscene = nullptr;
        break;
    }
    case kObjMsgBanjoBoltHeadLockOn:
        static_cast<WorldMessageBoltHeadLockOn*>(message)->canBeTurned =
            EntityAvatarShowDownTownCraneSmall_GetClass_callback_helper_82425A70(entity);
        break;
    case kObjMsgBanjoBoltHeadRelease:
        own.isBoltHeadHeld = 0;
        own.turnStep = 0.0f;
        own.turnedAmount = 0.0f;
        if (own.state != kStateLettingGo)
            EntityAvatarShowDownTownCraneSmall_util_82425FF0(entity, 1);
        StopCutscene(entity, own.playingMoveCutscene);
        break;
    case kObjMsgBanjoBoltHeadProgress:
    {
        const float turn = static_cast<const WorldMessageBoltHeadProgress*>(message)->turns - own.turnedAmount;
        own.turnStep = 0.0f;
        own.turnedAmount += turn;
        if (turn > kLeastTurn)
            own.turnStep = turn;
        break;
    }
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82425368
void EntityAvatarShowDownTownCraneSmall_Slot6(Entity* entity, GameWorld*)
{
    const Entity_AC0CraneSmall& own = CraneSmall(entity);
    if (own.state == kStateLettingGo && own.crate)
        hkpEntity_Activate(own.crate->rigidBody);
}

// 0x82425390
void EntityAvatarShowDownTownCraneSmall_SetAnimTime(Entity* entity, float time)
{
    const ModelInstanceAttachment* const attachment = CraneSmall(entity).attachment;
    if (attachment && attachment->animSlots)
        SetAttachmentTime(attachment, time);
}

// 0x82425400
int32_t EntityAvatarShowDownTownCraneSmall_shared(Entity* entity)
{
    Entity_AC0CraneSmall& own = CraneSmall(entity);
    own.crateLocator->transform = *own.attachment->firstFrame;
    own.crateLocator->transformChanged = 1;
    Common_util_82220E40(own.crateLocator->instance, entity->world, true);
    own.cratePosition = own.crateLocator->placedPosition;
    EntityAvatarShowDownTownCraneSmall_util_82317590(own.crateAngles, own.crateLocator);
    return 1;
}

// 0x82317590
float* EntityAvatarShowDownTownCraneSmall_util_82317590(float* out, const Effect* locator)
{
    Euler_FromMatrixNormalized(
        out, Matrix44{{locator->placedXAxis, locator->placedYAxis, locator->placedAxis, Vec4{0.0f, 0.0f, 0.0f, 1.0f}}});
    return out;
}

// 0x824254B8
void EntityAvatarShowDownTownCraneSmall_GetClass_callback_helper(Entity* entity)
{
    Entity_AC0CraneSmall& own = CraneSmall(entity);
    const float time = AttachmentTime(own.attachment);
    switch (own.state)
    {
    case kStateRest:
    case kStateGoingBack:
        if (own.turnStep > 0.0f)
            EntityAvatarShowDownTownCraneSmall_SetState(entity, kStateTurned);
        break;
    case kStateTurned:
        if (time == 1.0f)
        {
            if (own.crate)
            {
                EntityAvatarShowDownTownCraneSmall_SetState(entity, kStateEnd);
                break;
            }
            StopCutscene(entity, own.playingMoveCutscene);
            EntityAvatarShowDownTownCraneSmall_SetState(entity, kStateGoingBack);
        }
        else if (own.turnStep <= 0.0f)
        {
            own.unturnedTime += entity->frameTime;
            if (own.unturnedTime >= kIdleTime)
                EntityAvatarShowDownTownCraneSmall_SetState(entity, kStateGoingBack);
        }
        break;
    case kStateLettingGo:
        if (!own.playingReleaseCutscene)
            EntityAvatarShowDownTownCraneSmall_SetState(entity, kStateGoingBack);
        break;
    default:
        break;
    }
}

// 0x824255F0
void EntityAvatarShowDownTownCraneSmall_GetClass_callback_helper_824255F0(Entity* entity)
{
    Entity_AC0CraneSmall& own = CraneSmall(entity);
    switch (own.state)
    {
    case kStateEnd:
        StopSounds(entity);
        if (own.showsReleaseButton && ReleasePressed(entity->world))
            EntityAvatarShowDownTownCraneSmall_SetState(entity, kStateLettingGo);
        return;
    case kStateTurned:
    {
        if (own.turnStep <= 0.0f)
            return;
        own.unturnedTime = 0.0f;
        const float step = own.turnStep / static_cast<float>(own.maxTurns);
        own.animationSpeed = step / entity->frameTime;
        own.animationShare = Clamp01(own.animationShare + step);
        break;
    }
    case kStateGoingBack:
        StepBack(entity->frameTime, own.animationShare, own.animationSpeed, own.goingBackTime);
        if (AttachmentTime(own.attachment) == 0.0f)
        {
            StopSounds(entity);
            if (!own.isBoltHeadHeld)
                EntityAvatarShowDownTownCraneSmall_SetState(entity, kStateRest);
        }
        break;
    default:
        return;
    }
    EntityAvatarShowDownTownCraneSmall_UpdateAnimAndSound(entity);
}

// 0x82425868
void EntityAvatarShowDownTownCraneSmall_UpdateAnimAndSound(Entity* entity)
{
    Entity_AC0CraneSmall& own = CraneSmall(entity);
    if (own.animationShare <= kLeastTime)
        own.animationShare = 0.0f;
    if (own.attachment->animSlots)
        EntityAvatarShowDownTownCraneSmall_SetAnimTime(entity, own.animationShare);
    if (own.playingMoveCutscene)
        Cutscene_SeekNormalized(own.playingMoveCutscene, own.animationShare, true);
    UpdateSounds(entity, own.state, own.animationSpeed, own.soundSpeed);
}

// 0x82425A70. Whether the bolt head can turn it: not while its cutscene is up.
int32_t EntityAvatarShowDownTownCraneSmall_GetClass_callback_helper_82425A70(Entity* entity)
{
    Entity_AC0CraneSmall& own = CraneSmall(entity);
    if (own.playingMoveCutscene)
        return 0;
    own.isBoltHeadHeld = 1;
    own.turnStep = 0.0f;
    own.turnedAmount = 0.0f;
    if (!own.moveCutscene)
        return 1;
    EntityAvatarShowDownTownCraneSmall_util_82425FF0(entity, 0);
    if (!own.playingMoveCutscene)
        own.playingMoveCutscene = CutscenePlayer_Play(entity->world->cutscenePlayer, &own.moveCutscene, 1, 0, 0);
    if (own.crate)
    {
        if (own.crateLocator)
            EntityAvatarShowDownTownCraneSmall_shared(entity);
        MoveTo(own.crate, own.cratePosition, own.crateAngles);
        Common_util_82217AC8(own.crate);
    }
    if (own.playingMoveCutscene)
    {
        EntityAvatarShowDownTownCraneSmall_util(own.playingMoveCutscene, 1);
        own.playingMoveCutscene->flags &= ~0x10u;
        Cutscene_SeekNormalized(own.playingMoveCutscene, own.animationShare, true);
        PlaceCutsceneCamera(entity);
    }
    return 1;
}

// 0x82425BA8. The crate goes back in the tree beside the crane.
void EntityAvatarShowDownTownCraneSmall_util_82425BA8(Entity* entity)
{
    Entity_AC0CraneSmall& own = CraneSmall(entity);
    if (!own.crate)
        return;
    EntityNode* const node = &own.crate->node;
    TreeNode_RemovePromoteChildren(node);
    EntityNode* last = &entity->node;
    while (last->nextSibling)
        last = last->nextSibling;
    last->nextSibling = node;
    node->parent = last->parent;
    MoveTo(own.crate, own.cratePosition);
    if (own.crate->keyframedCount)
        FreeBody(own.crate);
    if (own.hidesCrate)
    {
        Unhide(own.crate);
        own.hidesCrate = 0;
    }
    EntityAvatarShowDownTownCraneSmall_util_82425FF0(entity, 1);
}

// 0x82425C88
int32_t EntityAvatarShowDownTownCraneSmall_FindCrateLocator(Entity* entity)
{
    Entity_AC0CraneSmall& own = CraneSmall(entity);
    const ModelInstance* const model = WorldModel(entity);
    for (int32_t i = 0; i < model->attachmentCount; ++i)
    {
        ModelInstanceAttachment& attachment = model->attachments[i];
        if (!Movie_SameAsset(&attachment.instance->assetId, &own.attachmentAsset) || std::strcmp(attachment.name, own.attachmentName) != 0)
            continue;
        if (!attachment.animSlots)
            return 0;
        own.attachment = &attachment;
        HoldAnim(FirstSlot(attachment.animSlots));
        break;
    }
    if (!own.attachment)
        return 0;
    own.crateLocator = LocatorList_FindByName(&own.attachment->instance->effects, "CrateLocator");
    return own.crateLocator != nullptr;
}

// 0x82425DC8
void EntityAvatarShowDownTownCraneSmall_SetState(Entity* entity, int32_t state)
{
    Entity_AC0CraneSmall& own = CraneSmall(entity);
    if (own.state == state)
        return;
    if (own.state == kStateEnd && own.showsReleaseButton)
    {
        IngameView_HideButtonMenu(own.buttonProfile, kButtonMenuRelease, 0);
        own.showsReleaseButton = 0;
    }
    own.animationSpeed = 0.0f;
    own.goingBackTime = 0.0f;
    own.unturnedTime = 0.0f;
    switch (state)
    {
    case kStateRest:
        own.animationShare = 0.0f;
        StopCutscene(entity, own.playingMoveCutscene);
        EntityAvatarShowDownTownCraneSmall_SetAnimTime(entity, 0.0f);
        if (own.crate)
        {
            if (!own.crate->keyframedCount)
                HoldBody(own.crate);
            MoveTo(own.crate, own.cratePosition);
        }
        break;
    case kStateEnd:
        own.animationShare = 1.0f;
        EntityAvatarShowDownTownCraneSmall_SetAnimTime(entity, 1.0f);
        if (Entity* const avatar = Common_util_821F4D38(entity->world))
        {
            ++avatar->body->noInputCount;
            own.blocksAvatar = 1;
        }
        ShowReleaseButton(entity->world, own.showsReleaseButton, own.buttonProfile);
        break;
    case kStateLettingGo:
        StopCutscene(entity, own.playingReleaseCutscene);
        StopCutscene(entity, own.playingMoveCutscene);
        if (!own.releaseCutscene)
        {
            EntityAvatarShowDownTownCraneSmall_util_82425BA8(entity);
            break;
        }
        own.playingReleaseCutscene = CutscenePlayer_Play(entity->world->cutscenePlayer, &own.releaseCutscene, 1, 0, 1);
        if (own.playingReleaseCutscene)
        {
            own.attachment->flags |= kAttachmentHeld;
            if (own.crate)
            {
                Hide(own.crate);
                own.hidesCrate = 1;
            }
        }
        break;
    default:
        break;
    }
    own.state = state;
}

// 0x82425FF0
void EntityAvatarShowDownTownCraneSmall_util_82425FF0(Entity* entity, int32_t status)
{
    Entity* const crate = CraneSmall(entity).crate;
    if (!crate)
        return;
    WorldMessageIndicatorStatus message;
    WorldMessage_Init(&message, kObjMsgBanjoAvatarSetIndicatorStatus);
    message.status = status;
    Entity_Class(crate)->handleMessage(reinterpret_cast<Object*>(crate), &message);
}
