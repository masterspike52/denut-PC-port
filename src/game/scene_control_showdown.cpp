#include "game/scene_control_showdown.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/achievements.h"
#include "game/actuator.h"
#include "game/anim_events.h"
#include "game/anim_layers.h"
#include "game/anim_player.h"
#include "game/animation.h"
#include "game/app.h"
#include "game/asset_handlers.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/game_state.h"
#include "game/garage_block_sets.h"
#include "game/info_point_display.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/scene_control_common.h"
#include "game/select_effect.h"
#include "game/session.h"
#include "game/start_menu.h"
#include "game/ui.h"
#include "libraries/havok.h"

using namespace scene_control;

namespace
{
constexpr float kNoAngles[3] = {0.0f, 0.0f, 0.0f}; // flt_82105ED0

// Message types, named by the type table's own strings (0x821051F8).
constexpr int32_t kObjMsgBanjoJiggyBankAreJiggiesBeingSuckedUp = 269; // objMsgId_Banjo_JiggyBank_AreJiggiesBeingSuckedUp
constexpr int32_t kObjMsgBanjoShowdownTownFreeJinjo = 281;      // objMsgId_Banjo_ShowdownTown_FreeJinjo
constexpr int32_t kObjMsgBanjoShowdownTownGetJinjoStatus = 282; // objMsgId_Banjo_ShowdownTown_GetJinjoStatus
constexpr int32_t kObjMsgBanjoShowdownTownGetMinjoStatus = 283; // objMsgId_Banjo_ShowdownTown_GetMinjoStatus
constexpr int32_t kObjMsgBanjoShowdownTownLockupMinjo = 288;    // objMsgId_Banjo_ShowdownTown_LockupMinjo
constexpr int32_t kObjMsgBanjoShowdownTownSetJinjoStatus = 292; // objMsgId_Banjo_ShowdownTown_SetJinjoStatus
constexpr int32_t kObjMsgBanjoShowdownTownSetMinjoStatus = 293; // objMsgId_Banjo_ShowdownTown_SetMinjoStatus

// objMsgId_Banjo_JiggyBank_AreJiggiesBeingSuckedUp.
struct SuckedUpMessage : WorldMessage
{
    int32_t isSuckedUp; // 0x04, the answer
};
// objMsgId_Banjo_ShowdownTown_SetJinjoStatus, 12 bytes on the Xbox.
struct SetJinjoMessage : WorldMessage
{
    int32_t isQuiet; // 0x04
    int32_t status;  // 0x08, 2 for a freed jinjo, else 1
};
// objMsgId_Banjo_ShowdownTown_GetJinjoStatus, 12 bytes on the Xbox.
struct GetJinjoMessage : WorldMessage
{
    int32_t status;     // 0x04, the answer, 2 for a freed jinjo
    int32_t isAnswered; // 0x08, set once answered
};
// objMsgId_Banjo_ShowdownTown_SetMinjoStatus, 20 bytes on the Xbox.
struct SetMinjoMessage : WorldMessage
{
    int32_t isQuiet;    // 0x04
    int32_t status;     // 0x08
    int32_t lockupType; // 0x0C, the lockup it's in
    GameWorld* world; // 0x10, the world
};
// objMsgId_Banjo_ShowdownTown_GetMinjoStatus, 16 bytes on the Xbox.
struct GetMinjoMessage : WorldMessage
{
    int32_t status;     // 0x04, the answer, 1 for a minjo locked up
    int32_t lockupType; // 0x08, the lockup it's in
    int32_t isAnswered; // 0x0C, set once answered
};
} // namespace

// Type 254, houseInterior.

namespace
{
constexpr uint16_t kHouseSoundNode = 37;
constexpr size_t kModelNodeStride = 0x44;
constexpr int kModelNodeSlot = 9; // ModelChunks 0x24

// What the anim events are fired with, 32 bytes on the Xbox.
struct HouseSoundContext
{
    Entity* entity;
    Vec4 position; // 0x10
};

// An anim event that plays a sound: types 26 to 28, 30 and 31.
struct HouseSoundEvent : AnimMixEvent
{
    int32_t soundSlot; // 0x10, the sound slot
    uint32_t cue;      // 0x14, the cue
};

// The attachment's model node the sounds come from, or null.
const EntityAudioPoint10* HouseSoundNode(const ModelInstanceAttachment* attachment)
{
    const ModelInstance* const model = attachment->instance;
    if (!model || !model->asset)
        return nullptr;
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
    const auto* const list = static_cast<const uint8_t*>(chunks->chunks[kModelNodeSlot]);
    if (!list)
        return nullptr;
    int32_t count;
    std::memcpy(&count, list, sizeof(count));
    const uint8_t* const end = list + 4 + count * kModelNodeStride;
    for (const uint8_t* node = list + 4; node < end; node += kModelNodeStride)
    {
        uint16_t id;
        std::memcpy(&id, node, sizeof(id));
        if (id == kHouseSoundNode)
            return reinterpret_cast<const EntityAudioPoint10*>(node);
    }
    return nullptr;
}
} // namespace

