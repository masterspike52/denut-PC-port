#include "game/dialog_camera.h"

#include <cmath>
#include <cstddef>
#include <cstring>

#include "core/array.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/anim_events.h"
#include "game/app.h"
#include "game/boggys_gym.h"
#include "game/camera.h"
#include "game/common_shop.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/ingame_view.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/objects.h"
#include "game/script_conditions.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

static_assert(offsetof(DialogActorAsset, talkAnims) == 0xC0);

namespace
{
constexpr float kDegreesToRadians = 0.017453292f; // flt_820FF5C0
constexpr float kQuarterTurn = 1.5707964f;        // flt_82109808
constexpr float kCastRadius = 0.2f;               // flt_82100488
constexpr uint32_t kPropertyMovingPart = 0x201E;  // a body's property holding its MovingPart
constexpr uint32_t kAttachmentHidden = 0x08000000; // an attachment's flags: it's hidden with either
constexpr uint32_t kAttachmentLeftOut = 0x10000000;
constexpr uint32_t kCameraFlagUnderwater = 0x20; // what 0x82546FE0 sets in place of 0x10 with the eye under water
constexpr int32_t kCharacterBoggy = 14;
constexpr int32_t kBoggyEntryId = 12; // the id of the world's 0x89C entry scene 33 frames

// 0x82D8F8C0: the names 0x823E97D0 matches.
constexpr const char* kCharacterIds[33] = {
    "dbCharData_Id_Banjo",        "dbCharData_Id_Kazooie",     "dbCharData_Id_Grunty",
    "dbCharData_Id_Mumbo",        "dbCharData_Id_Klungo",      "dbCharData_Id_TrophyThomas",
    "dbCharData_Id_Bottles",      "dbCharData_Id_MrFit",       "dbCharData_Id_Jinjo1",
    "dbCharData_Id_Jinjo2",       "dbCharData_Id_Jinjo3",      "dbCharData_Id_Jinjo4",
    "dbCharData_Id_Jinjo5",       "dbCharData_Id_Humba",       "dbCharData_Id_Boggy",
    "dbCharData_Id_Blubber",      "dbCharData_Id_Pikelet",     "dbCharData_Id_Jolly",
    "dbCharData_Id_Penguin",      "dbCharData_Id_Piddles",     "dbCharData_Id_LOG",
    "dbCharData_Id_PikeletChair", "dbCharData_Id_PigPig",      "dbCharData_Id_Rhino",
    "dbCharData_Id_Boggy2",       "dbCharData_Id_GruntysHead", "dbCharData_Id_BanjoFat",
    "dbCharData_Id_Narrator",     "dbCharData_Id_KazooieFat",  "dbCharData_Id_Jinjo6",
    "dbCharData_Id_JamJarsRadio", "dbCharData_Id_KingJingaling", "dbCharData_Id_GhostPig",
};

// A record of the character_info_mapping asset, 0x84 bytes.
struct CharacterInfoMapping
{
    char characterName[0x40];  // 0x00, a dbCharData_Id name
    char objectTypeName[0x40]; // 0x40, the character's object type name
    AssetId dialogActor;       // 0x80, the character's dialog actor asset
};
static_assert(sizeof(CharacterInfoMapping) == 0x84);

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}

float Length3(const Vec4& v)
{
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

const DialogActorAsset* AssetOf(const LoadedDialogActor* actor)
{
    return static_cast<const DialogActorAsset*>(actor->asset);
}

void Release(LoadedDialogActor* actor)
{
    if (--actor->referenceCount == 0)
    {
        Asset_Release(actor->asset);
        Mem_Free(actor);
    }
}

void PushEntity(InlineArray* array, Entity* entity)
{
    *static_cast<Entity**>(InlineArray_Push(array)) = entity;
}

template <typename T>
void PushOnce(InlineArray* array, T* item)
{
    for (T* const* it = InlineArray_Begin<T*>(*array); it < InlineArray_End<T*>(*array); ++it)
    {
        if (*it == item)
            return;
    }
    *static_cast<T**>(InlineArray_Push(array)) = item;
}

void ReleaseQuery(WorldQuery* entry)
{
    entry->ignored.count = 0;
    entry->ignored.end = entry->ignored.data;
    entry->world->objectGrid.slotsInUse[entry->slot] = 0;
}

// The entity of the world's 0x89C entry with the id, or null.
Entity* FindWorldEntry(GameWorld* world, int32_t id)
{
    for (WorldActorEntry* it = world->actors; it < world->actorsEnd; ++it)
    {
        if (it->type == id)
            return reinterpret_cast<Entity*>(it->actor);
    }
    return nullptr;
}

// Frames the entity with the actor on the camera, outside any dialog.
void FrameEntity(Camera* camera, Entity* entity, const LoadedDialogActor* actor)
{
    Vec4 eye{};
    Vec4 target{};
    float size = 0.0f;
    if (DialogCamera_PlaceFacingEntity(entity, actor, &eye, &target, &size, 0, 0.0f))
        DialogCamera_LookFrom(nullptr, camera, &eye, &target, size);
}
} // namespace

