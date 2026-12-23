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
constexpr uint32_t kPropertyEntity = 0x201E;      // a body's property holding its game entity
constexpr uint32_t kGraphFlag8000000 = 0x08000000;
constexpr uint32_t kGraphFlag10000000 = 0x10000000;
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

const DialogActorAsset* AssetOf(const Dialog_100_00* actor)
{
    return static_cast<const DialogActorAsset*>(actor->asset);
}

void Release(Dialog_100_00* actor)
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

void PushOnce(InlineArray* array, Entity* entity)
{
    for (Entity* const* it = InlineArray_Begin<Entity*>(*array); it < InlineArray_End<Entity*>(*array); ++it)
    {
        if (*it == entity)
            return;
    }
    PushEntity(array, entity);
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
void FrameEntity(Camera* camera, Entity* entity, const Dialog_100_00* actor)
{
    Vec4 eye{};
    Vec4 target{};
    float size = 0.0f;
    if (WorldHook7_shared_82546930(entity, actor, &eye, &target, &size, 0, 0.0f))
        WorldHook7_shared_82546FE0(nullptr, camera, &eye, &target, size);
}
} // namespace

// 0x823E9610. Counts the asset's talk anims per set, keeping each set's first.
Dialog_100_00* WorldHook7_util_823E9610(const AssetId* id)
{
    auto* const actor = static_cast<Dialog_100_00*>(Mem_Alloc(sizeof(Dialog_100_00)));
    actor->referenceCount = 1;
    for (int i = 0; i < 4; ++i)
    {
        actor->talkAnims[i] = nullptr;
        actor->talkAnimCounts[i] = 0;
    }
    actor->asset = Asset_Get(id, 1);
    const uint32_t size = Asset_GetSize(actor->asset);
    const DialogActorAsset* const asset = AssetOf(actor);
    const Dialog_100_00_04* const anims = asset->talkAnims;
    const auto count = static_cast<int32_t>((size - offsetof(DialogActorAsset, talkAnims)) / sizeof(Dialog_100_00_04));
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
int32_t Class8215F948_util(const char* name)
{
    for (int32_t i = 0; i < 33; ++i)
    {
        if (std::strcmp(name, kCharacterIds[i]) == 0)
            return i;
    }
    return 33;
}

// 0x82546E70. The Xbox fills w from a constant register; it's left 0 here, as the turn drops it.
Vec4 WorldHook7_shared_82546E70(const Dialog_100_00* actor, Entity* entity)
{
    const DialogActorAsset* const asset = AssetOf(actor);
    Vec4 point{asset->lookAtPoint[0], asset->lookAtPoint[1], asset->lookAtPoint[2], 0.0f};
    if (!entity)
        return point;
    if (Common_util_822179F0(entity))
        point.y *= asset->parentedHeightScale;
    return Add(Quat_Rotate(entity->rotation, point), entity->position);
}

// 0x82546930. The Xbox takes the scale's reciprocal estimate to undo it on the forward axis.
bool WorldHook7_shared_82546930(Entity* entity, const Dialog_100_00* actor, Vec4* eye, Vec4* target, float* size,
                                int32_t half, float extra)
{
    if (!entity)
        return false;
    *target = WorldHook7_shared_82546E70(actor, entity);
    float distance = entity->capsuleRadius * entity->scaleZ * entity->modelScale * 4.0f;
    *size = distance;
    if (half)
        distance *= 0.5f;
    distance += extra;
    const float scale = entity->scaleZ * entity->modelScale;
    const Vec4 forward = Scale(entity->transform.r[2], 1.0f / scale);
    *eye = Add(Scale(forward, distance), *target);
    WorldHook7_shared_helper(entity, eye, target);
    return true;
}

// 0x82547168
void WorldHook7_shared_helper(Entity* entity, Vec4* eye, const Vec4* target)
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
        WorldQuery* const entry = Common_util_8223A330(world->queries);
        Vec4 to = *eye;
        PushEntity(&entry->ignored, entity);
        entry->collisionLayers = kLayers;
        const bool blocked = Common_util_82394E98(entry, target, &to, kCastRadius, kMask, 0, 1, 1) != 0;
        ReleaseQuery(entry);
        if (!blocked)
            return;
        if (i == 3)
            *eye = start;
        else
            *eye = Add(WorldHook7_util(Sub(start, *target), kTurns[i] * kDegreesToRadians), *target);
    }
}