// 0x82446908. The Xbox gives its own 348 bytes.
void EntitySceneControlBanjoXHouseInterior_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXHouseInterior);
    sizes->paramsSize = sizeof(EntitySceneControlBanjoXHouseInteriorParams);
}

// 0x824469A8
int32_t EntitySceneControlBanjoXHouseInterior_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlBanjoXHouseInterior*>(object);
    const auto* const own = static_cast<const EntitySceneControlBanjoXHouseInteriorParams*>(params);
    for (int i = 0; i < 7; ++i)
    {
        self->pageCutscenes[i] = own->pageCutscenes[i];
        self->leaveAnims[i] = own->pages[i].leaveAnim;
        self->pickAnims[i] = own->pages[i].pickAnim;
    }
    for (int i = 0; i < 7; ++i)
        self->animEvents[i] = own->pages[i].animEvents ? Asset_Get(&own->pages[i].animEvents, 0) : nullptr;

    AvatarParams house;
    Common_util_822B9B40(&house);
    house.worldAddress = own->worldAddress;
    house.modelId = own->houseAsset;
    std::fill_n(house.position, 3, 0.0f);
    std::fill_n(house.anglesAndScale, 3, 0.0f);
    house.anglesAndScale[3] = 1.0f;
    auto* const entity = reinterpret_cast<Entity*>(
        Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(&house)), &house, nullptr));
    self->house = static_cast<WorldEntityObject*>(entity);
    auto* const model = reinterpret_cast<ModelInstance*>(entity->model);
    model->renderGraph->flags |= 0x80000000;
    entity->drawFlags |= 2;
    for (int i = 0; i < 7; ++i)
        self->attachments[i] = ModelAttachments_FindByName(model, own->attachmentNames[i]);

    for (int i = 0; i < 7; ++i)
    {
        if (!self->attachments[i] || !self->attachments[i]->instance)
            continue;
        self->animPlayers[i] = AnimPlayer_Create(self->attachments[i]->instance);
        EntitySceneControlBanjoXHouseInterior_PlayAttachmentAnim(self, i, 0, 1);
    }

    self->pickedEffect = new SelectEffect(reinterpret_cast<GameWorld*>(Caff_Pointer(own->worldAddress)));
    self->pickedPage = 0;
    g_hasStartMenuPageMoved = 1;
    EntitySceneControlBanjoXHouseInterior_PlayAttachmentAnim(self, 0, 0, 0);
    EntitySceneControlBanjoXHouseInterior_PlayAttachmentAnim(self, 0, 1, 0);
    self->pickedPage = 0;
    return 1;
}

// 0x82446D90
void EntitySceneControlBanjoXHouseInterior_Destroy(Object* object)
{
    auto* const self = static_cast<EntitySceneControlBanjoXHouseInterior*>(object);
    for (int i = 0; i < 7; ++i)
    {
        delete self->animPlayers[i];
        self->animPlayers[i] = nullptr;
        self->currentAnims[i] = nullptr;
        if (self->animEvents[i])
        {
            Asset_Release(self->animEvents[i]);
            self->animEvents[i] = nullptr;
        }
    }
    if (self->pickedEffect)
    {
        self->pickedEffect->isFinished = 1;
        self->pickedEffect = nullptr;
    }
}