// 0x823E9610. Counts the asset's talk anims per set, keeping each set's first.
LoadedDialogActor* LoadedDialogActor_Create(const AssetId* id)
{
    auto* const actor = static_cast<LoadedDialogActor*>(Mem_Alloc(sizeof(LoadedDialogActor)));
    actor->referenceCount = 1;
    for (int i = 0; i < 4; ++i)
    {
        actor->talkAnims[i] = nullptr;
        actor->talkAnimCounts[i] = 0;
    }
    actor->asset = Asset_Get(id, 1);
    const uint32_t size = Asset_GetSize(actor->asset);
    const DialogActorAsset* const asset = AssetOf(actor);
    const DialogTalkAnim* const anims = asset->talkAnims;
    const auto count = static_cast<int32_t>((size - offsetof(DialogActorAsset, talkAnims)) / sizeof(DialogTalkAnim));
    for (int32_t i = 0; i < count; ++i)
    {
        const uint32_t set = anims[i].animSet;
        if (!actor->talkAnims[set])
            actor->talkAnims[set] = &anims[i];
        ++actor->talkAnimCounts[set];
    }
    actor->voiceCues[0] = asset->voiceCuesSet0;
    actor->voiceCues[1] = asset->voiceCuesSet1;
    actor->voiceCues[2] = asset->voiceCuesSet2;
    actor->voiceCues[3] = asset->voiceCuesSet3;
    return actor;
}

// 0x823E97D0
int32_t DialogCharacter_IndexFromName(const char* name)
{
    for (int32_t i = 0; i < 33; ++i)
    {
        if (std::strcmp(name, kCharacterIds[i]) == 0)
            return i;
    }
    return 33;
}

// 0x82546E70. The Xbox fills w from a constant register; it's left 0 here, as the turn drops it.
Vec4 LoadedDialogActor_GetLookAtPoint(const LoadedDialogActor* actor, Entity* entity)
{
    const DialogActorAsset* const asset = AssetOf(actor);
    Vec4 point{asset->lookAtPoint[0], asset->lookAtPoint[1], asset->lookAtPoint[2], 0.0f};
    if (!entity)
        return point;
    if (Entity_GetParent(entity))
        point.y *= asset->parentedHeightScale;
    return Add(Quat_Rotate(entity->rotation, point), entity->position);
}

// 0x82546930. The Xbox takes the scale's reciprocal estimate to undo it on the forward axis.
bool DialogCamera_PlaceFacingEntity(Entity* entity, const LoadedDialogActor* actor, Vec4* eye, Vec4* target, float* size,
                                int32_t half, float extra)
{
    if (!entity)
        return false;
    *target = LoadedDialogActor_GetLookAtPoint(actor, entity);
    float distance = entity->capsuleRadius * entity->scaleZ * entity->modelScale * 4.0f;
    *size = distance;
    if (half)
        distance *= 0.5f;
    distance += extra;
    const float scale = entity->scaleZ * entity->modelScale;
    const Vec4 forward = Scale(entity->transform.r[2], 1.0f / scale);
    *eye = Add(Scale(forward, distance), *target);
    DialogCamera_TurnToClearView(entity, eye, target);
    return true;
}

// 0x82547168
void DialogCamera_TurnToClearView(Entity* entity, Vec4* eye, const Vec4* target)
{
    constexpr float kTurns[4] = {45.0f, -45.0f, 85.0f, -85.0f};
    constexpr uint32_t kLayers = 34;
    constexpr uint32_t kMask = 0x4000;
    const Vec4 start = *eye;
    for (int32_t i = 0; i < 4; ++i)
    {
        GameWorld* const world = entity->world;
        if (!world)
            return;
        WorldQuery* const entry = WorldQueries_ClaimQuery(world->queries);
        Vec4 to = *eye;
        PushEntity(&entry->ignored, entity);
        entry->collisionLayers = kLayers;
        const bool blocked = WorldQuery_SphereCast(entry, target, &to, kCastRadius, kMask, 0, 1, 1) != 0;
        ReleaseQuery(entry);
        if (!blocked)
            return;
        if (i == 3)
            *eye = start;
        else
            *eye = Add(Vector3_RotateAboutY(Sub(start, *target), kTurns[i] * kDegreesToRadians), *target);
    }
}