// 0x82546FE0. depthOfField[2] and [3] sit half the size, at least 2.5, either side of the target's distance; [2] stays
// at least 0.5 and [3] at least 5.
void WorldHook7_shared_82546FE0(Dialog* dialog, Camera* camera, const Vec4* eye, const Vec4* target, float size)
{
    constexpr float kMinSize = 5.0f; // flt_82104B08
    camera->position = *eye;
    const float half = (size - kMinSize >= 0.0f ? size : kMinSize) * 0.5f;
    const float distance = Length3(Sub(*eye, *target));
    WorldHook7_util_822BD840(camera, target);

    uint32_t flags = camera->flags;
    if (dialog)
    {
        GameWorld* const world = dialog->world;
        if (!world)
            return;
        Vec4 position = camera->position;
        float height = 0.0f;
        if (world->water && Common_util_8221D328(world->water, &position.x, &height, nullptr, 0) &&
            !(position.y >= height))
        {
            camera->flags = (flags & ~(kCameraFlag10 | kCameraFlagUnderwater)) | kCameraFlagUnderwater;
            return;
        }
        flags = (flags & ~(kCameraFlag10 | kCameraFlagUnderwater)) | kCameraFlag10;
    }
    else
    {
        flags |= kCameraFlag10;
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

// 0x82546BD0. Each cast takes the first record of each result: a body's entity goes on hiddenBodyEntities unless its
// flags keep it, other entities on hiddenEntities unless they belong to the pair or are already counted.
bool WorldHook7_shared_82546BD0(Dialog* dialog, const Dialog_100_00* actor, Entity* entity, Entity* other,
                                const Vec4* eye)
{
    constexpr uint32_t kLayers = 142;
    constexpr uint32_t kMask = 4;
    GameWorld* const world = entity->world;
    if (!world || !dialog)
        return false;
    WorldQuery* const entry = Common_util_8223A330(world->queries);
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
        Vec4 to = WorldHook7_shared_82546E70(actor, target);
        Common_util_82394E98(entry, eye, &to, kCastRadius, kMask, 0, 0, 0);
        if (entry->resultCount == 0)
            Common_util_82394E98(entry, eye, &to, kCastRadius, kMask, 0, 0, 0);
        const int32_t count = entry->resultCount;
        for (int32_t i = 0; i < count; ++i)
        {
            const auto* const record = reinterpret_cast<const CastHit*>(entry->results[i].hits->begin);
            Entity* const owner =
                record->body ? static_cast<Entity*>(HavokEntity_PropertyPointer(record->body, kPropertyEntity))
                              : nullptr;
            if (owner)
            {
                if (!owner->unkE4)
                    continue;
                const uint32_t flags = owner->unkE4->flags;
                if ((flags & kGraphFlag10000000) || (flags & kGraphFlag8000000))
                    continue;
                PushOnce(&dialog->hiddenBodyEntities, owner);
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
void WorldHook7_shared(Dialog* dialog, Camera* camera, Entity* entity, const Dialog_100_00* actor, int32_t half,
                       float extra)
{
    Vec4 eye{};
    Vec4 target{};
    float size = 0.0f;
    if (!WorldHook7_shared_82546930(entity, actor, &eye, &target, &size, half, extra))
        return;
    WorldHook7_shared_82546FE0(dialog, camera, &eye, &target, size);
    if (dialog)
        WorldHook7_shared_82546BD0(dialog, actor, entity, nullptr, &eye);
}

// 0x82546508. The Xbox fills the offset's w from a constant register; it's left 0 here, as the turn drops it.
bool WorldHook7_helper_82546508(Entity* speaker, const Dialog_100_00* actor, Entity* other, Vec4* eye, Vec4* target,
                                float* size)
{
    constexpr float kAhead = 5.0f; // 0x82104AEC's eighth word
    if (!speaker)
        return false;
    const DialogActorAsset* const asset = AssetOf(actor);
    Vec4 offset{asset->cameraOffset[0], asset->cameraOffset[1], asset->cameraOffset[2], 0.0f};
    if (Common_util_822179F0(speaker))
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
    *eye = Add(position, WorldHook7_util(offset, yaw));
    return true;
}

// 0x82546A80
void WorldHook7_helper_82546A80(Dialog* dialog, Camera* camera, Entity* speaker, const Dialog_100_00* actor,
                                Entity* other)
{
    Vec4 eye{};
    Vec4 target{};
    float size = 0.0f;
    if (!WorldHook7_helper_82546508(speaker, actor, other, &eye, &target, &size))
        return;
    WorldHook7_shared_82546FE0(dialog, camera, &eye, &target, size);
    if (WorldHook7_shared_82546BD0(dialog, actor, speaker, other, &eye))
        WorldHook7_shared(dialog, camera, speaker, actor, 1, 0.0f);
}

// 0x825466E8. Without the other entity the Xbox turns a constant register's vector by the speaker's yaw; +z, its
// facing, is taken here.
bool WorldHook7_helper_825466E8(Entity* speaker, Entity* other, Vec4* eye, Vec4* target, float* size, int32_t left,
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
        const float out = Length3(apart) / Common_util_821D66C8(kHalfView) + reach;
        const Vec4 flat{apart.x, 0.0f, apart.z, apart.w};
        const float flatLength = Length3(flat);
        direction = flatLength == 0.0f ? Vec4{} : Scale(flat, out / flatLength);
    }
    else
    {
        float angles[3];
        Common_util_82217FD0(speaker, angles);
        direction = Scale(WorldHook7_util(Vec4{0.0f, 0.0f, 1.0f, 0.0f}, angles[1]), reach + kAhead);
    }
    const float base = static_cast<float>(angle) * kDegreesToRadians;
    const float turn = left ? base + kQuarterTurn : base - kQuarterTurn;
    *eye = Add(WorldHook7_util(direction, turn), *target);
    *size = speaker->modelScale * speaker->capsuleRadius * speaker->scaleZ;
    return true;
}

// 0x823ED3C8. Adds the queue's camera for the dialog first, then frames a waiting line by its cameraFraming.
void WorldHook7_helper_823ED3C8(DialogLine* line, Dialog* dialog)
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
    const Dialog_100_00* const speakerActor = dialog->actors[line->speakerSlot].loadedActor;
    const Dialog_100_00* const otherActor = dialog->actors[line->listenerSlot].loadedActor;
    switch (line->cameraFraming)
    {
    case 0:
        WorldHook7_helper_82546A80(dialog, camera, line->speaker, speakerActor, line->listener);
        break;
    case 1:
        WorldHook7_helper_82546A80(dialog, camera, line->listener, otherActor, line->speaker);
        break;
    case 2:
        WorldHook7_shared(dialog, camera, line->speaker, speakerActor, 0, line->cameraDistance);
        break;
    case 3:
        WorldHook7_shared(dialog, camera, line->listener, otherActor, 0, line->cameraDistance);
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
        if (!WorldHook7_helper_825466E8(speaker, other, &eye, &target, &size, line->cameraFraming == 4, line->cameraDistance,
                                        line->cameraAngle))
            return;
        WorldHook7_shared_82546FE0(dialog, camera, &eye, &target, size);
        if (WorldHook7_shared_82546BD0(dialog, speakerActor, speaker, other, &eye))
            WorldHook7_shared(dialog, camera, speaker, speakerActor, 1, 0.0f);
        break;
    }
    default:
        break;
    }
}

// 0x825CC878. Once, frames Boggy's world entry with his dialog actor asset.
void WorldHook7_helper_825CC878(UIScene* base)
{
    auto* const scene = static_cast<BoggysGym*>(base);
    if (!scene->needsFraming)
        return;
    AssetId id = 0;
    NamedAssets_Find("character_info_mapping", &id);
    auto* const mapping = static_cast<CharacterInfoMapping*>(Asset_Get(&id, 0));
    const auto count = static_cast<int32_t>(Asset_GetSize(mapping) / sizeof(CharacterInfoMapping));
    Dialog_100_00* actor = nullptr;
    for (int32_t i = 0; i < count; ++i)
    {
        if (Class8215F948_util(mapping[i].characterName) == kCharacterBoggy)
        {
            actor = WorldHook7_util_823E9610(&mapping[i].dialogActor);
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
void WorldHook7_helper_825CEA60(UIScene* base)
{
    auto* const scene = static_cast<CommonShop*>(base);
    if (!scene->needsFraming)
        return;
    Dialog_100_00* const actor = WorldHook7_util_823E9610(&scene->shopkeeperDialogActor);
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
Dialog_100_00* EntityAvatarShowDownTownLOGsPalace_util(int32_t type)
{
    AssetId id = 0;
    NamedAssets_Find("character_info_mapping", &id);
    auto* const mapping = static_cast<CharacterInfoMapping*>(Asset_Get(&id, 0));
    const auto count = static_cast<int32_t>(Asset_GetSize(mapping) / sizeof(CharacterInfoMapping));
    Dialog_100_00* actor = nullptr;
    for (int32_t i = 0; i < count; ++i)
    {
        if (ObjType_FindByName(mapping[i].objectTypeName) == type)
        {
            actor = WorldHook7_util_823E9610(&mapping[i].dialogActor);
            break;
        }
    }
    Asset_Release(mapping);
    return actor;
}