// 0x82446E18
void EntitySceneControlBanjoXHouseInterior_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlBanjoXHouseInterior*>(object);
    const int32_t type = MessageType(message);
    if (type == kObjMsgSceneBegin)
    {
        g_startMenuScene = App_OpenScene(g_app, 78, self, g_session.players[0]->padIndex, 0, 0, 0, 0, 0);
    }
    else if (type == kObjMsgSceneEnd)
    {
        App_CloseScene(g_app, &g_startMenuScene, 1);
        g_startMenuScene = 0;
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x82446EB8
void EntitySceneControlBanjoXHouseInterior_Slot5(Object* object, GameWorld* world, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlBanjoXHouseInterior*>(object);
    if (SelectEffect* const effect = self->pickedEffect;
        effect && self->pickedPage != -1 && self->attachments[self->pickedPage])
    {
        effect->outlinedVehicle = nullptr;
        effect->outlinesBlocks = 0;
        effect->outlinedBody.bodyEntry = nullptr;
        effect->outlinedBody.entity = nullptr;
        effect->outlinedBody.body = nullptr;
        effect->outlinedEntity = nullptr;
        effect->outlinedAttachment = self->attachments[self->pickedPage];
        effect->bodyModel = nullptr;
        effect->isShown = 1;
        effect->outlineViewport = 0;
        effect->unk130 = self->pickedPage != 4;
    }

    for (int i = 0; i < 7; ++i)
    {
        AnimPlayer* const player = self->animPlayers[i];
        if (!player)
            continue;
        AnimPlayer_Step(player, frameTime);
        AnimPlayer_ComputePose(player);
        auto* const bones = static_cast<EntityBones*>(self->attachments[i]->instance->boneSlots[world->frameIndex]);
        AnimPlayer_ApplyToModel(player, bones->hasNoBones ? nullptr : bones->matrices);
    }

    const int32_t page = self->pickedPage;
    if (page != -1 && self->animEvents[page] && self->currentAnims[page])
    {
        const ModelInstanceAttachment* const attachment = self->attachments[page];
        HouseSoundContext context;
        context.entity = self->house;
        if (const EntityAudioPoint10* const node = HouseSoundNode(attachment))
        {
            const Matrix44 frame = *attachment->firstFrame;
            Common_util_821EE470(node, &frame, nullptr, &context.position);
        }
        else
        {
            context.position = attachment->bufferCentres[world->bufferIndex];
        }
        AnimEvents_Fire(self->currentAnims[page], 0, static_cast<const AnimMixEvent*>(self->animEvents[page]),
                        EntitySceneControlBanjoXHouseInterior_GetClass_callback_82447238, &context);
    }
    self->age += frameTime;
}

// 0x82447238. The first type 27 sound after a page was moved to is the only one of its type that plays.
void EntitySceneControlBanjoXHouseInterior_GetClass_callback_82447238(const AnimMixEvent* event, int32_t, float,
                                                                      void* context, int32_t phase)
{
    const uint16_t type = event->type;
    if (phase || type < 26 || type > 31 || type == 29)
        return;
    if (type == 27)
    {
        const int32_t play = g_hasStartMenuPageMoved;
        g_hasStartMenuPageMoved = 0;
        if (!play)
            return;
    }
    const auto* const sound = static_cast<const HouseSoundEvent*>(event);
    const auto* const from = static_cast<const HouseSoundContext*>(context);
    avatar_PlaySlotSound(from->entity, sound->soundSlot, &sound->cue, &from->position, nullptr, 1);
}

// 0x82446920
const ObjectClass* EntitySceneControlBanjoXHouseInterior_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXHouseInterior_GetSize;
        table.init = EntitySceneControlBanjoXHouseInterior_Init;
        table.destroy = EntitySceneControlBanjoXHouseInterior_Destroy;
        table.handleMessage = EntitySceneControlBanjoXHouseInterior_HandleMessage;
        table.step = EntitySceneControlBanjoXHouseInterior_Slot5;
        return table;
    }();
    return &objectClass;
}

// Type 258, jinjoController.

namespace
{
constexpr int32_t kJinjos = 6;
constexpr int32_t kJinjoTag = 137;           // objTag_BanjoX_Actor_Jinjo1
constexpr int32_t kMinjoTag = 163;           // objTag_BanjoX_Actor_ShowdownTown_Minjo1
constexpr int32_t kLockupTag = 339;          // objTag_BanjoX_ShowDownTown_Lockup1
constexpr int32_t kMinjoHidingPlaceTag = 346; // objTag_BanjoX_ShowDownTown_MinjoHidingPlace1
constexpr int32_t kMinjosFree = 7;
constexpr uint32_t kMinjosFlag = 0x6DE;
constexpr int32_t kMinjoCounter = 73; // three bits per minjo: 0 not found, 7 free, else the lockup it's in from 1

int32_t MinjoState(int32_t index)
{
    return g_session.players[0]->counters[kMinjoCounter] >> (3 * index) & 7;
}

void PlayPrizeCue(GameWorld* world)
{
    if (world->objectHolder && world->objectHolder->prizeCue)
        PlayCue(world, &world->objectHolder->prizeCue);
}

bool InTags(int32_t tag, int32_t first)
{
    return tag >= first && tag < first + kJinjos;
}
} // namespace

// 0x824472B0. The Xbox gives its own 160 bytes.
void EntitySceneControlBanjoXJinjoController_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXJinjoController);
    sizes->paramsSize = sizeof(EntitySceneControlBanjoXJinjoControllerParams);
}

// 0x82447350
int32_t EntitySceneControlBanjoXJinjoController_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlBanjoXJinjoController*>(object);
    const auto* const own = static_cast<const EntitySceneControlBanjoXJinjoControllerParams*>(params);
    self->emptyHidingPlace = own->emptyHidingPlace;
    self->allJinjosScript = own->allJinjosScript;
    self->allMinjosScript = own->allMinjosScript;
    std::copy_n(own->minjoNotes, 6, self->minjoNotes);
    self->freedJinjoCount = 0;
    self->lockedUpMinjoCount = 0;
    return 1;
}