// 0x82546FE0. depthOfField[2] and [3] sit half the size, at least 2.5, either side of the target's distance; [2] stays
// at least 0.5 and [3] at least 5.
void DialogCamera_LookFrom(Dialog* dialog, Camera* camera, const Vec4* eye, const Vec4* target, float size)
{
    constexpr float kMinSize = 5.0f; // flt_82104B08
    camera->position = *eye;
    const float half = (size - kMinSize >= 0.0f ? size : kMinSize) * 0.5f;
    const float distance = Length3(Sub(*eye, *target));
    Camera_LookAt(camera, target);

    uint32_t flags = camera->flags;
    if (dialog)
    {
        GameWorld* const world = dialog->world;
        if (!world)
            return;
        Vec4 position = camera->position;
        float height = 0.0f;
        if (world->water && LevelWater_GetHeight(world->water, &position.x, &height, nullptr, 0) &&
            !(position.y >= height))
        {
            camera->flags = (flags & ~(kCameraFlagDepthOfField | kCameraFlagUnderwater)) | kCameraFlagUnderwater;
            return;
        }
        flags = (flags & ~(kCameraFlagDepthOfField | kCameraFlagUnderwater)) | kCameraFlagDepthOfField;
    }
    else
    {
        flags |= kCameraFlagDepthOfField;
    }
    camera->depthOfField[0] = 0.01f;
    camera->depthOfField[1] = distance + 25.0f;
    camera->depthOfField[4] = 0.8f;
    const float farEdge = distance + half;
    const float nearEdge = distance - half;
    camera->depthOfField[3] = kMinSize - farEdge >= 0.0f ? kMinSize : farEdge;
    camera->depthOfField[2] = 0.5f - nearEdge >= 0.0f ? 0.5f : nearEdge;
    camera->flags = flags;
}

// 0x82546BD0. Each cast takes the first record of each result: a body's MovingPart goes on hiddenParts unless its
// attachment is hidden already, other entities on hiddenEntities unless they belong to the pair or are already counted.
bool DialogCamera_HideObstructions(Dialog* dialog, const LoadedDialogActor* actor, Entity* entity, Entity* other,
                                const Vec4* eye)
{
    constexpr uint32_t kLayers = 142;
    constexpr uint32_t kMask = 4;
    GameWorld* const world = entity->world;
    if (!world || !dialog)
        return false;
    WorldQuery* const entry = WorldQueries_ClaimQuery(world->queries);
    PushEntity(&entry->ignored, entity);
    if (other)
        PushEntity(&entry->ignored, other);
    entry->collisionLayers = kLayers;

    bool hid = false;
    Entity* const pair[2] = {entity, other};
    for (Entity* const target : pair)
    {
        if (!target)
            continue;
        Vec4 to = LoadedDialogActor_GetLookAtPoint(actor, target);
        WorldQuery_SphereCast(entry, eye, &to, kCastRadius, kMask, 0, 0, 0);
        if (entry->resultCount == 0)
            WorldQuery_SphereCast(entry, eye, &to, kCastRadius, kMask, 0, 0, 0);
        const int32_t count = entry->resultCount;
        for (int32_t i = 0; i < count; ++i)
        {
            const auto* const record = reinterpret_cast<const CastHit*>(entry->results[i].hits->begin);
            auto* const part = record->body ? static_cast<MovingPart*>(HavokEntity_PropertyPointer(record->body, kPropertyMovingPart))
                                            : nullptr;
            if (part)
            {
                if (!part->attachment)
                    continue;
                const uint32_t flags = part->attachment->flags;
                if ((flags & kAttachmentLeftOut) || (flags & kAttachmentHidden))
                    continue;
                PushOnce(&dialog->hiddenParts, part);
                hid = true;
                continue;
            }

            auto* const hit = static_cast<Entity*>(record->entity);
            if (!hit || hit == entity || hit == other)
                continue;
            Entity* const child = hit->node.firstChild ? Entity_FromNode(hit->node.firstChild) : nullptr;
            if (child && (child == entity || child == other))
                continue;
            if (hit->hiddenCount)
                continue;
            PushOnce(&dialog->hiddenEntities, hit);
            hid = true;
        }
    }
    ReleaseQuery(entry);
    return hid;
}