// 0x82447398
void EntitySceneControlBanjoXJinjoController_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlBanjoXJinjoController*>(object);
    GameWorld* const world = self->world;
    switch (MessageType(message))
    {
    case kObjMsgSceneAvatarInserted:
        EntitySceneControlBanjoXJinjoController_GetClass_callback_helper(
            self, static_cast<Object*>(static_cast<const WorldMessageAvatarInserted*>(message)->object));
        break;
    case kObjMsgBanjoShowdownTownFreeJinjo:
        ++self->freedJinjoCount;
        PlayPrizeCue(world);
        Player_AwardAchievement(g_session.players[0], 0x15);
        if (self->freedJinjoCount == kJinjos && self->allJinjosScript)
            Common_util_82399958(&world->scriptRequests, &self->allJinjosScript, 1);
        EntitySceneControlBanjoXJinjoController_GetClass_callback_helper_824477A8(self);
        break;
    case kObjMsgBanjoShowdownTownLockupMinjo:
        ++self->lockedUpMinjoCount;
        Player_AwardAchievement(g_session.players[0], 0x16);
        Player_AddNotes(g_session.players[0], self->minjoNotes[self->lockedUpMinjoCount - 1], 0, 0);
        PlayPrizeCue(world);
        if (self->lockedUpMinjoCount == kJinjos && self->allMinjosScript)
            Common_util_82399958(&world->scriptRequests, &self->allMinjosScript, 1);
        EntitySceneControlBanjoXJinjoController_GetClass_callback_helper_824477A8(self);
        break;
    case kObjMsgSceneEnd:
        EntitySceneControlBanjoXJinjoController_GetClass_callback_helper_824477A8(self);
        break;
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x82447568
void EntitySceneControlBanjoXJinjoController_GetClass_callback_helper(EntitySceneControlBanjoXJinjoController* self,
                                                                      Object* object)
{
    const int32_t tag = reinterpret_cast<const Entity*>(object)->tag;
    if (InTags(tag, kMinjoTag))
    {
        EntitySceneControlBanjoXJinjoController_GetClass_callback_helper_82447638(self, object);
    }
    else if (InTags(tag, kMinjoHidingPlaceTag))
    {
        EntitySceneControlBanjoXJinjoController_GetClass_callback_helper_824476E8(self, object);
    }
    else if (InTags(tag, kJinjoTag))
    {
        const bool free = Player_IsProgressFlagSet(g_session.players[0], 2, tag - kJinjoTag);
        if (free)
            ++self->freedJinjoCount;
        SetJinjoMessage message;
        WorldMessage_Init(&message, kObjMsgBanjoShowdownTownSetJinjoStatus);
        message.isQuiet = 1;
        message.status = free ? 2 : 1;
        object->objectClass->handleMessage(object, &message);
    }
}

// 0x82447638
void EntitySceneControlBanjoXJinjoController_GetClass_callback_helper_82447638(
    EntitySceneControlBanjoXJinjoController* self, Object* minjo)
{
    const int32_t state = MinjoState(reinterpret_cast<const Entity*>(minjo)->tag - kMinjoTag);
    if (!state || state == kMinjosFree)
        return;
    SetMinjoMessage message;
    WorldMessage_Init(&message, kObjMsgBanjoShowdownTownSetMinjoStatus);
    message.isQuiet = 1;
    message.status = 1;
    message.lockupType = kLockupTag + state - 1;
    message.world = self->world;
    ++self->lockedUpMinjoCount;
    minjo->objectClass->handleMessage(minjo, &message);
}

// 0x824476E8. A found minjo is made where it hid.
void EntitySceneControlBanjoXJinjoController_GetClass_callback_helper_824476E8(
    EntitySceneControlBanjoXJinjoController* self, Object* hidingPlace)
{
    auto* const entity = reinterpret_cast<Entity*>(hidingPlace);
    const int32_t index = entity->tag - kMinjoHidingPlaceTag;
    if (!MinjoState(index))
        return;
    const Vec4 position = entity->position;
    World_SpawnObjectFromAsset(self->world, &position, kNoAngles, 0.0f, &self->emptyHidingPlace, nullptr, nullptr,
                               kMinjoTag + index, 0, 0, 0, 0);
    Common_util_82384340(entity, 0);
}

// 0x824477A8
void EntitySceneControlBanjoXJinjoController_GetClass_callback_helper_824477A8(
    EntitySceneControlBanjoXJinjoController* self)
{
    if (!g_session.hasFirstPlayer)
        return;
    Profile* const player = g_session.players[0];
    if (!HasFlag(player, kMinjosFlag))
        return;

    int32_t states = 0;
    for (int32_t i = kJinjos - 1; i >= 0; --i)
    {
        GetMinjoMessage minjo;
        WorldMessage_Init(&minjo, kObjMsgBanjoShowdownTownGetMinjoStatus);
        minjo.isAnswered = 0;
        SendToTagged(self->world, kMinjoTag + i, &minjo);
        if (minjo.isAnswered)
        {
            const int32_t lockup = minjo.lockupType - kLockupTag;
            const bool locked = minjo.status == 1 && lockup >= 0 && lockup < kJinjos;
            states += locked ? lockup + 1 : kMinjosFree;
        }

        GetJinjoMessage jinjo;
        WorldMessage_Init(&jinjo, kObjMsgBanjoShowdownTownGetJinjoStatus);
        jinjo.isAnswered = 0;
        SendToTagged(self->world, kJinjoTag + i, &jinjo);
        if (!jinjo.isAnswered || jinjo.status == 2)
            Common_util_824AC2D8(player, 2, i, true);
        if (i > 0)
            states *= 8;
    }
    if (g_session.players[0]->counters[kMinjoCounter] != states)
    {
        g_session.players[0]->counters[kMinjoCounter] = states;
        Player_NoteProgressTime(g_session.players[0]);
    }
}

// 0x824472C8
const ObjectClass* EntitySceneControlBanjoXJinjoController_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXJinjoController_GetSize;
        table.init = EntitySceneControlBanjoXJinjoController_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntitySceneControlBanjoXJinjoController_HandleMessage;
        return table;
    }();
    return &objectClass;
}

// Type 261, showDownTown.

namespace
{
using Reward = EntitySceneControlBanjoXShowDownTown::Reward;

enum RewardKind : int32_t
{
    kRewardBlueprint,
    kRewardBlockSet,
    kReward2,
    kReward3,
    kReward4,
};

// What rewardStep is: per kind, the dialog comes up, then the reward is given and its display is waited for.
enum TownState : int32_t
{
    kTownIdle,
    kTownBlockSetDialog,
    kTownBlockSetDisplay,
    kTownBlueprints,
    kTownBlueprintDialog,
    kTownBlueprintDisplay = 6,
    kTownFlags,
    kTownFlagDialog,
    kTownLastFlags,
};

constexpr int32_t kJiggyBankTag = 328; // objTag_BanjoX_ShowDownTown_JiggyBank
constexpr int32_t kJiggyCounter = 57;
constexpr uint32_t kFlapBridgeFlag = 0x5B5;
constexpr uint32_t kFlappyBridgeFlag = 0x5B4;
constexpr uint32_t kDlcDialogFlag = 0x57E;
constexpr uint16_t kPortalMarkerElement = 28;

// A record of the rewards asset, 72 bytes.
struct RewardRecord
{
    int32_t jiggyCount;  // 0x00, the jiggies it takes, negative for none
    int32_t kind;        // 0x04, its kind
    char flagName[0x40]; // 0x08, the flag's name
};
static_assert(sizeof(RewardRecord) == 0x48);

uint32_t FlagIndex(const char* name)
{
    const int32_t index = WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                                         g_gameStateDefinition.flagNames + 1, name);
    return index == -1 ? 0 : static_cast<uint32_t>(index) + 1;
}

int32_t CountRewards(const EntitySceneControlBanjoXShowDownTown* self, int32_t kind)
{
    return static_cast<int32_t>(std::count_if(InlineArray_Begin<Reward>(self->dueRewards), InlineArray_End<Reward>(self->dueRewards),
                                              [kind](const Reward& reward) { return reward.kind == kind; }));
}

void ShowRewardDialog(EntitySceneControlBanjoXShowDownTown* self, const AssetId* dialog)
{
    if (*dialog)
        self->dialogId = QueueDialog(self->world, dialog, self);
}

bool RewardDialogUp(const EntitySceneControlBanjoXShowDownTown* self)
{
    return self->dialogId != -1 && self->dialogId != 0 && Dialog_FindById(self->world->level->dialogQueue, self->dialogId);
}

// Takes or lets go the world's counter groups.
void HoldGroups(EntitySceneControlBanjoXShowDownTown* self, int32_t hold)
{
    Common_util_82383B88(&self->world->holds, 0xFFFF, !hold);
    self->holdsWorldGroups = hold;
}

// Sets the flags of the rewards of the two kinds, then shows the dialog if there were any.
void GiveFlags(EntitySceneControlBanjoXShowDownTown* self, int32_t kind, int32_t otherKind, const AssetId* dialog)
{
    bool any = false;
    const Reward* const end = InlineArray_End<Reward>(self->dueRewards);
    for (const Reward* reward = InlineArray_Begin<Reward>(self->dueRewards); reward < end; ++reward)
    {
        if (reward->kind != kind && reward->kind != otherKind)
            continue;
        if (reward->progressFlag)
            Player_SetFlag(g_session.players[0], 0, reward->progressFlag, true);
        any = true;
    }
    if (any)
        ShowRewardDialog(self, dialog);
}

// The first of the avatar's bodies with the name's id; the Xbox reads through a null one.
Entity_758_D4* BridgeBody(const GameWorld* world, AssetId id)
{
    const auto* const avatar = static_cast<const Entity*>(world->background);
    const Entity_758* const found = std::find_if(static_cast<const Entity_758*>(avatar->movingParts),
                                                 static_cast<const Entity_758*>(avatar->movingPartsEnd),
                                                 [id](const Entity_758& entry) { return entry.attachmentNameId == id; });
    return found->body;
}

void PushBridge(void* body)
{
    const Vec4 force{0.0f, 0.0f, -1000000.0f, 0.0f};
    Common_util_82256130(body, kXboxFrameTime, &force);
}