// 0x82546B38
void DialogCamera_FrameFacingEntity(Dialog* dialog, Camera* camera, Entity* entity, const LoadedDialogActor* actor, int32_t half,
                       float extra)
{
    Vec4 eye{};
    Vec4 target{};
    float size = 0.0f;
    if (!DialogCamera_PlaceFacingEntity(entity, actor, &eye, &target, &size, half, extra))
        return;
    DialogCamera_LookFrom(dialog, camera, &eye, &target, size);
    if (dialog)
        DialogCamera_HideObstructions(dialog, actor, entity, nullptr, &eye);
}

// 0x82546508. The Xbox fills the offset's w from a constant register; it's left 0 here, as the turn drops it.
bool DialogCamera_PlaceOverShoulder(Entity* speaker, const LoadedDialogActor* actor, Entity* other, Vec4* eye, Vec4* target,
                                float* size)
{
    constexpr float kAhead = 5.0f; // 0x82104AEC's eighth word
    if (!speaker)
        return false;
    const DialogActorAsset* const asset = AssetOf(actor);
    Vec4 offset{asset->cameraOffset[0], asset->cameraOffset[1], asset->cameraOffset[2], 0.0f};
    if (Entity_GetParent(speaker))
        offset.y *= asset->parentedHeightScale;
    const Vec4 position = speaker->position;
    if (other && !other->isDialogActor)
    {
        *target = other->position;
        target->y = other->modelScale * other->capsuleHeight * other->scaleZ * 0.5f + target->y;
    }
    else
    {
        const float scale = speaker->modelScale * speaker->scaleZ;
        *target = Add(Scale(Scale(speaker->transform.r[2], 1.0f / scale), kAhead), position);
    }
    float yaw;
    Vector3_ToYaw(&yaw, Sub(*target, position));
    *size = speaker->modelScale * speaker->capsuleRadius * speaker->scaleZ;
    *eye = Add(position, Vector3_RotateAboutY(offset, yaw));
    return true;
}

// 0x82546A80
void DialogCamera_FrameOverShoulder(Dialog* dialog, Camera* camera, Entity* speaker, const LoadedDialogActor* actor,
                                Entity* other)
{
    Vec4 eye{};
    Vec4 target{};
    float size = 0.0f;
    if (!DialogCamera_PlaceOverShoulder(speaker, actor, other, &eye, &target, &size))
        return;
    DialogCamera_LookFrom(dialog, camera, &eye, &target, size);
    if (DialogCamera_HideObstructions(dialog, actor, speaker, other, &eye))
        DialogCamera_FrameFacingEntity(dialog, camera, speaker, actor, 1, 0.0f);
}

// 0x825466E8. Without the other entity the Xbox turns a constant register's vector by the speaker's yaw; +z, its
// facing, is taken here.
bool DialogCamera_PlaceSideOn(Entity* speaker, Entity* other, Vec4* eye, Vec4* target, float* size, int32_t left,
                                float extra, int32_t angle)
{
    constexpr float kHalfView = 0.96f; // flt_8210A4D0
    constexpr float kAhead = 5.0f;     // flt_82104B08
    const float height = speaker->capsuleHeight * speaker->scaleZ * speaker->modelScale;
    float reach = speaker->scaleZ * speaker->modelScale * speaker->capsuleRadius + extra;
    *target = speaker->position;
    target->y = height * 0.5f + target->y;

    Vec4 direction;
    if (other && !other->isDialogActor)
    {
        const Vec4 apart = Sub(speaker->position, other->position);
        *target = Scale(Add(speaker->position, other->position), 0.5f);
        const float otherHeight = other->capsuleHeight * other->scaleZ * other->modelScale;
        reach = other->capsuleRadius * other->scaleZ * other->modelScale + reach;
        target->y = (height - otherHeight >= 0.0f ? height : otherHeight) * 0.5f + target->y;
        const float out = Length3(apart) / Math_Tan(kHalfView) + reach;
        const Vec4 flat{apart.x, 0.0f, apart.z, apart.w};
        const float flatLength = Length3(flat);
        direction = flatLength == 0.0f ? Vec4{} : Scale(flat, out / flatLength);
    }
    else
    {
        float angles[3];
        Entity_GetWorldAngles(speaker, angles);
        direction = Scale(Vector3_RotateAboutY(Vec4{0.0f, 0.0f, 1.0f, 0.0f}, angles[1]), reach + kAhead);
    }
    const float base = static_cast<float>(angle) * kDegreesToRadians;
    const float turn = left ? base + kQuarterTurn : base - kQuarterTurn;
    *eye = Add(Vector3_RotateAboutY(direction, turn), *target);
    *size = speaker->modelScale * speaker->capsuleRadius * speaker->scaleZ;
    return true;
}