// Whether the bridge's hinge has turned past 80 degrees.
bool BridgeDown(HavokReferencedObject* constraint)
{
    return std::fabs(HavokConstraint_Results(constraint)[5]) > 1.3962634f;
}
} // namespace

// 0x8244EA98. The Xbox gives its own 232 bytes.
void EntitySceneControlBanjoXShowDownTown_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXShowDownTown);
    sizes->paramsSize = sizeof(EntitySceneControlBanjoXShowDownTownParams);
}

// 0x8244EAB0. The flags the player already has aren't kept.
int32_t EntitySceneControlBanjoXShowDownTown_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlBanjoXShowDownTown*>(object);
    const auto* const own = static_cast<const EntitySceneControlBanjoXShowDownTownParams*>(params);
    self->blockSetDialog = own->blockSetDialog;
    self->blockSetsDialog = own->blockSetsDialog;
    self->blueprintDialog = own->blueprintDialog;
    self->blueprintsDialog = own->blueprintsDialog;
    self->flagDialog = own->flagDialog;
    self->otherFlagDialog = own->otherFlagDialog;
    self->holdsWorldGroups = 0;
    self->isRunningScript = 0;
    if (own->rewardsAsset)
    {
        void* const asset = Asset_Get(&own->rewardsAsset, 0);
        const uint32_t count = Asset_GetSize(asset) / sizeof(RewardRecord);
        InlineArray_Init(&self->comingRewards, sizeof(Reward), count, 0);
        InlineArray_Init(&self->dueRewards, sizeof(Reward), 0, 0);
        const auto* const records = static_cast<const RewardRecord*>(asset);
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t flag = FlagIndex(records[i].flagName);
            if (flag && !HasFlag(g_session.players[0], flag) && records[i].jiggyCount >= 0)
            {
                *static_cast<Reward*>(InlineArray_Push(&self->comingRewards)) =
                    Reward{records[i].jiggyCount, 0, records[i].kind, flag};
            }
        }
        Asset_Release(asset);
    }
    self->dialogId = -1;
    self->hasSoughtBridges = 0;
    self->jiggyCount = g_session.players[0]->counters[kJiggyCounter];
    EntitySceneControlBanjoXShowDownTown_shared(self);
    return 1;
}

// 0x8244EC40
void EntitySceneControlBanjoXShowDownTown_Destroy(Object* object)
{
    auto* const self = static_cast<EntitySceneControlBanjoXShowDownTown*>(object);
    InlineArray_Free(&self->comingRewards);
    InlineArray_Free(&self->dueRewards);
}

// 0x8244EC78
void EntitySceneControlBanjoXShowDownTown_Slot5(Object* object, GameWorld* world, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlBanjoXShowDownTown*>(object);
    if (g_session.hasFirstPlayer)
    {
        const int32_t jiggies = g_session.players[0]->counters[kJiggyCounter];
        if (static_cast<uint32_t>(jiggies) > static_cast<uint32_t>(self->jiggyCount))
            self->jiggyCount = jiggies;
        if (g_loadedDlcCount <= 0 || !UsesStr_aid_dialog_banjoxdlc_showdowntown_goldtt(self, world))
        {
            EntitySceneControlBanjoXShowDownTown_shared(self);
            EntitySceneControlBanjoXShowDownTown_GetClass_callback_helper(self);
        }
    }
    self->age += frameTime;
}

// 0x8244ED20. A bridge that was down before is pushed down at once; the flag is set once it first comes down.
void EntitySceneControlBanjoXShowDownTown_Slot6(Object* object, GameWorld* world)
{
    auto* const self = static_cast<EntitySceneControlBanjoXShowDownTown*>(object);
    const bool flapDown = HasFlag(g_session.players[0], kFlapBridgeFlag);
    const bool flappyDown = HasFlag(g_session.players[0], kFlappyBridgeFlag);
    if (!self->hasSoughtBridges)
    {
        self->flapBridge = BridgeBody(world, AssetId_FromName("|REFERENCE_flapbridge|", 0));
        self->flapBridgeConstraint = static_cast<HavokReferencedObject*>(hkpEntity_GetConstraint(self->flapBridge, 0));
        self->unkD8 = HavokConstraint_Data(self->flapBridgeConstraint);
        self->flappyBridge = BridgeBody(world, AssetId_FromName("|REFERENCE_flappybridge1|", 0));
        self->flappyBridgeConstraint = static_cast<HavokReferencedObject*>(hkpEntity_GetConstraint(self->flappyBridge, 0));
        self->unkE4 = HavokConstraint_Data(self->flappyBridgeConstraint);
        if (flapDown)
            PushBridge(self->flapBridge);
        if (flappyDown)
            PushBridge(self->flappyBridge);
        self->hasSoughtBridges = 1;
    }
    if (!flapDown && BridgeDown(self->flapBridgeConstraint))
        Player_SetFlag(g_session.players[0], 0, kFlapBridgeFlag, true);
    if (!flappyDown && BridgeDown(self->flappyBridgeConstraint))
        Player_SetFlag(g_session.players[0], 0, kFlappyBridgeFlag, true);
}

// 0x8244F010
void EntitySceneControlBanjoXShowDownTown_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlBanjoXShowDownTown*>(object);
    GameWorld* const world = self->world;
    sceneControlObj_HandleMessage(object, message);
    switch (MessageType(message))
    {
    case kObjMsgSceneBegin:
        self->dialogCue = world->objectHolder->prizeCue;
        self->rewardCue = world->objectHolder->unk24;
        EntitySceneControlBanjoXShowDownTown_SpawnDlcPortalMarkers(world);
        break;
    case kObjMsgSceneEnd:
        if (self->dialogId != -1)
        {
            Dialog_StopCurrent(world->level->dialogQueue, self->dialogId);
            self->dialogId = -1;
        }
        break;
    case kObjMsgBanjoDialogStarted:
        if (self->dialogId != -1 && static_cast<const WorldMessageDialogEnded*>(message)->dialog->id == self->dialogId &&
            self->dialogCue)
            PlayCue(world, &self->dialogCue);
        break;
    case kObjMsgBanjoDialogEnded:
        if (self->dialogId != -1 && static_cast<const WorldMessageDialogEnded*>(message)->dialog->id == self->dialogId)
            self->dialogId = -1;
        break;
    }
}

// 0x8244F150. After a removal both walks go on from the list's second entry, as the Xbox's do.
void EntitySceneControlBanjoXShowDownTown_shared(EntitySceneControlBanjoXShowDownTown* self)
{
    const int32_t jiggies = g_session.players[0]->counters[kJiggyCounter];
    for (Reward* reward = InlineArray_Begin<Reward>(self->comingRewards);
         reward < InlineArray_End<Reward>(self->comingRewards) && reward->jiggyCount <= jiggies;
         reward = InlineArray_Begin<Reward>(self->comingRewards) + 1)
    {
        if (!reward->progressFlag || !HasFlag(g_session.players[0], reward->progressFlag))
            *static_cast<Reward*>(InlineArray_Push(&self->dueRewards)) = *reward;
        InlineArray_Remove(&self->comingRewards, reward);
    }

    for (Reward* reward = InlineArray_Begin<Reward>(self->dueRewards); reward < InlineArray_End<Reward>(self->dueRewards); ++reward)
    {
        if (!reward->progressFlag || !HasFlag(g_session.players[0], reward->progressFlag))
            continue;
        InlineArray_Remove(&self->dueRewards, reward);
        reward = InlineArray_Begin<Reward>(self->dueRewards);
    }
}

// 0x8244F260
void EntitySceneControlBanjoXShowDownTown_GetClass_callback_helper(EntitySceneControlBanjoXShowDownTown* self)
{
    GameWorld* const world = self->world;
    LevelDisplay* const unlockables = world->level->display;
    const Reward* const begin = InlineArray_Begin<Reward>(self->dueRewards);
    const Reward* const end = InlineArray_End<Reward>(self->dueRewards);
    switch (self->rewardStep)
    {
    case kTownIdle:
    {
        if (begin == end || world->cutscenePlayer->current)
            break;
        SuckedUpMessage message;
        WorldMessage_Init(&message, kObjMsgBanjoJiggyBankAreJiggiesBeingSuckedUp);
        Common_util_82395100(world, &message, kJiggyBankTag);
        if (message.isSuckedUp || !unlockables)
            break;
        const int32_t count = CountRewards(self, kRewardBlockSet);
        if (!count)
        {
            self->rewardStep = kTownBlueprints;
            break;
        }
        HoldGroups(self, 1);
        ShowRewardDialog(self, count == 1 ? &self->blockSetDialog : &self->blockSetsDialog);
        self->rewardStep = kTownBlockSetDialog;
        break;
    }
    case kTownBlockSetDialog:
    {
        if (RewardDialogUp(self))
            break;
        bool any = false;
        for (const Reward* reward = begin; unlockables && reward < end; ++reward)
        {
            if (reward->kind != kRewardBlockSet)
                continue;
            Unlockables_UnlockBlockSet(&unlockables->unlockedBlocks, reward->progressFlag, 1);
            any = true;
        }
        if (any && self->rewardCue)
            PlayCue(world, &self->rewardCue);
        self->rewardStep = kTownBlockSetDisplay;
        break;
    }
    case kTownBlockSetDisplay:
        if (!IngameView_GetComponentInfoScene(g_app->layoutStack, g_session.players[0]))
            self->rewardStep = kTownBlueprints;
        break;
    case kTownBlueprints:
        if (const int32_t count = CountRewards(self, kRewardBlueprint))
        {
            if (!self->holdsWorldGroups)
                HoldGroups(self, 1);
            ShowRewardDialog(self, count == 1 ? &self->blueprintDialog : &self->blueprintsDialog);
        }
        self->rewardStep = kTownBlueprintDialog;
        break;
    case kTownBlueprintDialog:
    {
        if (RewardDialogUp(self))
            break;
        bool any = false;
        for (const Reward* reward = begin; unlockables && reward < end; ++reward)
        {
            if (reward->kind != kRewardBlueprint)
                continue;
            Unlockables_UnlockBlueprint(&unlockables->awardedVehicles, reward->progressFlag);
            any = true;
        }
        if (any && self->rewardCue)
            PlayCue(world, &self->rewardCue);
        self->rewardStep = kTownBlueprintDisplay;
        break;
    }
    case kTownBlueprintDisplay:
        if (!IngameView_GetLoadVehicleScene(g_app->layoutStack, g_session.players[0]))
            self->rewardStep = kTownFlags;
        break;
    case kTownFlags:
        if (self->holdsWorldGroups)
            HoldGroups(self, 0);
        GiveFlags(self, kReward2, kReward3, &self->flagDialog);
        self->rewardStep = kTownFlagDialog;
        break;
    case kTownFlagDialog:
        if (!RewardDialogUp(self))
            self->rewardStep = kTownLastFlags;
        break;
    case kTownLastFlags:
        GiveFlags(self, kReward4, kReward4, &self->otherFlagDialog);
        self->rewardStep = kTownIdle;
        break;
    }
}