// 0x823ED3C8. Adds the queue's camera for the dialog first, then frames a waiting line by its cameraFraming.
void DialogCamera_FrameLine(DialogLine* line, Dialog* dialog)
{
    if (!dialog->usesCamera || dialog->cutscene)
        return;
    if (dialog->queue->cameraDialogId == -1)
    {
        CameraSystem_AddCamera(dialog->playerSlot, &dialog->queue->camera, 1);
        dialog->queue->cameraDialogId = dialog->id;
    }
    if (line->kind != 2)
        return;

    Camera* const camera = &dialog->queue->camera;
    const LoadedDialogActor* const speakerActor = dialog->actors[line->speakerSlot].loadedActor;
    const LoadedDialogActor* const otherActor = dialog->actors[line->listenerSlot].loadedActor;
    switch (line->cameraFraming)
    {
    case 0:
        DialogCamera_FrameOverShoulder(dialog, camera, line->speaker, speakerActor, line->listener);
        break;
    case 1:
        DialogCamera_FrameOverShoulder(dialog, camera, line->listener, otherActor, line->speaker);
        break;
    case 2:
        DialogCamera_FrameFacingEntity(dialog, camera, line->speaker, speakerActor, 0, line->cameraDistance);
        break;
    case 3:
        DialogCamera_FrameFacingEntity(dialog, camera, line->listener, otherActor, 0, line->cameraDistance);
        break;
    case 4:
    case 5:
    {
        Entity* const speaker = line->speaker;
        Entity* const other = line->listener;
        if (!speaker)
            return;
        Vec4 eye{};
        Vec4 target{};
        float size = 0.0f;
        if (!DialogCamera_PlaceSideOn(speaker, other, &eye, &target, &size, line->cameraFraming == 4, line->cameraDistance,
                                        line->cameraAngle))
            return;
        DialogCamera_LookFrom(dialog, camera, &eye, &target, size);
        if (DialogCamera_HideObstructions(dialog, speakerActor, speaker, other, &eye))
            DialogCamera_FrameFacingEntity(dialog, camera, speaker, speakerActor, 1, 0.0f);
        break;
    }
    default:
        break;
    }
}

// 0x825CC878. Once, frames Boggy's world entry with his dialog actor asset.
void BoggysGym_FrameBoggy(UIScene* base)
{
    auto* const scene = static_cast<BoggysGym*>(base);
    if (!scene->needsFraming)
        return;
    AssetId id = 0;
    NamedAssets_Find("character_info_mapping", &id);
    auto* const mapping = static_cast<CharacterInfoMapping*>(Asset_Get(&id, 0));
    const auto count = static_cast<int32_t>(Asset_GetSize(mapping) / sizeof(CharacterInfoMapping));
    LoadedDialogActor* actor = nullptr;
    for (int32_t i = 0; i < count; ++i)
    {
        if (DialogCharacter_IndexFromName(mapping[i].characterName) == kCharacterBoggy)
        {
            actor = LoadedDialogActor_Create(&mapping[i].dialogActor);
            break;
        }
    }
    Asset_Release(mapping);
    if (!actor)
        return;
    if (Entity* const entity = FindWorldEntry(scene->app->activeWorld, kBoggyEntryId))
    {
        FrameEntity(&scene->camera, entity, actor);
        scene->needsFraming = 0;
    }
    Release(actor);
}

// 0x825CEA60. Once, frames the world entry with the scene's dialog actor asset.
void CommonShop_FrameShopkeeper(UIScene* base)
{
    auto* const scene = static_cast<CommonShop*>(base);
    if (!scene->needsFraming)
        return;
    LoadedDialogActor* const actor = LoadedDialogActor_Create(&scene->shopkeeperDialogActor);
    if (!actor)
        return;
    if (Entity* const entity = FindWorldEntry(scene->app->activeWorld, scene->shopkeeperType))
    {
        FrameEntity(&scene->camera, entity, actor);
        scene->needsFraming = 0;
    }
    Release(actor);
}

// 0x82546478
LoadedDialogActor* LoadedDialogActor_CreateForObjectType(int32_t type)
{
    AssetId id = 0;
    NamedAssets_Find("character_info_mapping", &id);
    auto* const mapping = static_cast<CharacterInfoMapping*>(Asset_Get(&id, 0));
    const auto count = static_cast<int32_t>(Asset_GetSize(mapping) / sizeof(CharacterInfoMapping));
    LoadedDialogActor* actor = nullptr;
    for (int32_t i = 0; i < count; ++i)
    {
        if (ObjType_FindByName(mapping[i].objectTypeName) == type)
        {
            actor = LoadedDialogActor_Create(&mapping[i].dialogActor);
            break;
        }
    }
    Asset_Release(mapping);
    return actor;
}