// 0x8244F8B0
void EntitySceneControlBanjoXShowDownTown_SpawnDlcPortalMarkers(GameWorld* world)
{
    AssetId id;
    if (!world || g_loadedDlcCount <= 0 || !NamedAssets_Find("dlc_portalmarker", &id))
        return;
    auto* list = static_cast<LevelElementList*>(Mem_Alloc(sizeof(LevelElementList)));
    list->count = 0;
    list->size = sizeof(LevelElementList);
    list = World_util_82364768(&id, list, 0);
    if (!list)
        return;
    auto* const bytes = reinterpret_cast<uint8_t*>(list);
    if (list->count)
    {
        for (uint32_t offset = sizeof(LevelElementList); offset < list->size;)
        {
            auto* const element = reinterpret_cast<LevelElement*>(bytes + offset);
            if (element->type == kPortalMarkerElement)
                LevelElementType_bool(element, world, 0);
            offset += element->size;
        }
    }
    Level_util_82364958(list);

    Profile* const player = g_session.players[0];
    if (!HasFlag(player, kDlcDialogFlag) && NamedAssets_Find("dlc_showdlc1doordialog", &id))
    {
        Player_SetFlag(player, 0, kDlcDialogFlag, true);
        Common_util_823999D0(&world->scriptRequests, &id, 2);
    }
}

// 0x8244F9F0
int32_t UsesStr_aid_dialog_banjoxdlc_showdowntown_goldtt(EntitySceneControlBanjoXShowDownTown* self,
                                                         GameWorld* world)
{
    constexpr uint32_t kGoldttFlag = 0x4EB;
    constexpr uint32_t kGoldttSaidFlag = 0x4EC;
    constexpr uint32_t kFirstItemFlag = 0x4ED;
    constexpr uint32_t kItemSaidFlag = 0x4F4;

    Profile* const player = g_session.players[0];
    if (HasFlag(player, kGoldttFlag) && !HasFlag(player, kGoldttSaidFlag))
    {
        const AssetId id = AssetId_FromName("aid_dialog_banjoxdlc_showdowntown_goldtthouse", 0);
        Player_SetFlag(player, 0, kGoldttSaidFlag, true);
        Common_util_823999D0(&world->scriptRequests, &id, 1);
        self->isRunningScript = 1;
        return self->isRunningScript;
    }

    bool won = false;
    for (uint32_t flag = kFirstItemFlag; flag < kItemSaidFlag; ++flag)
        won = won || HasFlag(player, flag);
    if (g_loadedDlcCount > 0 && !HasFlag(player, kItemSaidFlag) && won)
    {
        AssetId id;
        NamedAssets_Find("first_sns_item_won", &id);
        Common_util_823999D0(&world->scriptRequests, &id, 1);
        self->isRunningScript = 1;
        Player_SetFlag(player, 0, kItemSaidFlag, true);
    }
    else if (self->isRunningScript && world->scriptRequests.requests.end == world->scriptRequests.requests.data)
    {
        self->isRunningScript = 0;
    }
    return self->isRunningScript;
}

// 0x821C7A38
const ObjectClass* EntitySceneControlBanjoXShowDownTown_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXShowDownTown_GetSize;
        table.init = EntitySceneControlBanjoXShowDownTown_Init;
        table.destroy = EntitySceneControlBanjoXShowDownTown_Destroy;
        table.handleMessage = EntitySceneControlBanjoXShowDownTown_HandleMessage;
        table.step = EntitySceneControlBanjoXShowDownTown_Slot5;
        table.lateStep = EntitySceneControlBanjoXShowDownTown_Slot6;
        return table;
    }();
    return &objectClass;
}
