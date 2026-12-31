#include "game/level_elements.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <set>
#include <utility>
#include <vector>

#include "core/array.h"
#include "core/asset_key.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/math.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/vector_constants.h"
#include "game/asset_handlers.h"
#include "game/audio_main.h"
#include "game/challenge_start.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/frontend.h"
#include "game/game_callback3.h"
#include "game/game_hooks.h"
#include "game/game_state.h"
#include "game/level_load.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/objects.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/r1_audio.h"
#include "game/rope_ends.h"
#include "game/session.h"
#include "game/sound_effects.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/world_groups.h"
#include "game/world_info.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"
#include "libraries/path_engine.h"

namespace
{
constexpr uint16_t kLevelElementLowIdMax = 10000;
constexpr uint8_t kAnyDatabase = 0xFF;
constexpr int32_t kAvatarType = 2;
constexpr int32_t kPropsType = 13;
constexpr int32_t kEntitySceneControlFxType = 34;
constexpr int32_t kLocalPlayerSlots = 2;
constexpr float kPi = 3.14159274f;     // 0x82109804
constexpr float kHalfPi = 1.57079637f; // 0x82109808

// 0x824E3AD0 hands back its first argument, the element; nothing reads it.
void RunNothing(LevelElement*, GameWorld*, uint32_t)
{
}

// 0x826B9BD0
bool AlwaysApplies(LevelElement*)
{
    return true;
}

void SetType(uint32_t type, decltype(LevelElementType::run) run, decltype(LevelElementType::applies) applies = nullptr,
             decltype(LevelElementType::isMet) isMet = nullptr, decltype(LevelElementType::value) value = nullptr)
{
    g_levelElementTypes[type] = {run, applies, isMet, value};
}

// The inlined XMLoadFloat3 with w set to 1.
Vec4 LoadPoint(const float* p)
{
    return Vec4{p[0], p[1], p[2], 1.0f};
}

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

// The game's inlined random number: an LCG step, its low 23 bits as a float in [0, 1).
float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    const uint32_t bits = (g_randomSeed & 0x7FFFFF) | 0x3F800000;
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value - 1.0f;
}

// One byte of a colour as XMLoadColor's unpack and scale make it.
float ColorChannel(uint32_t color, uint32_t shift)
{
    const uint32_t bits = 0x3F800000 | ((color >> shift) & 0xFF);
    float unpacked;
    std::memcpy(&unpacked, &bits, sizeof(unpacked));
    return unpacked * 32896.5f + -32896.5f;
}

// Inlined at each use: an AssetKey for the id, looked up in every database.
bool AssetExists(AssetId id)
{
    AssetKey key(id);
    return FileManager_Contains(&key, kAnyDatabase);
}

LevelElementLists* Elements(GameWorld* world)
{
    return world->elementLists;
}

// Inlined at each use: makes the object a params copy names, then frees the copy.
Object* CreateFromParams(ObjCreateParams* params)
{
    return Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
}

// The params World_SpawnObjectFromAsset fills past the avatar's.
struct SpawnedObjectParams : AvatarParams
{
    uint8_t unk1C0[0x10];
    uint32_t strategyAsset; // 0x1D0
    uint32_t mindAsset;     // 0x1D4
};
} // namespace

// 0x823A2E48. The Xbox looks the element up three times and reads address 0xC when it's missing; the port does so once.
Object* World_SpawnObjectFromAsset(GameWorld* world, const Vec4* position, const float* angles, float scale,
                                   const uint32_t* asset, const uint32_t* mindAsset, const uint32_t* strategyAsset, int32_t tag,
                                   uint16_t elementId, uint32_t gameRef, uint32_t staysAfterGame, uint32_t typeBits)
{
    if (!*asset)
        return nullptr;
    auto* const params = static_cast<SpawnedObjectParams*>(Asset_AllocCopy(asset));
    if (!params)
        return nullptr;
    if (scale > 0.0f)
    {
        params->anglesAndScale[3] = scale * params->anglesAndScale[3];
        params->modelScale = params->modelScale * scale;
    }
    params->position[0] = position->x;
    params->position[1] = position->y;
    params->position[2] = position->z;
    params->anglesAndScale[0] = angles[0];
    params->anglesAndScale[1] = angles[1];
    params->anglesAndScale[2] = angles[2];
    params->worldAddress = Caff_Address(world);
    const LevelElement* const element = elementId ? LevelElements_FindById(Elements(world), elementId) : nullptr;
    params->elementId = elementId;
    params->linkedElementId = element ? element->linkedElementId : 0;
    params->gameRef = element ? element->gameRef : gameRef;
    params->staysAfterGame = element ? element->staysAfterGame : staysAfterGame;
    if (tag)
        ObjCreateParams_SetTag(params, tag);
    if (typeBits)
        params->typeBits = typeBits;
    if (mindAsset)
        params->mindAsset = *mindAsset;
    if (strategyAsset)
        params->strategyAsset = *strategyAsset;
    Object* const object = CreateFromParams(params);
    Mem_Free(params);
    return object;
}

// 0x823A2FF8
Object* World_SpawnObjectFromAssetUnscaled(GameWorld* world, const Vec4* position, const float* angles,
                                           const uint32_t* asset, const uint32_t* mindAsset, const uint32_t* strategyAsset,
                                           uint32_t gameRef, uint32_t staysAfterGame, uint32_t typeBits)
{
    return World_SpawnObjectFromAsset(world, position, angles, -1.0f, asset, mindAsset, strategyAsset, 0, 0, gameRef, staysAfterGame, typeBits);
}

namespace
{
// The ids HudIndicators_FindTypeByName looks names up in; 170 and 171 belong to one player each.
constexpr int32_t kIndicatorPlayer1Only = 170;
constexpr int32_t kIndicatorPlayer2Only = 171;

// Element fields from 0x34; each type's own layout.

// Type 5.
struct LevelElementAvatar : LevelElement
{
    AssetId modelId;           // 0x34
    AssetId animationId;       // 0x38
    AssetId animationEventsId; // 0x3C
    uint8_t unk40[4];
    int32_t unk44;         // 0x44
    int32_t placesByBase;  // 0x48
    char indicatorName[1]; // 0x4C, a HUD indicator name
};

// Type 6: an actor spawn, sent a drone action toward its linkedElementId element; points chained from there follow it.
struct LevelElementActor : LevelElement
{
    int32_t placesByBase;       // 0x34
    AssetId actorAsset;         // 0x38, the actor
    AssetId randomActorAssets;  // 0x3C, an id list a random actor is picked from instead
    AssetId strategyAsset;      // 0x40, none when zero
    char objectTypeName[0x40];  // 0x44, an object type name
    char droneActionName[0x40]; // 0x84, the drone action's name
    uint32_t droneIdleKind;     // 0xC4, the actor's droneKind
    uint32_t searchShapeId;     // 0xC8, the actor's wantedShapeId
    uint8_t unkCC[4];
    uint8_t droneEffects[0x1C]; // 0xD0, the actor's spawnEffects
    char indicatorName[1];      // 0xEC, a HUD indicator name
};

// The drone action names at 0x82D9D9D8, by their index.
const char* const kDroneActionNames[] = {
    "actorDroneAction_Null", "actorDroneAction_WalkToDest", "actorDroneAction_Burst",
    "actorDroneAction_BurstFromWall", "actorDroneAction_BurstFromFloor", "actorDroneAction_Generating",
    "actorDroneAction_StandNervously", "actorDroneAction_WalkToDestThenTaunt", "actorDroneAction_Eat",
    "actorDroneAction_Dance", "actorDroneAction_RestartFromFaint", "actorDroneAction_Nothing",
    "actorDroneAction_NothingInvulnerable", "actorDroneAction_WalkToDestThenDelete", "actorDroneAction_Appear",
    "actorDroneAction_Disappear", "actorDroneAction_Celebrate", "actorDroneAction_Worry",
    "actorDroneAction_BurstFromCeiling", "actorDroneAction_WalkToDestNoDecel", "actorDroneAction_CelebrateLoop",
    "actorDroneAction_TurnToFaceDest", "actorDroneAction_DialogConversation",
};
static_assert(std::size(kDroneActionNames) == 23);

// Type 8; type 13, a box, uses it too.
struct LevelElementShape : LevelElement
{
    AssetId shapeFlags;       // 0x34
    float radiusOrHalfWidth;  // 0x38
    float heightOrHalfHeight; // 0x3C
    float halfDepth;          // 0x40
    char objectTypeName[0x40]; // 0x44, an object type name
    uint8_t shapeId;            // 0x84
    uint8_t cameraMode;         // 0x85
    uint8_t cameraDistanceKind; // 0x86
    uint8_t unk87;              // 0x87
    uint8_t unk88;              // 0x88
    uint8_t unk89;              // 0x89
    uint16_t amount; // 0x8A
};

// Type 9.
struct LevelElementSceneControlFx : LevelElement
{
    uint32_t effect;           // 0x34
    float spread;              // 0x38
    uint32_t emitterCount;     // 0x3C
    float playAndRestTimes[4]; // 0x40
    float ratesAndRunAhead[3]; // 0x50
};

// Type 14.
struct LevelElementObject : LevelElement
{
    AssetId objectAsset;   // 0x34
    int32_t placesByBase;  // 0x38
    char indicatorName[1]; // 0x3C, a HUD indicator name
};

// Type 15.
struct LevelElementTargetCylinder : LevelElement
{
    float height; // 0x34
    float radius; // 0x38
};

// Type 18.
struct LevelElementCollectable : LevelElement
{
    AssetId objectAsset;    // 0x34
    uint32_t collectableId; // 0x38
};

// Type 24.
struct LevelElementProp : LevelElement
{
    AssetId propAsset;       // 0x34
    uint32_t leftoverAsset;  // 0x38
    uint8_t looseBlockCount; // 0x3C
    uint8_t unk3D[3];
    float destroyedStayTime; // 0x40
    uint32_t leftoverCount;  // 0x44
    char indicatorName[1];   // 0x48, a HUD indicator name
};

// Type 25.
struct LevelElementCollectableArc : LevelElement
{
    uint8_t unk34[4];
    float radius; // 0x38, the radius the objects are spread over
    uint8_t unk3C[0xC];
    AssetId objectAssets; // 0x48, a list of object assets
};

// Type 28.
struct LevelElementPortal : LevelElement
{
    float unk34;              // 0x34, not read
    float unk38;              // 0x38, not read
    AssetId portalAsset;      // 0x3C
    uint32_t level;           // 0x40
    uint32_t openingCutscene; // 0x44
    char gameFlagName[0x40]; // 0x48
    uint32_t requiredJiggies; // 0x88
    uint32_t unk8C;           // 0x8C
    char indicatorName[0x40]; // 0x90
};

// Type 33.
struct LevelElementBoltHead : LevelElement
{
    AssetId boltHeadAsset;    // 0x34
    char indicatorName[0x40]; // 0x38
    uint8_t boltHeadId;       // 0x78
    uint8_t unk79[3];
    float waitTime; // 0x7C
};

// Type 34.
struct LevelElementIndicator : LevelElement
{
    char indicatorName[0x40]; // 0x34, a HUD indicator name
    AssetId hologramModel;    // 0x74, the hologram model
};

// Type 35.
struct LevelElementWeightSwitch : LevelElement
{
    AssetId switchAsset; // 0x34
    uint8_t switchId;    // 0x38
    uint8_t unk39[3];
    float requiredWeight; // 0x3C
};

// Type 36: an object that waits on game state flags, put back where a pending task left it.
struct LevelElementComponentCrate : LevelElement
{
    AssetId crateAsset;        // 0x34, its params
    uint32_t unk38;            // 0x38, the params' unk1C0 when set
    char unlockFlagName[0x40]; // 0x3C, a flag: nothing is made once it is set
    char neededFlagName[0x40]; // 0x7C, a flag that has to be set first
    int32_t modelVariation;    // 0xBC, without usesTint: up to 2 the object's value 15 is it plus 1, else 16 is 1
    uint8_t usesTint;          // 0xC0, the params' tintIndex is this one's and the object gets values 15 and 16
    uint8_t tintIndex;         // 0xC1
    uint8_t setsModelValue17;  // 0xC2, value 17 too
    uint8_t unkC3;
    char indicatorName[0x40];     // 0xC4, a HUD indicator name
    AssetId riderAsset;           // 0x104, a second object's params
    char riderLeftFlagName[0x40]; // 0x108, a flag: no second object once it is set
};

// The params of the object LevelElementComponentCrate, type 36, makes.
struct LevelElementComponentCrateParams : AvatarParams
{
    uint32_t unk1C0;           // 0x1C0
    char unlockFlagName[0x40]; // 0x1C4, the element's when that flag exists
};

// The params of type 36's second object.
struct LevelElementComponentCrateRiderParams : AvatarParams
{
    uint8_t unk1C0[0x10];
    uint32_t leftFlag; // 0x1D0, the element's riderLeftFlagName flag
    uint32_t seat;     // 0x1D4, the first object, as a 32-bit address
};

// Type 37.
struct LevelElementWarpPad : LevelElement
{
    AssetId objectAsset; // 0x34
    uint32_t padId;      // 0x38
    uint32_t unk3C;      // 0x3C
};

// Type 38.
struct LevelElementDialogEvent : LevelElement
{
    uint32_t dialogAsset; // 0x34
    float hearingRange;   // 0x38
    float lifeTime;       // 0x3C
    float interval;       // 0x40
};

// Type 39.
struct LevelElementEnclosedAreaBox : LevelElement
{
    uint8_t areaId;      // 0x34, the group the box joins
    uint8_t surfaceKind; // 0x35
    uint8_t unk36[2];
    float halfSize[3]; // 0x38, the box's half size
};

// Type 40.
struct LevelElementTightrope : LevelElement
{
    uint32_t hasNoTube;  // 0x34, set for a capsule without a tube
    AssetId tubeTexture; // 0x38, the tube's texture
};

// Type 41.
struct LevelElementCylinderVolume : LevelElement
{
    uint8_t unk34; // 0x34
    uint8_t unk35[3];
    uint32_t kindBits; // 0x38
    float radius;      // 0x3C, a radius
    float height;      // 0x40, a height
};

// Type 42.
struct LevelElementJinjoHouse : LevelElement
{
    uint32_t houseColor; // 0x34, a colour, red in the top byte
    char tagName[0x40];  // 0x38
};

// Type 43.
struct LevelElementJinjoLockup : LevelElement
{
    char tagName[0x40];    // 0x34
    uint32_t lockupDialog; // 0x74
};

// Type 44.
struct LevelElementTaggedObject : LevelElement
{
    AssetId objectAsset; // 0x34
    char tagName[0x40];  // 0x38
};

// Type 11.
struct LevelElementTownsfolkSpot : LevelElement
{
    uint32_t kind;     // 0x34, the entry's kind
    float width;       // 0x38, its width
    float depth;       // 0x3C, its depth
    uint32_t unk40;    // 0x40
    uint32_t maxUsers; // 0x44
};

struct LevelElement45 : LevelElement
{
    AssetId objectAsset; // 0x34
    uint8_t unk38[4];
    uint32_t unk3C; // 0x3C
};

// Type 47.
struct LevelElementFillerRegion : LevelElement
{
    uint32_t dialogIndex;        // 0x34
    float width;           // 0x38
    float depth;           // 0x3C
    float height;          // 0x40
    float fillMargin;      // 0x44
    float spotMargin;      // 0x48
    uint32_t maxPlaced;    // 0x4C
    uint32_t objectAssets; // 0x50
};

// Type 48.
struct LevelElementCourseAvatar : LevelElement
{
    AssetId objectAsset;  // 0x34
    int32_t modelVariant; // 0x38
    int32_t checkpointBits;   // 0x3C, the checkpoints it's there from; the course makes it if any is set
};

// Type 49.
struct LevelElementChanceObject : LevelElement
{
    AssetId objectAsset;         // 0x34
    float placeChance;           // 0x38, the chance to make the object here instead of at linkedElementId's element
    int32_t needsAffordableItem; // 0x3C, only made while JollyShop_HasAffordableItem holds
};

// Type 50.
struct LevelElementNavigationLink : LevelElement
{
    int32_t linksOnward; // 0x34, set to link from this side
    uint32_t linkKind;   // 0x38, the link's kind
    float linkPenalty;   // 0x3C, its penalty, in metres
};

// Params of the classes the elements make, beyond the avatar's; here type 24's.
struct LevelElementPropParams : AvatarParams
{
    uint8_t unk1C0[0xB0];
    float destroyedStayTime; // 0x270
    uint8_t leftoverCount;   // 0x274
    uint8_t leftoverKind;    // 0x275
    uint8_t looseBlockCount; // 0x276
    uint8_t unk277[1];
    uint32_t leftoverAsset; // 0x278
};

// Type 28's.
struct LevelElementPortalParams : AvatarParams
{
    uint32_t level;           // 0x1C0
    uint32_t openingCutscene; // 0x1C4
    char gameFlagName[0x40]; // 0x1C8
    uint32_t requiredJiggies; // 0x208
    uint32_t unk20C;          // 0x20C
    char indicatorName[0x40]; // 0x210
};

// Type 33's.
struct LevelElementBoltHeadParams : AvatarParams
{
    uint8_t unk1C0[4];
    uint8_t boltHeadId;       // 0x1C4
    char indicatorName[0x40]; // 0x1C5
    uint8_t unk205[3];
    float waitTime; // 0x208
};

// Type 35's.
struct LevelElementWeightSwitchParams : AvatarParams
{
    int32_t requiredWeight; // 0x1C0
    uint8_t switchId;       // 0x1C4
};

// Type 37's.
struct LevelElementWarpPadParams : AvatarParams
{
    uint32_t padId; // 0x1C0
    uint32_t unk1C4; // 0x1C4
};

// Type 43's.
struct LevelElementJinjoLockupParams : AvatarParams
{
    uint8_t unk1C0[0x40];
    uint32_t lockupDialog; // 0x200
};

struct Element45Params : AvatarParams
{
    uint8_t unk1C0[0x13C];
    uint32_t unk2FC; // 0x2FC
};

// entitySceneControlFx's 232-byte params, which LevelElementSceneControlFx_Run builds whole.
struct EntitySceneControlFxParams : ObjCreateParams
{
    uint8_t unk98[0xC];
    float positionAndAngles[6]; // 0xA4, the element's position and angles
    float scale;                // 0xBC
    float spread;               // 0xC0
    uint32_t emitterCount;      // 0xC4
    uint32_t effect;            // 0xC8
    float playAndRestTimes[4];  // 0xCC
    float ratesAndRunAhead[3];  // 0xDC
};
static_assert(sizeof(EntitySceneControlFxParams) == 0xE8);

// What LevelElementTargetCylinder_Run hands TargetBox_Create.
using Element15Shape = TargetShape; // kind 4, unk04 0x40, unk08 1
} // namespace

// 0x82D99C28. The .data entries; LevelElements_RegisterGameTypes fills in the rest.
LevelElementType g_levelElementTypes[kLevelElementTypeCount] = {
    {}, {}, {}, {}, {},
    {LevelElementAvatar_Run},  // 5
    {LevelElementActor_Run},  // 6
    {LevelElementSound_Run},  // 7
    {LevelElementShape_Run},  // 8
    {LevelElementSceneControlFx_Run},  // 9
    {}, {},
    {RunNothing},         // 12
    {LevelElementBoxShape_Run}, // 13
    {LevelElementObject_Run}, // 14
    {LevelElementTargetCylinder_Run}, // 15
    {}, {}, {}, {},
    {RunNothing}, // 20
    {}, {}, {}, {}, {}, {}, {}, {},
    {RunNothing},         // 29
    {LevelElementEffect_Run}, // 30
    {}, {}, {}, {}, {}, {}, {}, {}, {}, {},
    {LevelElementCylinderVolume_Run}, // 41
    {}, {}, {},
    {LevelElement45_Run}, // 45
    {}, {}, {},
    {LevelElementChanceObject_Run}, // 49
    {},
    {RunNothing}, // 51
};

// 0x824F1F38. Each type it sets gets all four slots, the unused ones null.
void LevelElements_RegisterGameTypes()
{
    SetType(4, LevelElementPlayerSpawn_Run, AlwaysApplies, LevelElementPlayerSpawn_IsMet, LevelElementPlayerSpawn_Value);
    SetType(11, LevelElementTownsfolkSpot_Run);
    SetType(18, LevelElementCollectable_Run);
    SetType(19, LevelElementPole_Run);
    SetType(21, LevelElementCompetitorSpawn_Run, LevelElementCompetitorSpawn_Applies, LevelElementCompetitorSpawn_IsMet, LevelElementCompetitorSpawn_Value);
    SetType(22, LevelElementCheckpoint_Run);
    SetType(23, LevelElementVehicleBlock_Run);
    SetType(24, LevelElementProp_Run);
    SetType(25, LevelElementCollectableArc_Run);
    SetType(27, LevelElementRope_Run);
    SetType(28, LevelElementPortal_Run);
    SetType(31, LevelElementPusher_Run);
    SetType(32, RunNothing);
    SetType(33, LevelElementBoltHead_Run);
    SetType(34, LevelElementIndicator_Run);
    SetType(35, LevelElementWeightSwitch_Run);
    SetType(36, LevelElementComponentCrate_Run);
    SetType(37, LevelElementWarpPad_Run);
    SetType(38, LevelElementDialogEvent_Run);
    SetType(39, LevelElementEnclosedAreaBox_Run);
    SetType(40, LevelElementTightrope_Run);
    SetType(41, LevelElementCylinderVolume_Run);
    SetType(42, LevelElementJinjoHouse_Run);
    SetType(43, LevelElementJinjoLockup_Run);
    SetType(44, LevelElementTaggedObject_Run);
    SetType(45, LevelElement45_Run);
    SetType(46, nullptr);
    SetType(47, LevelElementFillerRegion_Run);
    SetType(48, LevelElementCourseAvatar_Run);
    SetType(50, LevelElementNavigationLink_Run);
}

// 0x82393330. A linear search of the block the id's range lives in.
LevelElement* LevelElements_FindById(const LevelElementLists* lists, uint16_t id)
{
    LevelElementList* list = id <= kLevelElementLowIdMax ? lists->lowIds : lists->highIds;
    if (!list || !list->count)
        return nullptr;

    LevelElement* element = list->First();
    for (uint32_t i = 0; i < list->count; ++i)
    {
        if (element->id == id)
            return element;
        element = reinterpret_cast<LevelElement*>(reinterpret_cast<uint8_t*>(element) + element->size);
    }
    return nullptr;
}

// 0x82366440. The Xbox passes the element from its type field on.
void AvatarParams_SetFromElement(AvatarParams* params, const LevelElement* element, GameWorld* world)
{
    params->position[0] = element->position[0];
    params->position[1] = element->position[1];
    params->position[2] = element->position[2];
    params->anglesAndScale[0] = element->anglesAndScale[0];
    params->anglesAndScale[1] = element->anglesAndScale[1];
    params->anglesAndScale[2] = element->anglesAndScale[2];
    params->anglesAndScale[3] = element->anglesAndScale[3];
    params->worldAddress = Caff_Address(world);
    params->elementId = element->id;
    params->linkedElementId = element->linkedElementId;
    params->gameRef = element->gameRef;
    params->staysAfterGame = element->staysAfterGame;
    if (element->typeBits)
        params->typeBits = element->typeBits;
}

// 0x82364AA0. The value of the first element on the list whose type applies, or -1.
int32_t LevelElementGroup_GetAppliedValue(GameWorld* world, LevelElement* element)
{
    const auto* ids = reinterpret_cast<const Array*>(Caff_Pointer(static_cast<LevelElementGroup*>(element)->memberIds));
    for (const uint8_t* entry = ids->begin; entry < ids->end; entry += sizeof(uint16_t))
    {
        LevelElement* other = LevelElements_FindById(Elements(world), *reinterpret_cast<const uint16_t*>(entry));
        const LevelElementType& type = g_levelElementTypes[other->type];
        if (type.applies && type.applies(other))
            return type.value ? type.value(other) : -1;
    }
    return -1;
}

// 0x823936E0. The element's position with w from v77, zero; the zero vector when there's no element.
bool LevelElements_GetPosition(const LevelElementLists* lists, uint16_t id, Vec4* out)
{
    const LevelElement* const element = LevelElements_FindById(lists, id);
    if (!element)
    {
        *out = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        return false;
    }
    *out = Vec4{element->position[0], element->position[1], element->position[2], 0.0f};
    return true;
}

// 0x82393740. The element's three angles, zero when there's no element.
LevelElement* LevelElements_GetAngles(const LevelElementLists* lists, uint16_t id, float* out)
{
    LevelElement* const element = LevelElements_FindById(lists, id);
    for (int32_t i = 0; i < 3; ++i)
        out[i] = element ? element->anglesAndScale[i] : 0.0f;
    return element;
}

// 0x82364B60. Whether every element on the list whose type applies is met.
bool LevelElementGroup_AreMembersMet(GameWorld* world, LevelElement* element)
{
    const auto* ids = reinterpret_cast<const Array*>(Caff_Pointer(static_cast<LevelElementGroup*>(element)->memberIds));
    bool met = true;
    for (const uint8_t* entry = ids->begin; entry < ids->end; entry += sizeof(uint16_t))
    {
        LevelElement* other = LevelElements_FindById(Elements(world), *reinterpret_cast<const uint16_t*>(entry));
        const LevelElementType& type = g_levelElementTypes[other->type];
        if (type.applies && type.applies(other))
            met = met && type.isMet && type.isMet(other);
    }
    return met;
}

uint8_t g_runsDeferredElements;                        // 0x82E198D1
std::vector<uint16_t> g_deferredElementIds;            // 0x82E1BCF0
std::map<uint32_t, int32_t> g_deferredRunObjectCounts; // 0x82E1BD08
uint32_t g_deferredRun;                                // 0x82E19948

// 0x8236AA08. Runs the deferred elements in order, numbering the runs from 1; a run whose number already has
// objects (made by the remote side) is skipped and its number passed.
void LevelElements_RunDeferred(GameWorld* world)
{
    g_deferredRun = 1;
    uint32_t run = 1;
    for (size_t i = 0; i < g_deferredElementIds.size(); ++i)
    {
        if (g_deferredRunObjectCounts.find(run) == g_deferredRunObjectCounts.end())
        {
            LevelElementType_bool(LevelElements_FindById(Elements(world), g_deferredElementIds[i]), world, 0);
            run = g_deferredRun;
        }
        else
        {
            run = ++g_deferredRun;
        }
    }
}

// 0x823662D0. Whether an element may run online: its groupElementId element's list must be met; without one, ids are
// deferred while g_lobby's DefersLevelElements holds.
bool LevelElement_CanRunOnline(LevelElement* element, GameWorld* world)
{
    if (!element->isNetworked)
        return true;
    if (element->needsLonePlayer && g_slaveParty->netObjects->objectsByClass.at(1).size() > 1)
        return false;
    if (element->groupElementId)
        return LevelElementGroup_AreMembersMet(world, LevelElements_FindById(Elements(world), element->groupElementId));
    if (!g_runsDeferredElements && g_lobby && g_lobby->DefersLevelElements())
    {
        g_deferredElementIds.push_back(element->id);
        return false;
    }
    return SlaveParty_IsHosting();
}

// 0x82366258. Runs the element's type unless LevelElement_CanRunOnline holds it back online.
// The Xbox hands back r3 as the run leaves it; the port says whether it ran.
bool LevelElementType_bool(LevelElement* element, GameWorld* world, uint32_t onRequest)
{
    if (g_isOnline && !LevelElement_CanRunOnline(element, world))
        return false;
    if (const auto run = g_levelElementTypes[element->type].run)
        run(element, world, onRequest);
    return true;
}

namespace
{
// The types the ids over 10000 hold, offline and online.
constexpr uint16_t kOfflineTypes[] = {7, 8, 14, 18, 9, 30, 35, 6, 13, 5, 39, 33, 1, 22, 12, 41, 11, 40}; // 0x82104D7C
constexpr uint16_t kOnlineTypes[] = {8, 9, 30, 13, 39, 1, 51}; // 0x82104DA0

LevelElement* NextElement(LevelElement* element)
{
    return reinterpret_cast<LevelElement*>(reinterpret_cast<uint8_t*>(element) + element->size);
}

// The element after this one in the list, or null past its end.
LevelElement* NextInList(LevelElementList* list, LevelElement* element)
{
    LevelElement* const next = NextElement(element);
    const auto offset =
        static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(next) - reinterpret_cast<const uint8_t*>(list));
    return offset < list->size ? next : nullptr;
}

// World_RunElementLists's test: with a mask, an element in it (a staysAfterGame one only with all); without one, those
// with staysAfterGame or no gameRef. Then typeBits has none of the excluded bits and some of a given group mask.
bool RunsElement(const LevelElement* element, uint32_t mask, uint32_t groups, uint32_t excluded, bool all)
{
    if (mask)
    {
        if (!(element->gameRef & mask) || (element->staysAfterGame && !all))
            return false;
    }
    else if (!element->staysAfterGame && element->gameRef)
    {
        return false;
    }
    if (excluded && (element->gameRef & excluded))
        return false;
    return !groups || (element->typeBits & groups);
}

// The first element of the list of the type (0: any) that passes FindIdByType's mask test, or null.
LevelElement* FindFirstOfType(LevelElementList* list, uint16_t type, uint32_t mask, bool any)
{
    if (!list || !list->count)
        return nullptr;
    LevelElement* element = list->First();
    for (uint32_t i = 0; i < list->count; ++i, element = NextElement(element))
    {
        if (type && element->type != type)
            continue;
        const bool open = any ? !mask : !mask && (!element->gameRef || element->staysAfterGame);
        if (open || (element->gameRef & mask))
            return element;
    }
    return nullptr;
}
} // namespace

// 0x82393060. Runs the low elements that pass the test, type by type in g_soundEffectPriorities's order, then the high
// ones of the types the online or offline table lists; then makes and empties the slot's queued objects.
void World_RunElementLists(GameWorld* world, LevelElementList* low, LevelElementList* high, uint32_t mask,
                         uint32_t groups, uint32_t excluded, bool all)
{
    if (low)
    {
        for (const SoundEffectPriority& order : g_soundEffectPriorities)
        {
            for (LevelElement* element = low->count ? low->First() : nullptr; element;
                 element = NextInList(low, element))
            {
                if (element->type == order.elementType && RunsElement(element, mask, groups, excluded, all))
                    LevelElementType_bool(element, world, 0);
            }
        }
    }
    if (high)
    {
        for (LevelElement* element = high->count ? high->First() : nullptr; element;
             element = NextInList(high, element))
        {
            for (uint32_t i = 0; i < (g_isOnline ? std::size(kOnlineTypes) : std::size(kOfflineTypes)); ++i)
            {
                const uint16_t type = g_isOnline ? kOnlineTypes[i] : kOfflineTypes[i];
                if (element->type == type && RunsElement(element, mask, groups, excluded, all))
                    LevelElementType_bool(element, world, 0);
            }
        }
    }
    CollectableQueue* const queued = world->level->queuedCollectables;
    for (uint32_t i = 0; i < queued->entryCount; ++i)
    {
        QueuedCollectables& entry = queued->entries[i];
        if (auto* const params = Asset_AllocCopy(&entry.paramsId))
        {
            auto* const avatar = static_cast<AvatarParams*>(params);
            avatar->worldAddress = Caff_Address(queued->world);
            avatar->gameRef = entry.gameRef;
            avatar->staysAfterGame = entry.staysAfterGame;
            const uint32_t data = Caff_Address(entry.placements);
            std::memcpy(reinterpret_cast<uint8_t*>(params) + 0x1CC, &data, sizeof(data));
            Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
            Mem_Free(params);
        }
        Mem_Free(entry.placements);
        entry.placements = nullptr;
    }
    queued->entryCount = 0;
}

namespace
{
LevelElement* FindInList(LevelElementList* list, uint16_t id)
{
    LevelElement* element = list->First();
    for (uint32_t i = 0; i < list->count; ++i, element = NextElement(element))
    {
        if (element->id == id)
            return element;
    }
    return nullptr;
}

// Trades two elements' positions, angles and linkedElementId links.
void SwapPlacement(LevelElement* a, LevelElement* b)
{
    std::swap_ranges(a->position, a->position + 3, b->position);
    std::swap_ranges(a->anglesAndScale, a->anglesAndScale + 3, b->anglesAndScale);
    std::swap(a->linkedElementId, b->linkedElementId);
}
} // namespace

// 0x82364768. Every type 2 element gets a new array of the ids of those whose groupElementId names it.
LevelElementList* LevelElementList_AppendAsset(const AssetId* id, LevelElementList* list, int16_t idOffset)
{
    if (AssetExists(*id))
    {
        if (void* const asset = Asset_Get(id, 0))
        {
            for (auto* source = static_cast<LevelElement*>(asset); source->type; source = NextElement(source))
            {
                list = static_cast<LevelElementList*>(Mem_Realloc(list, source->size + list->size));
                auto* const copy = reinterpret_cast<LevelElement*>(reinterpret_cast<uint8_t*>(list) + list->size);
                std::memcpy(copy, source, source->size);
                copy->id = static_cast<uint16_t>(copy->id + idOffset);
                if (copy->linkedElementId)
                    copy->linkedElementId = static_cast<uint16_t>(copy->linkedElementId + idOffset);
                ++list->count;
                list->size += source->size;
            }
            Asset_Release(asset);
        }
    }

    LevelElement* element = list->First();
    for (uint32_t i = 0; i < list->count; ++i, element = NextElement(element))
    {
        if (element->type != 2)
            continue;
        auto* const withIds = static_cast<LevelElementGroup*>(element);
        Array* ids = Array_Create(sizeof(uint16_t), 2);
        withIds->anyMemberApplies = 0;
        withIds->unk3C = 0;
        LevelElement* other = list->First();
        for (uint32_t j = 0; j < list->count; ++j, other = NextElement(other))
        {
            if (other->groupElementId != element->id)
                continue;
            *static_cast<uint16_t*>(Array_Push(&ids)) = other->id;
            const auto applies = g_levelElementTypes[other->type].applies;
            if (applies && applies(other))
                withIds->anyMemberApplies = 1;
        }
        withIds->memberIds = Caff_Address(ids);
    }
    return list;
}

// 0x823649C0. A copy of the list; its type 2 elements get their own id arrays and lose their links.
LevelElementList* LevelElementList_Copy(LevelElementList* list)
{
    auto* const copy = static_cast<LevelElementList*>(Mem_Alloc(list->size));
    if (!copy)
        return nullptr;
    std::memcpy(copy, list, list->size);
    LevelElement* source = list->First();
    LevelElement* element = copy->First();
    for (uint32_t i = 0; i < copy->count; ++i, source = NextElement(source), element = NextElement(element))
    {
        if (source->type != 2)
            continue;
        // The Xbox copies the header over again here, keeping the id.
        auto* const from = static_cast<LevelElementGroup*>(source);
        auto* const to = static_cast<LevelElementGroup*>(element);
        to->linkedElementId = 0;
        to->groupElementId = 0;
        Array* ids = Array_Create(sizeof(uint16_t), 2);
        to->anyMemberApplies = 0;
        to->unk3C = from->unk3C;
        Array_Assign(reinterpret_cast<const Array*>(Caff_Pointer(from->memberIds)), &ids);
        to->memberIds = Caff_Address(ids);
    }
    return copy;
}

// 0x82364958. Frees a copy LevelElementList_Copy made.
void LevelElementList_Free(LevelElementList* list)
{
    LevelElement* element = list->First();
    for (uint32_t i = 0; i < list->count; ++i, element = NextElement(element))
    {
        if (element->type != 2)
            continue;
        auto* const withIds = static_cast<LevelElementGroup*>(element);
        Mem_Free(Caff_Pointer(withIds->memberIds));
        withIds->memberIds = 0;
    }
    Mem_Free(list);
}

// 0x823ABF10. Script command 42's queued pairs trade placements when both are on the list.
LevelElementList* LevelElementList_SwapPlacements(LevelElementList* list)
{
    for (int32_t i = 0; i < g_placementSwapCount; ++i)
    {
        LevelElement* const a = FindInList(list, g_placementSwaps[i].firstElementId);
        LevelElement* const b = FindInList(list, g_placementSwaps[i].secondElementId);
        if (a && b)
            SwapPlacement(a, b);
    }
    return list;
}

// 0x823AC158. Each element trades placements with another drawn at random.
Array* LevelElements_ShufflePlacements(Array* elements)
{
    const auto count = static_cast<int32_t>(Array_Count(elements));
    for (int32_t i = 0; i < count; ++i)
    {
        int32_t other;
        do
        {
            g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
            const float draw = std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
            other = static_cast<int32_t>(draw * static_cast<float>(count));
        } while (other == i);
        auto* const at = reinterpret_cast<LevelElement**>(elements->begin);
        SwapPlacement(at[i], at[other]);
    }
    return elements;
}

// 0x823AC058. Shuffles the placements within each of script command 61's groups found on the list.
void LevelElementList_ShuffleGroups(LevelElementList* list)
{
    if (!g_placementShuffleCount)
        return;
    Array* elements = Array_Create(sizeof(LevelElement*), 4);
    for (int32_t i = 0; i < g_placementShuffleCount; ++i)
    {
        int32_t found = 0;
        for (uint16_t id : g_placementShuffles[i].elementIds)
        {
            if (!id)
                continue;
            if (LevelElement* const element = FindInList(list, id))
            {
                ++found;
                *static_cast<LevelElement**>(Array_Push(&elements)) = element;
            }
        }
        if (found > 1)
            elements = LevelElements_ShufflePlacements(elements);
        elements->end = elements->begin;
    }
    Mem_Free(elements);
}

// 0x823ABE88. Runs the level's elements from copies, with script command 42's and 61's placement changes.
void World_RunLevelElements(GameWorld* world)
{
    LevelElementLists* const lists = world->elementLists;
    if (!lists->lowIds)
        return;
    LevelElementList* const low = LevelElementList_Copy(lists->lowIds);
    LevelElementList_ShuffleGroups(LevelElementList_SwapPlacements(low));
    LevelElementList* const high = lists->highIds ? LevelElementList_Copy(lists->highIds) : nullptr;
    World_RunElementLists(world, low, high, 0, 0, 0, false);
    if (high)
        LevelElementList_Free(high);
    LevelElementList_Free(low);
}

// 0x823933D8. The id of the first element of the type, or 0; with high set, the ids over 10000 are searched
// too for the types in the online or offline table.
uint16_t LevelElements_FindIdByType(const LevelElementLists* lists, uint16_t type, bool high, uint32_t mask, bool any)
{
    if (const LevelElement* const element = FindFirstOfType(lists->lowIds, type, mask, any))
        return element->id;
    if (!high)
        return 0;

    const bool listed = g_isOnline ? std::find(std::begin(kOnlineTypes), std::end(kOnlineTypes), type) !=
                                            std::end(kOnlineTypes)
                                      : std::find(std::begin(kOfflineTypes), std::end(kOfflineTypes), type) !=
                                            std::end(kOfflineTypes);
    if (!listed)
        return 0;
    const LevelElement* const element = FindFirstOfType(lists->highIds, type, mask, any);
    return element ? element->id : 0;
}

// 0x823935B8. The id of the next element of the type after the id's, moving on to the ids over 10000 with high;
// 0 at the end. An id of exactly 10000 counts as high here though LevelElements_FindById looks it up low.
uint16_t LevelElements_FindNextIdByType(const LevelElementLists* lists, uint16_t id, uint16_t type, bool high,
                                        uint32_t mask)
{
    LevelElement* const start = LevelElements_FindById(lists, id);
    if (!start)
        return 0;

    bool inHigh = id >= kLevelElementLowIdMax;
    LevelElement* element = start;
    do
    {
        const LevelElementList* const list = inHigh ? lists->highIds : lists->lowIds;
        LevelElement* const next = NextElement(element);
        const auto offset = static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(next) -
                                                  reinterpret_cast<const uint8_t*>(list));
        element = offset < list->size ? next : nullptr;
        if (!element)
        {
            LevelElementList* const highList = lists->highIds;
            if (inHigh || !highList || !highList->count || !high)
                return 0;
            inHigh = true;
            element = highList->First();
        }
        if (type && element->type != type)
            continue;
        if ((!mask && !element->gameRef) || element->staysAfterGame || (element->gameRef & mask))
            return element->id;
    } while (element != start);
    return element->id;
}

// 0x822237D0. A binary search of a sorted name table; -1 for a miss or an empty name.
int32_t WorldChallenges_FindSortedName(int32_t count, const char* const* names, const char* name)
{
    if (!*name)
        return -1;

    int32_t low = 0;
    int32_t high = count - 1;
    while (low <= high)
    {
        const int32_t middle = (low + high) >> 1;
        const int32_t order = std::strcmp(names[middle], name);
        if (order == 0)
            return middle;
        if (order > 0)
            high = middle - 1;
        else
            low = middle + 1;
    }
    return -1;
}

namespace
{
// The sorted scene indicator names at 0x82D8C8BC.
const char* const kIndicatorNames[] = {
    "sceneIndicatorType_Banjoland_Bin",
    "sceneIndicatorType_Banjoland_ClankerEye",
    "sceneIndicatorType_Banjoland_Football",
    "sceneIndicatorType_Banjoland_GeorgeIceCube",
    "sceneIndicatorType_Banjoland_InflatableSheep",
    "sceneIndicatorType_Banjoland_Litter",
    "sceneIndicatorType_Banjoland_MadMonsterMansion",
    "sceneIndicatorType_Banjoland_MildredIceCube",
    "sceneIndicatorType_Banjoland_SecurityCamera",
    "sceneIndicatorType_Banjoland_Worker",
    "sceneIndicatorType_CPU_Antenna",
    "sceneIndicatorType_CPU_BrightnessUnit",
    "sceneIndicatorType_CPU_Bug",
    "sceneIndicatorType_CPU_Chip",
    "sceneIndicatorType_CPU_Fan",
    "sceneIndicatorType_CPU_FlubberSponge",
    "sceneIndicatorType_CPU_FlubberTablet",
    "sceneIndicatorType_CPU_GameplayCreatorLocator",
    "sceneIndicatorType_CPU_GameplayCreatorPart",
    "sceneIndicatorType_CPU_Laptop",
    "sceneIndicatorType_CPU_SecurityCamera",
    "sceneIndicatorType_CPU_Weight",
    "sceneIndicatorType_CPU_Weight2",
    "sceneIndicatorType_CPU_Weight3",
    "sceneIndicatorType_CPU_Weight4",
    "sceneIndicatorType_CPU_Weight5",
    "sceneIndicatorType_CPU_WeightPad",
    "sceneIndicatorType_CPU_Workers",
    "sceneIndicatorType_DLC_BasketBall_01",
    "sceneIndicatorType_DLC_BasketBall_02",
    "sceneIndicatorType_DLC_BasketBall_03",
    "sceneIndicatorType_DLC_LostChallengesPortal",
    "sceneIndicatorType_DLC_MysteryCrate",
    "sceneIndicatorType_DLC_PaintPot",
    "sceneIndicatorType_DLC_SDTPortal",
    "sceneIndicatorType_Gate",
    "sceneIndicatorType_General_Arrow",
    "sceneIndicatorType_General_ArrowHologram",
    "sceneIndicatorType_General_ArrowMapOnly",
    "sceneIndicatorType_General_ArrowMapOnlyHologram",
    "sceneIndicatorType_General_ArrowWorldOnly",
    "sceneIndicatorType_General_ArrowWorldOnlyHologram",
    "sceneIndicatorType_General_Gruntbot",
    "sceneIndicatorType_General_Heart",
    "sceneIndicatorType_General_Jiggy",
    "sceneIndicatorType_General_JiggyDull",
    "sceneIndicatorType_General_JinjoFetchItem",
    "sceneIndicatorType_General_JinjoToken",
    "sceneIndicatorType_General_JinjoTokenDull",
    "sceneIndicatorType_General_Passenger",
    "sceneIndicatorType_General_Portal",
    "sceneIndicatorType_General_Portal_Jiggies",
    "sceneIndicatorType_General_Portal_NotEntered",
    "sceneIndicatorType_General_RaceCheckpoint",
    "sceneIndicatorType_General_RegionShown",
    "sceneIndicatorType_General_Target",
    "sceneIndicatorType_General_Vehicle",
    "sceneIndicatorType_General_VehicleBlock",
    "sceneIndicatorType_General_VehicleExtra",
    "sceneIndicatorType_LiveColourFive",
    "sceneIndicatorType_LiveColourFour",
    "sceneIndicatorType_LiveColourOne",
    "sceneIndicatorType_LiveColourSeven",
    "sceneIndicatorType_LiveColourSix",
    "sceneIndicatorType_LiveColourThree",
    "sceneIndicatorType_LiveColourTwo",
    "sceneIndicatorType_LiveColourZero",
    "sceneIndicatorType_LiveMovingRegion",
    "sceneIndicatorType_LiveSumoRegion",
    "sceneIndicatorType_LiveSumoTerrysNest",
    "sceneIndicatorType_NPC_Blubber",
    "sceneIndicatorType_NPC_Boggy",
    "sceneIndicatorType_NPC_BoggyKid",
    "sceneIndicatorType_NPC_Bottles",
    "sceneIndicatorType_NPC_ChallengeGrunty",
    "sceneIndicatorType_NPC_Grunty",
    "sceneIndicatorType_NPC_Humba",
    "sceneIndicatorType_NPC_JinjoBlue",
    "sceneIndicatorType_NPC_JinjoBlueMapOnly",
    "sceneIndicatorType_NPC_JinjoGreen",
    "sceneIndicatorType_NPC_JinjoGreenMapOnly",
    "sceneIndicatorType_NPC_JinjoOrange",
    "sceneIndicatorType_NPC_JinjoOrangeMapOnly",
    "sceneIndicatorType_NPC_JinjoPink",
    "sceneIndicatorType_NPC_JinjoPinkMapOnly",
    "sceneIndicatorType_NPC_JinjoRed",
    "sceneIndicatorType_NPC_JinjoRedMapOnly",
    "sceneIndicatorType_NPC_JinjoYellow",
    "sceneIndicatorType_NPC_JinjoYellowMapOnly",
    "sceneIndicatorType_NPC_Jolly",
    "sceneIndicatorType_NPC_KingJingaling",
    "sceneIndicatorType_NPC_Klungo",
    "sceneIndicatorType_NPC_LOG",
    "sceneIndicatorType_NPC_MrFit",
    "sceneIndicatorType_NPC_Mumbo",
    "sceneIndicatorType_NPC_Piddles",
    "sceneIndicatorType_NPC_Pikelet",
    "sceneIndicatorType_NPC_Thomas",
    "sceneIndicatorType_NuttyAcres_BeatFleetBuggy",
    "sceneIndicatorType_NuttyAcres_Bomb",
    "sceneIndicatorType_NuttyAcres_Coconut",
    "sceneIndicatorType_NuttyAcres_CookingEgg",
    "sceneIndicatorType_NuttyAcres_FightingFit",
    "sceneIndicatorType_NuttyAcres_Fireball",
    "sceneIndicatorType_NuttyAcres_MrPatch",
    "sceneIndicatorType_NuttyAcres_MumboBBQ",
    "sceneIndicatorType_NuttyAcres_PipeBung",
    "sceneIndicatorType_NuttyAcres_Statue",
    "sceneIndicatorType_NuttyAcres_WaterPipe",
    "sceneIndicatorType_Player_BoltHead",
    "sceneIndicatorType_Player_BoltHeadLockedOn",
    "sceneIndicatorType_Player_ClimbPole",
    "sceneIndicatorType_Player_GetInTurret",
    "sceneIndicatorType_Player_GetInVehicle",
    "sceneIndicatorType_Player_InVehicleFlip",
    "sceneIndicatorType_Player_InVehicleRepair",
    "sceneIndicatorType_Player_TalkTo",
    "sceneIndicatorType_Player_VehicleEdit",
    "sceneIndicatorType_Player_VehiclePhoto",
    "sceneIndicatorType_Player_VehicleQuickFix",
    "sceneIndicatorType_ShowdownTown_Crane",
    "sceneIndicatorType_ShowdownTown_GameGlobe",
    "sceneIndicatorType_ShowdownTown_GameGlobeDock",
    "sceneIndicatorType_ShowdownTown_JigOVend",
    "sceneIndicatorType_ShowdownTown_Jiggy",
    "sceneIndicatorType_ShowdownTown_JiggyBank",
    "sceneIndicatorType_ShowdownTown_JinjoLockup",
    "sceneIndicatorType_ShowdownTown_JinjoSafeHouse",
    "sceneIndicatorType_ShowdownTown_MumboPad",
    "sceneIndicatorType_ShowdownTown_NPC_Blubber",
    "sceneIndicatorType_ShowdownTown_NPC_Boggy",
    "sceneIndicatorType_ShowdownTown_NPC_Bottles",
    "sceneIndicatorType_ShowdownTown_NPC_Grunty",
    "sceneIndicatorType_ShowdownTown_NPC_Humba",
    "sceneIndicatorType_ShowdownTown_NPC_Jolly",
    "sceneIndicatorType_ShowdownTown_NPC_KingJingaling",
    "sceneIndicatorType_ShowdownTown_NPC_Klungo",
    "sceneIndicatorType_ShowdownTown_NPC_LOG",
    "sceneIndicatorType_ShowdownTown_NPC_MrFit",
    "sceneIndicatorType_ShowdownTown_NPC_Mumbo",
    "sceneIndicatorType_ShowdownTown_NPC_Piddles",
    "sceneIndicatorType_ShowdownTown_NPC_Pikelet",
    "sceneIndicatorType_ShowdownTown_NPC_Thomas",
    "sceneIndicatorType_SpiralMountain_GruntyEye",
    "sceneIndicatorType_SpiralMountain_GruntyHead",
    "sceneIndicatorType_SpiralMountain_Honeycomb",
    "sceneIndicatorType_SpiralMountain_Skip",
    "sceneIndicatorType_SpiralMountain_VegBaddie",
    "sceneIndicatorType_Terrorium_Alien",
    "sceneIndicatorType_Terrorium_AlienCasket",
    "sceneIndicatorType_Terrorium_Biscuit",
    "sceneIndicatorType_Terrorium_FloatberryFruitRipe",
    "sceneIndicatorType_Terrorium_FloatberryFruitUnripe",
    "sceneIndicatorType_Terrorium_FloatberrySeed",
    "sceneIndicatorType_Terrorium_FruitCollector",
    "sceneIndicatorType_Terrorium_FungusBall",
    "sceneIndicatorType_Terrorium_Germ",
    "sceneIndicatorType_Terrorium_NoArmedBandit",
    "sceneIndicatorType_Terrorium_Planet",
    "sceneIndicatorType_Terrorium_PlutoniumMudsucker",
    "sceneIndicatorType_Terrorium_Researcher",
    "sceneIndicatorType_Terrorium_SpaceBandit",
    "sceneIndicatorType_Terrorium_SpaceJunk",
    "sceneIndicatorType_Terrorium_TeaFlask",
    "sceneIndicatorType_WorldOfSport_Basketball",
    "sceneIndicatorType_WorldOfSport_Basketball_NoArrow",
    "sceneIndicatorType_WorldOfSport_Beachball",
    "sceneIndicatorType_WorldOfSport_Dice",
    "sceneIndicatorType_WorldOfSport_Egg",
    "sceneIndicatorType_WorldOfSport_Egg_Coop_P1",
    "sceneIndicatorType_WorldOfSport_Egg_Coop_P2",
    "sceneIndicatorType_WorldOfSport_Football",
    "sceneIndicatorType_WorldOfSport_FootballSansArrow",
    "sceneIndicatorType_WorldOfSport_FootballSansArrow_00_White",
    "sceneIndicatorType_WorldOfSport_FootballSansArrow_01_Red",
    "sceneIndicatorType_WorldOfSport_FootballSansArrow_02_Green",
    "sceneIndicatorType_WorldOfSport_FootballSansArrow_03_Blue",
    "sceneIndicatorType_WorldOfSport_FootballWithArrow",
    "sceneIndicatorType_WorldOfSport_FootballWithArrow_00_White",
    "sceneIndicatorType_WorldOfSport_FootballWithArrow_01_Red",
    "sceneIndicatorType_WorldOfSport_FootballWithArrow_02_Green",
    "sceneIndicatorType_WorldOfSport_FootballWithArrow_03_Blue",
    "sceneIndicatorType_WorldOfSport_NineBall_01",
    "sceneIndicatorType_WorldOfSport_NineBall_02",
    "sceneIndicatorType_WorldOfSport_NineBall_03",
    "sceneIndicatorType_WorldOfSport_NineBall_04",
    "sceneIndicatorType_WorldOfSport_NineBall_05",
    "sceneIndicatorType_WorldOfSport_NineBall_06",
    "sceneIndicatorType_WorldOfSport_NineBall_07",
    "sceneIndicatorType_WorldOfSport_NineBall_08",
    "sceneIndicatorType_WorldOfSport_NineBall_09",
    "sceneIndicatorType_WorldOfSport_NineBall_Highlight",
    "sceneIndicatorType_WorldOfSport_Pizza",
    "sceneIndicatorType_WorldOfSport_PizzaCustomer",
    "sceneIndicatorType_WorldOfSport_PizzaStall",
    "sceneIndicatorType_WorldOfSport_ShotPutt",
    "sceneIndicatorType_WorldOfSport_Torch",
    "sceneIndicatorType_WorldOfSport_WorldStrongestBear_Blue",
    "sceneIndicatorType_WorldOfSport_WorldStrongestBear_Orange",
    "sceneIndicatorType_WorldOfSport_WorldStrongestBear_Pink",
};
static_assert(std::size(kIndicatorNames) == 200);
} // namespace

// 0x821C3FE8. The name's indicator id: its index in the sorted names plus one, or 0 for none.
int32_t HudIndicators_FindTypeByName(const char* name)
{
    const int32_t index = WorldChallenges_FindSortedName(static_cast<int32_t>(std::size(kIndicatorNames)),
                                                         kIndicatorNames, name);
    return index == -1 ? 0 : index + 1;
}

// 0x82549450. Adds the named indicator for each local player it is meant for.
bool HudIndicators_AddForElement(const LevelElement* element, GameWorld* world, const char* name,
                                              Object* object)
{
    bool added = false;
    const int32_t indicator = HudIndicators_FindTypeByName(name);
    if (!indicator)
        return false;

    for (int32_t slot = 0; slot < kLocalPlayerSlots; ++slot)
    {
        Profile* player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        const int32_t id = HudIndicators_FindTypeByName(name);
        if (id == kIndicatorPlayer1Only && slot != 0)
            continue;
        if (id == kIndicatorPlayer2Only && slot != 1)
            continue;
        HudIndicators_Add(world, world->level->indicators.levelSet, player, object, nullptr, indicator, 1, element->gameRef,
                          nullptr, 0);
        added = true;
    }
    return added;
}

// 0x82353878
bool SlaveParty_IsHosting()
{
    if (g_slaveParty->state != 5)
        return false;
    const NetMachine* state = g_slaveParty->localMachine;
    return state && state->isHost;
}

// 0x82549250. Finds the object in the second map of localObjectsByClass whose playerValue is the element's spawnId.
bool LevelElementPlayerSpawn_FindPlayer(LevelElement* element, MultiplayerObject** found)
{
    const auto* self = static_cast<const LevelElementPlayerSpawn*>(element);
    for (auto& [key, object] : g_slaveParty->netObjects->localObjectsByClass.at(1))
    {
        if (!static_cast<uint8_t>(PlayerFields(object)->isAi()->GetLocalValue()) && self->spawnId == object->playerValue)
        {
            if (found)
                *found = object;
            return true;
        }
    }
    return false;
}

// 0x824F40E8, type 4. Spawns the player's actor at the element, online only for the element's net player, and sends it
// the element's drone action. After a scene frame it stands at the frame's matrix and gets a golf cart beside it.
void LevelElementPlayerSpawn_Run(LevelElement* element, GameWorld* world, uint32_t onRequest)
{
    const auto* const self = static_cast<const LevelElementPlayerSpawn*>(element);
    if (!g_slaveParty->state && element->isNetworked)
        return;
    bool queued = false;
    for (int32_t i = 0; i < world->queuedPlayerElementCount; ++i)
    {
        if (world->queuedPlayerElementIds[i] == static_cast<uint32_t>(self->spawnId))
        {
            --world->queuedPlayerElementCount;
            world->queuedPlayerElementIds[i] = world->queuedPlayerElementIds[world->queuedPlayerElementCount];
            queued = true;
            break;
        }
    }
    if (self->waitsForCommand && !onRequest && !queued)
        return;

    MultiplayerObject* found = nullptr;
    if (g_isOnline && !LevelElementPlayerSpawn_FindPlayer(element, &found))
        return;
    Vec4 position;
    float angles[3];
    if (Level_IsShowdownTown(&world->assetId) && g_leftLevel.hasPlayerTransform)
    {
        // v76 (0, 0, 0, 1) moved by the scene frame's matrix: its translation row.
        position = g_leftLevel.playerTransform.r[3];
        Euler_FromMatrixByValue(angles, g_leftLevel.playerTransform);
    }
    else
    {
        // w is v45 | v77, taken as 0.
        position = Vec4{element->position[0], element->position[1], element->position[2], 0.0f};
        angles[0] = element->anglesAndScale[0];
        angles[1] = element->anglesAndScale[1];
        angles[2] = element->anglesAndScale[2];
    }
    if (g_isOnline)
    {
        const bool busy = g_isOnline && UIManager_Get()->isInLobby;
        if (!busy && Multiplayer_IsTeamGame())
        {
            if ((found->side & 0xFF) == 1)
                g_spawnsRobotPlayer = 1;
            g_spawningPlayer = found->profile;
        }
    }
    AssetId actor = 0;
    if (!g_playerActorHook(&actor))
        actor = 0;
    Object* const object = World_SpawnObjectFromAssetUnscaled(world, &position, angles, &actor, nullptr, nullptr,
                                                              element->gameRef, element->staysAfterGame, 0);
    g_spawnsRobotPlayer = 0;
    g_spawningPlayer = nullptr;
    if (object)
    {
        object->typeBits = element->typeBits;
        if (g_isOnline && found)
            Entity_SetPlayer(reinterpret_cast<Entity*>(object), found->profile);
    }
    const int32_t index = DroneAction_FindByName(self->droneActionName);
    const auto action = static_cast<uint16_t>(index == -1 ? 0 : index);
    if (!object)
        return;
    auto* const entity = reinterpret_cast<Entity*>(object);
    if (action)
        LevelElementPlayerSpawn_SendDroneActions(world, object, element, action, &position, angles);
    if (Movie_SameAsset(&g_garageLevelId, &world->assetId))
    {
        Transitions_Begin(0, 0);
        entity->isGarageSpawn = 1;
    }
    if (!g_leftLevel.getsGolfCart)
        return;

    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(angles));
    AssetId cart;
    Unlockables_GetBestGolfCart(&cart);
    Entity_SetVehicleBlueprints(entity, &cart, &cart);
    BlueprintAssetSpawner spawn(world, &cart, &position, &rotation);
    spawn.isRaised = 1;
    spawn.isCentred = 1;
    spawn.gameRef = static_cast<int32_t>(element->gameRef);
    spawn.staysAfterGame = element->staysAfterGame != 0;
    spawn.player = entity->player;
    spawn.typeBits = static_cast<int32_t>(element->typeBits);
    spawn.elementId = element->id;
    spawn.driver = static_cast<int32_t>(Caff_Address(object)); // the spawner keeps it as a 32-bit address
    if (Entity* const vehicle = BlueprintSpawner_Spawn(&spawn))
        vehicle->spawnBlueprintId = spawn.blueprintId;
}

// 0x824F4948. Sends the object the drone action toward each element of the element's linkedElementId chain in turn, or
// without a chain toward the position.
void LevelElementPlayerSpawn_SendDroneActions(GameWorld* world, Object* object, const LevelElement* element,
                                       uint16_t action, const Vec4* position, const float* angles)
{
    WorldMessageDroneAction message;
    WorldMessage_Init(&message, kObjMsgActorSetDroneAction);
    auto* const target = reinterpret_cast<WorldActorObject*>(object);
    if (!element->linkedElementId)
    {
        message.position = *position;
        message.angles[0] = angles[0];
        message.angles[1] = angles[1];
        message.angles[2] = angles[2];
        message.action = action;
        target->HandleMessage(&message);
        return;
    }
    while (element->linkedElementId)
    {
        element = LevelElements_FindById(Elements(world), element->linkedElementId);
        if (!element)
            break;
        message.position = Vec4{element->position[0], element->position[1], element->position[2], 0.0f}; // w as above
        message.angles[0] = element->anglesAndScale[0];
        message.angles[1] = element->anglesAndScale[1];
        message.angles[2] = element->anglesAndScale[2];
        message.action = action;
        message.world = world;
        message.hasMorePoints = element->linkedElementId != 0;
        target->HandleMessage(&message);
    }
}

// 0x824F4940, type 4.
bool LevelElementPlayerSpawn_IsMet(LevelElement* element)
{
    return LevelElementPlayerSpawn_FindPlayer(element, nullptr);
}

// 0x82A6DD90, type 4. Returns the word at 0x34.
int32_t LevelElementPlayerSpawn_Value(LevelElement* element)
{
    return static_cast<LevelElementPlayerSpawn*>(element)->spawnId;
}

// 0x824F59E8, type 21.
bool LevelElementCompetitorSpawn_Applies(LevelElement* element)
{
    return static_cast<LevelElementCompetitorSpawn*>(element)->firstAsset != 0;
}

// 0x824F59F8, type 21.
bool LevelElementCompetitorSpawn_IsMet(LevelElement*)
{
    return SlaveParty_IsHosting();
}

// 0x824F5A00, type 21. The playerValue of the local object in the second map of objectsByClass whose aiNumber matches,
// or -1.
int32_t LevelElementCompetitorSpawn_Value(LevelElement* element)
{
    const auto* self = static_cast<const LevelElementCompetitorSpawn*>(element);
    for (auto& [key, object] : g_slaveParty->netObjects->objectsByClass.at(1))
    {
        if (NetObj_IsLocal(object) && static_cast<uint8_t>(PlayerFields(object)->isAi()->GetLocalValue()) &&
            object->aiNumber == self->spawnId)
            return object->playerValue;
    }
    return -1;
}

// 0x8238B430. Adds the element's box to the group, with an AABB phantom over it.
void EnclosedArea_AddBox(LevelElement* element, EnclosedArea* group)
{
    const auto* self = static_cast<const LevelElementEnclosedAreaBox*>(element);
    auto* box = static_cast<EnclosedAreaBox*>(InlineArray_Push(&group->boxes));
    InlineArray_Init(&box->occupants, sizeof(EnclosedAreaOccupant), 0, 0); // 8 bytes on the Xbox
    box->areaId = self->areaId;

    const Vec4 position = {element->position[0], element->position[1], element->position[2], 0.0f};
    const Vec4 halfSize = {self->halfSize[0], self->halfSize[1], self->halfSize[2], 0.0f};
    const float angles[3] = {element->anglesAndScale[0], element->anglesAndScale[1], element->anglesAndScale[2]};
    const Vec4 facing = Vec3_Normalize(
        Vector3_RotateByEulerXYZ(angles, Vec4{kVecUnitZ.x, kVecUnitZ.y, kVecUnitZ.z, kVecUnitZ.w}));
    box->facing = facing;
    box->position = position;
    box->planeDistance = facing.x * position.x + facing.y * position.y + facing.z * position.z;
    box->gameRef = element->gameRef;
    box->lowCorner = Vec4{position.x - halfSize.x, position.y - halfSize.y, position.z - halfSize.z, 0.0f};
    box->isRemoved = 0;
    box->highCorner = Vec4{position.x + halfSize.x, position.y + halfSize.y, position.z + halfSize.z, 0.0f};

    constexpr int32_t kPhantomSize = sizeof(HavokAabbPhantom); // 0xD0 on the Xbox
    constexpr int32_t kPhantomMemoryClass = 49;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kPhantomSize, kPhantomMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kPhantomSize;
    box->phantom = hkpAabbPhantom_ctor(memory, &box->lowCorner, 0);
    box->surfaceKind = self->surfaceKind;
}

// 0x823645F0, type 39. Adds the box to every group of the element's areaId, or to a new group when there is none.
void LevelElementEnclosedAreaBox_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    const auto* self = static_cast<const LevelElementEnclosedAreaBox*>(element);
    InlineArray& groups = world->enclosedAreas;
    bool found = false;
    auto* const end = InlineArray_End<EnclosedArea>(groups);
    for (auto* group = InlineArray_Begin<EnclosedArea>(groups); group < end; ++group)
    {
        if (group->areaId == self->areaId)
        {
            EnclosedArea_AddBox(element, group);
            found = true;
        }
    }
    if (found)
        return;

    auto* group = static_cast<EnclosedArea*>(InlineArray_Push(&groups));
    group->unk18 = 0;
    group->areaId = self->areaId;
    InlineArray_Init(&group->members, sizeof(Entity*), 0, 0); // 4 bytes on the Xbox
    InlineArray_Init(&group->boxes, sizeof(EnclosedAreaBox), 0, 0);
    group->surfaceKind = self->surfaceKind;
    EnclosedArea_AddBox(element, group);
}

// 0x823642B8, type 5. Makes an avatar at the element.
void LevelElementAvatar_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementAvatar*>(element);
    AvatarParams params;
    AvatarParams_InitDefaults(&params);
    String_Printf(params.definitionName, sizeof(params.definitionName), "objDefId_%s", ObjectType_Name(kAvatarType));
    AvatarParams_SetFromElement(&params, element, world);
    if (self->modelId)
    {
        params.modelId = self->modelId;
        if (self->unk44)
            params.unkE8 = self->unk44;
    }
    if (self->animationId)
        params.animationId = self->animationId;
    if (self->animationEventsId)
        params.animationEventsId = self->animationEventsId;

    Object* object = CreateFromParams(&params);
    HudIndicators_AddForElement(element, world, self->indicatorName, object);
    if (element->sitsOnBase || self->placesByBase)
        Entity_PlaceByBase(object);
}

// 0x82333B58. The drone action's index, or -1.
int32_t DroneAction_FindByName(const char* name)
{
    for (int32_t i = 0; i < static_cast<int32_t>(std::size(kDroneActionNames)); ++i)
    {
        if (!String_CompareNoCase(kDroneActionNames[i], name))
            return i;
    }
    return -1;
}

// 0x823A3060. Spawns the actor; with an action, sets its droneKind and spawnEffects (when the block is there) and sends
// it the drone action toward the destination.
Object* World_SpawnActorWithDroneAction(
    GameWorld* world, const Vec4* position, const float* angles, float scale, const AssetId* asset,
    const AssetId* strategyAsset, int32_t tag, int32_t action, uint16_t droneIdleKind, const Vec4* destination,
    const float* destinationAngles, const uint8_t* droneEffects, int32_t more, uint16_t elementId, uint32_t gameRef,
    uint32_t staysAfterGame, uint32_t typeBits)
{
    Object* const object = World_SpawnObjectFromAsset(world, position, angles, scale, asset, nullptr, strategyAsset, tag,
                                                      elementId, gameRef, staysAfterGame, typeBits);
    if (!object || !action)
        return object;
    auto* const actor = reinterpret_cast<Entity*>(object);
    actor->droneKind = droneIdleKind;
    if (droneEffects)
        std::memcpy(&actor->spawnEffects, droneEffects, sizeof(actor->spawnEffects));
    WorldMessageDroneAction message;
    WorldMessage_Init(&message, kObjMsgActorSetDroneAction);
    message.action = action;
    message.position = *destination;
    message.angles[0] = destinationAngles[0];
    message.angles[1] = destinationAngles[1];
    message.angles[2] = destinationAngles[2];
    message.world = world;
    message.hasMorePoints = more;
    reinterpret_cast<WorldActorObject*>(object)->HandleMessage(&message);
    return object;
}

// 0x823641F0. Sends the actor the drone action toward each element of the chain from id, in turn.
void LevelElementActor_SendDroneActions(Object* object, LevelElementLists* lists, uint16_t id, uint16_t action)
{
    WorldMessageDroneAction message;
    WorldMessage_Init(&message, kObjMsgActorSetDroneAction);
    while (id)
    {
        const LevelElement* const element = LevelElements_FindById(lists, id);
        message.position = Vec4{element->position[0], element->position[1], element->position[2], 0.0f};
        message.angles[0] = element->anglesAndScale[0];
        message.angles[1] = element->anglesAndScale[1];
        message.angles[2] = element->anglesAndScale[2];
        message.action = action;
        message.hasMorePoints = element->linkedElementId != 0;
        reinterpret_cast<WorldActorObject*>(object)->HandleMessage(&message);
        id = element->linkedElementId;
    }
}

// 0x82363F28, type 6. Spawns the actor (or a random one of randomActorAssets's list) and sends it its drone action
// toward the linkedElementId element, whose own chain follows.
void LevelElementActor_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* const self = static_cast<LevelElementActor*>(element);
    LevelElementLists* const lists = Elements(world);
    AssetId asset = self->actorAsset;
    if (self->randomActorAssets)
    {
        const AssetId* list = static_cast<const AssetId*>(Asset_Get(&self->randomActorAssets, 0));
        int32_t count = 0;
        for (const AssetId* entry = list; entry; entry = AidList_Next(&list, entry))
            ++count;
        const auto index = static_cast<int32_t>(RandomUnit() * static_cast<float>(count));
        const AssetId* entry = list;
        for (int32_t i = 0; i < index; ++i)
            entry = AidList_Next(&list, entry);
        // The Xbox reads address 0 when the list isn't there.
        asset = entry ? *entry : 0;
        if (list)
            Asset_Release(const_cast<AssetId*>(list));
    }

    // The element's next one, looked up by id; the Xbox reads address 8 when the later lookups find nothing.
    auto next = [lists](uint16_t id) -> uint16_t {
        const LevelElement* const found = LevelElements_FindById(lists, id);
        return found ? found->linkedElementId : 0;
    };
    const uint16_t destinationId = next(element->id);
    Vec4 destination;
    float destinationAngles[3];
    if (destinationId)
    {
        LevelElements_GetPosition(lists, destinationId, &destination);
        LevelElements_GetAngles(lists, destinationId, destinationAngles);
    }
    else
    {
        destination = Vec4{kVecZero.x, kVecZero.y, kVecZero.z, kVecZero.w};
        destinationAngles[0] = 0.0f;
        destinationAngles[1] = 0.0f;
        destinationAngles[2] = 0.0f;
    }

    const int32_t found = DroneAction_FindByName(self->droneActionName);
    const auto action = static_cast<uint16_t>(found == -1 ? 0 : found);
    const bool chain = action && element->linkedElementId && next(element->linkedElementId) != 0;

    const Vec4 position = {element->position[0], element->position[1], element->position[2], 0.0f};
    Object* const object = World_SpawnActorWithDroneAction(
        world, &position, element->anglesAndScale, element->anglesAndScale[3], &asset, self->strategyAsset ? &self->strategyAsset : nullptr,
        ObjType_FindByName(self->objectTypeName), action, static_cast<uint16_t>(self->droneIdleKind), &destination,
        destinationAngles, self->droneEffects, chain, element->id, element->gameRef, element->staysAfterGame, element->typeBits);
    if (!object)
        return;
    reinterpret_cast<Entity*>(object)->wantedShapeId = self->searchShapeId;
    HudIndicators_AddForElement(element, world, self->indicatorName, object);
    if (element->sitsOnBase || self->placesByBase)
        Entity_PlaceByBase(object);
    if (chain)
        LevelElementActor_SendDroneActions(object, lists, next(element->linkedElementId), action);
}

// 0x82364D30, type 30. Spawns the element's effect, endless, at its position with w 0 and y turned by its angles.
void LevelElementEffect_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    constexpr float kNoDuration = -1.0f; // flt_820FF2E8
    auto* const id = reinterpret_cast<AssetId*>(element + 1); // 0x34
    if (!*id)
        return;
    AssetKey key(*id);
    if (!FileManager_Contains(&key, kAnyDatabase))
        return;
    const float time = world->clock.time;
    EffectSpawnBlock block;
    std::memset(&block, 0, sizeof(block));
    const Vec4 position{element->position[0], element->position[1], element->position[2], 0.0f};
    block.placementFlags[0] = 1;
    block.marker = kEffectSpawnMarker;
    block.placementFlags[1] = 1;
    block.placedPosition = position;
    block.position = position;
    // The Xbox's axis is v40 | v72; v40 isn't set, so it's taken as v72, the y axis.
    const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
    const Vec4 direction = Vector3_RotateByEuler(element->anglesAndScale, up);
    block.placedAxis = direction;
    block.boneIndex = 0xFFFFFFFFu;
    block.boneBuffers = 0;
    block.placementFlags[3] = 0;
    block.axis = direction;
    Effect_Spawn(world->effectManager, id, &block, true, static_cast<int32_t>(element->gameRef), nullptr, time, kNoDuration,
                 0, 0);
}

// 0x823651E0, type 7. Alone, plays its cue at the element. Otherwise the chain from it, up to the first repeat (which
// makes the path a loop), becomes the audio path of its id; the cue then plays along it.
void LevelElementSound_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* const self = static_cast<LevelElementSound*>(element);
    const Vec4 position{self->position[0], self->position[1], self->position[2], 0.0f};
    if (!element->linkedElementId)
    {
        if (self->cue)
            World_PlayCue(world, &self->cue, &position, nullptr, 1.0f);
        return;
    }
    if (!self->cue && !self->sliderName[0])
        return;

    LevelElementLists* const lists = Elements(world);
    std::set<uint16_t> visited{element->id};
    bool loop = false;
    for (const LevelElement* node = LevelElements_FindById(lists, element->linkedElementId); node;
         node = LevelElements_FindById(lists, node->linkedElementId))
    {
        if (visited.contains(node->id))
        {
            loop = true;
            break;
        }
        visited.insert(node->id);
    }
    visited.clear();
    if (!sceneSfxCreatePath(world, element->id, self->sliderName, loop))
        return;

    Audio_GetPathManager(world->audioWorkspace)
        ->AddAudioNodeSimple(element->id, &position.x, self->pathValue);
    visited.insert(element->id);
    for (const LevelElement* node = LevelElements_FindById(lists, element->linkedElementId); node;
         node = LevelElements_FindById(lists, node->linkedElementId))
    {
        if (visited.contains(node->id))
            break;
        const auto* const point = static_cast<const LevelElementSound*>(node);
        const Vec4 at{point->position[0], point->position[1], point->position[2], 0.0f};
        Audio_GetPathManager(world->audioWorkspace)
            ->AddAudioNodeSimple(element->id, &at.x, point->pathValue);
        visited.insert(node->id);
    }
    if (self->cue)
        sceneSfxPlayOnPath(world, element->id, &self->cue);
}

// 0x82364E58, type 8. Adds a cylinder shape, or a polygon from the chain of type-1 elements linkedElementId starts.
void LevelElementShape_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementShape*>(element);
    if (element->gameRef)
        return;

    const int32_t objectType = ObjType_FindByName(self->objectTypeName);
    if (g_isOnline && element->groupElementId)
    {
        LevelElement* owner = LevelElements_FindById(Elements(world), element->groupElementId);
        const int32_t slot = LevelElementGroup_GetAppliedValue(world, owner);
        if (slot >= 0 && !NetPlayer_FindBySlot(slot))
            return;
    }

    const Vec4 position = LoadPoint(element->position);
    if (!element->linkedElementId)
    {
        LevelShape* shape = LevelShapes_Add(&world->levelShapes, kLevelShapeCylinder, self->shapeId, self->shapeFlags, element->id,
                                            self->cameraMode, self->cameraDistanceKind, self->unk87, self->unk88, objectType, self->unk89,
                                            self->amount);
        shape->extents[2] = self->radiusOrHalfWidth;
        shape->extents[0] = self->heightOrHalfHeight;
        shape->extents[1] = self->halfDepth;
        shape->extents[3] = self->radiusOrHalfWidth * self->radiusOrHalfWidth;
        shape->center = position;
        return;
    }

    LevelElementLists* lists = Elements(world);
    bool closed = true;
    const uint16_t firstId = element->id;
    LevelElement* corner = LevelElements_FindById(lists, element->linkedElementId);
    // The first point is the raw 16 bytes from the position on, so its w is center[0].
    Array* points = Array_Create(sizeof(Vec4), 8);
    std::memcpy(Array_Push(&points), element->position, points->elementSize);
    while (corner)
    {
        const uint16_t next = corner->linkedElementId;
        if (corner->type != 1)
        {
            closed = false;
            break;
        }
        const Vec4 point = LoadPoint(corner->position);
        void* slot = Array_Push(&points);
        std::memcpy(slot, &point, points->elementSize);
        if (!next)
        {
            corner = nullptr;
            closed = false;
            break;
        }
        if (next == firstId)
            break;
        corner = LevelElements_FindById(lists, next);
    }
    if (closed)
    {
        LevelShapes_AddPolygon(&world->levelShapes, self->shapeId, self->shapeFlags, element->id, points, self->unk89,
                                 self->cameraMode, self->cameraDistanceKind, self->heightOrHalfHeight, self->unk87, self->unk88, objectType,
                                 self->unk89, self->amount);
    }
    Mem_Free(points);
}

// 0x823644D8, type 9. Makes an entitySceneControlFx at the element.
void LevelElementSceneControlFx_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementSceneControlFx*>(element);
    if (!self->effect)
        return;

    EntitySceneControlFxParams params{};
    ObjCreateParams_InitNull(&params);
    params.size = sizeof(EntitySceneControlFxParams);
    String_Printf(params.definitionName, sizeof(params.definitionName), "objDefId_%s", ObjectType_Name(kEntitySceneControlFxType));
    params.worldAddress = Caff_Address(world);
    params.positionAndAngles[0] = element->position[0];
    params.positionAndAngles[1] = element->position[1];
    params.positionAndAngles[2] = element->position[2];
    params.positionAndAngles[3] = element->anglesAndScale[0];
    params.positionAndAngles[4] = element->anglesAndScale[1];
    params.positionAndAngles[5] = element->anglesAndScale[2];
    params.scale = element->anglesAndScale[3];
    params.spread = self->spread;
    params.emitterCount = self->emitterCount;
    params.effect = self->effect;
    for (int i = 0; i < 4; ++i)
        params.playAndRestTimes[i] = self->playAndRestTimes[i];
    for (int i = 0; i < 3; ++i)
        params.ratesAndRunAhead[i] = self->ratesAndRunAhead[i];
    CreateFromParams(&params);
}

// 0x823650D8, type 13. Adds a box shape.
void LevelElementBoxShape_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementShape*>(element);
    if (element->gameRef)
        return;

    const int32_t objectType = ObjType_FindByName(self->objectTypeName);
    const Vec4 position = LoadPoint(element->position);
    LevelShape* shape = LevelShapes_Add(&world->levelShapes, kLevelShapeBox, self->shapeId, self->shapeFlags, element->id,
                                        self->cameraMode, self->cameraDistanceKind, self->unk87, self->unk88, objectType, self->unk89,
                                        self->amount);
    shape->extents[0] = self->radiusOrHalfWidth;
    shape->extents[1] = self->heightOrHalfHeight;
    shape->extents[2] = self->halfDepth;
    shape->extents[3] = element->anglesAndScale[1];
    shape->center = position;
}

// 0x82364398, type 14. Makes the element's object and ties it to a player.
void LevelElementObject_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementObject*>(element);
    if (!self->objectAsset || !AssetExists(self->objectAsset))
        return;

    auto* params = static_cast<AvatarParams*>(Asset_AllocCopy(&self->objectAsset));
    AvatarParams_SetFromElement(params, element, world);
    Object* object = CreateFromParams(params);
    if (!object)
    {
        Mem_Free(params);
        return;
    }

    HudIndicators_AddForElement(element, world, self->indicatorName, object);
    int32_t value = 0;
    bool tie = true;
    if (element->groupElementId)
    {
        LevelElement* owner = LevelElements_FindById(Elements(world), element->groupElementId);
        value = LevelElementGroup_GetAppliedValue(world, owner);
    }
    else if (element->isNetworked)
    {
        value = g_slaveParty->netObjects->localObjectsByClass.at(1).begin()->second->playerValue;
    }
    else
    {
        tie = false;
    }
    if (tie)
        reinterpret_cast<Entity*>(object)->onlineOwner = Session_FindPlayerByValue(value);

    if (element->sitsOnBase || self->placesByBase)
        Entity_PlaceByBase(object);
    Mem_Free(params);
}

// 0x823646A8, type 15.
void LevelElementTargetCylinder_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementTargetCylinder*>(element);
    auto* target = static_cast<Entity*>(world->background);
    if (!target)
        return;

    Element15Shape shape{};
    shape.kind = 4;
    shape.unk04 = 0x40;
    shape.unk08 = 1;
    shape.base = LoadPoint(element->position);
    shape.axis = Vec4{0.0f, self->height, 0.0f, 0.0f};
    shape.radius = self->radius;
    TargetBox_Create(&world->targets, target, 3, 0, 0, &shape, 1, 1);
}

// 0x824F3528, type 18. Places the element's object.
void LevelElementCollectable_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementCollectable*>(element);
    const Vec4 position = LoadPoint(element->position);
    Object* object = Collectable_CreateAtSavedPlace(world, &self->objectAsset, &position, element->anglesAndScale, self->collectableId, element->id,
                                         element->linkedElementId, element->gameRef, element->staysAfterGame, element->sitsOnBase);
    if (object && element->sitsOnBase)
        Entity_PlaceByBase(object);
}

namespace
{
// The params the "gate_params" asset holds past the avatar's, 0x1E8 bytes.
struct GateParams : AvatarParams
{
    uint8_t unk1C0[4];
    int32_t isRectangle; // 0x1C4, set for a kind 2 gate
    float radius;        // 0x1C8
    float halfHeight;    // 0x1CC
    uint8_t unk1D0[0x18];
};
static_assert(sizeof(GateParams) == 0x1E8);

constexpr float kGateDepth = 8.0f; // 0x820FED64
} // namespace

// 0x825497B0. Makes the gate: with pointKind clear from the "gate_params" asset, with 1 as a scaled avatar.
Object* LevelElementCheckpoint_CreateGate(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* const self = static_cast<LevelElementCheckpoint*>(element);
    Object* object = nullptr;
    if (self->pointKind == 0)
    {
        AssetId id = 0;
        NamedAssets_Find("gate_params", &id);
        ObjCreateParams* const copy = Asset_AllocCopy(&id);
        if (copy)
        {
            GateParams params;
            std::memcpy(&params, copy, sizeof(params));
            AvatarParams_SetFromElement(&params, element, world);
            params.isRectangle = self->gateShape == 2;
            params.radius = self->halfWidth;
            params.halfHeight = self->halfHeight;
            object = CreateFromParams(&params);
            Mem_Free(copy);
        }
    }
    else if (self->pointKind == 1)
    {
        Vec4 scale = LoadPoint(element->position);
        object = LevelElementCheckpoint_CreateGateAvatar(world, &scale, element->anglesAndScale, element->anglesAndScale[3], element->gameRef,
                                            element->staysAfterGame);
        if (self->gateShape == 1)
            scale = Vec4{self->halfWidth, self->halfHeight, self->halfWidth, 0.0f};
        else if (self->gateShape == 2)
            scale = Vec4{self->halfWidth, kGateDepth, self->halfHeight, 0.0f};
        Entity_SetScaleVector(reinterpret_cast<Entity*>(object), &scale, 0);
    }
    return object;
}

// 0x82549958. An avatar at the position, its angles, gameRef and staysAfterGame set, marked in its gridEntry's
// skipsAutoUpdate and keepsGridBox.
Object* LevelElementCheckpoint_CreateGateAvatar(GameWorld* world, const Vec4* position, const float* angles, float angle,
                                   uint32_t gameRef, uint8_t staysAfterGame)
{
    AvatarParams params;
    AvatarParams_InitDefaults(&params);
    String_Printf(params.definitionName, sizeof(params.definitionName), "objDefId_%s", ObjectType_Name(kAvatarType));
    params.position[0] = position->x;
    params.position[1] = position->y;
    params.position[2] = position->z;
    params.worldAddress = Caff_Address(world);
    params.anglesAndScale[0] = angles[0];
    params.anglesAndScale[1] = angles[1];
    params.anglesAndScale[2] = angles[2];
    params.anglesAndScale[3] = angle;
    params.gameRef = gameRef;
    params.staysAfterGame = staysAfterGame;
    Object* const object = CreateFromParams(&params);
    if (object)
    {
        auto* const entity = reinterpret_cast<Entity*>(object);
        entity->gridEntry.skipsAutoUpdate = 1;
        entity->keepsGridBox = 1;
    }
    return object;
}

// 0x824F3EE0, type 22.
void LevelElementCheckpoint_Run(LevelElement* element, GameWorld* world, uint32_t onRequest)
{
    const int32_t kind = static_cast<LevelElementCheckpoint*>(element)->gateShape;
    if (kind == 1 || kind == 2)
        LevelElementCheckpoint_CreateGate(element, world, onRequest);
}

// 0x825100C8. Sets point index of the polyline; past the first, the point before gets the direction and distance on
// to it.
void Polyline_SetPoint(LevelPole* polyline, int32_t index, const Vec4* position,
                       const float* angles)
{
    LevelPolePoint& point = polyline->points[index];
    point.position = *position;
    point.angles.x = angles[0];
    point.angles.y = angles[1];
    point.angles.z = angles[2];
    point.directionAndLength = Vec4{};
    if (index <= 0)
        return;
    LevelPolePoint& before = polyline->points[index - 1];
    const Vec4 delta = Sub(point.position, before.position);
    const float lengthSq = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
    if (lengthSq == 0.0f)
    {
        before.directionAndLength = Vec4{};
        return;
    }
    const float inverse = 1.0f / std::sqrt(lengthSq);
    before.directionAndLength = Scale(delta, inverse);
    before.directionAndLength.w = lengthSq * inverse;
}

// 0x824F32C8, type 19. Makes a polyline through the chain of elements from this one; the last in the chain isn't a
// point, but its position is kept. Chains of fewer than three make nothing.
void LevelElementPole_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    const auto position = [](const LevelElement* e) {
        return Vec4{e->position[0], e->position[1], e->position[2], 0.0f};
    };
    int32_t count = 1;
    for (const LevelElement* e = element; e->linkedElementId;)
    {
        e = LevelElements_FindById(world->elementLists, e->linkedElementId);
        if (!e)
            break;
        ++count;
    }
    const int32_t points = count - 1;
    if (points <= 1)
        return;

    auto* const self = static_cast<LevelElementPole*>(element);
    auto* const polyline =
        static_cast<LevelPole*>(InlineArray_PushZeroed(&world->level->poles));
    polyline->points = static_cast<LevelPolePoint*>(
        Mem_AllocZeroed(static_cast<uint32_t>(sizeof(LevelPolePoint) * points)));
    polyline->hasTopState = self->hasNoTopState == 0;
    polyline->maxRoundAngle = std::fabs(self->maxRoundAngle);
    polyline->radius = self->radius;
    polyline->kind = self->kind;
    polyline->pointCapacity = points;
    if (polyline->pointCount < points)
        ++polyline->pointCount;
    Vec4 point = position(element);
    Polyline_SetPoint(polyline, 0, &point, element->anglesAndScale);

    LevelElement* e = element;
    for (int32_t i = 1; i < points; ++i)
    {
        if (!e->linkedElementId)
            break;
        e = LevelElements_FindById(world->elementLists, e->linkedElementId);
        if (!e)
            break;
        point = position(e);
        if (polyline->pointCount < polyline->pointCapacity)
            ++polyline->pointCount;
        Polyline_SetPoint(polyline, i, &point, e->anglesAndScale);
    }

    const float radius = polyline->radius;
    const Vec4 extent{radius, radius, radius, radius};
    polyline->lowCorner = Sub(polyline->points[0].position, extent);
    polyline->highCorner = Add(polyline->points[0].position, extent);
    for (int32_t i = 1; i < polyline->pointCount; ++i)
    {
        const Vec4 low = Sub(polyline->points[i].position, extent);
        const Vec4 high = Add(polyline->points[i].position, extent);
        polyline->lowCorner = {std::min(polyline->lowCorner.x, low.x), std::min(polyline->lowCorner.y, low.y),
                           std::min(polyline->lowCorner.z, low.z), std::min(polyline->lowCorner.w, low.w)};
        polyline->highCorner = {std::max(polyline->highCorner.x, high.x), std::max(polyline->highCorner.y, high.y),
                           std::max(polyline->highCorner.z, high.z), std::max(polyline->highCorner.w, high.w)};
    }
    if (e && e->linkedElementId)
    {
        if (const LevelElement* const next = LevelElements_FindById(world->elementLists, e->linkedElementId))
        {
            polyline->continues = 1;
            polyline->nextPosition = position(next);
        }
    }
}

// 0x824F5308, type 21. Without a player value, spawns its three objects and the blueprint's vehicle, which keeps them.
// The Xbox runs Entity_PlaceByBase on the first object without checking one was made.
void LevelElementCompetitorSpawn_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementCompetitorSpawn*>(element);
    if (self->spawnId != -1 || !self->blueprint)
        return;

    const Vec4 position{element->position[0], element->position[1], element->position[2], 0.0f};
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(element->anglesAndScale));
    const auto spawnObject = [&](const uint32_t* asset, const uint32_t* strategyAsset) -> Object* {
        if (!*asset)
            return nullptr;
        return World_SpawnObjectFromAsset(world, &position, element->anglesAndScale, 1.0f, asset, nullptr, *strategyAsset ? strategyAsset : nullptr,
                                          0, 0, element->gameRef, element->staysAfterGame, element->typeBits);
    };
    const auto keep = [self](Object* object) {
        if (object && self->miscAssetId)
            reinterpret_cast<Entity*>(object)->driveRulesId = self->miscAssetId;
    };

    Object* const first = spawnObject(&self->firstAsset, &self->firstStrategyAsset);
    if (first)
        Entity_PlaceByBase(first);
    keep(first);
    Object* const second = spawnObject(&self->secondAsset, &self->secondStrategyAsset);
    keep(second);
    Object* const third = spawnObject(&self->thirdAsset, &self->thirdStrategyAsset);
    keep(third);

    BlueprintAssetSpawner spawn(world, &self->blueprint, &position, &rotation);
    spawn.isRaised = 1;
    spawn.isCentred = 1;
    spawn.gameRef = static_cast<int32_t>(element->gameRef);
    spawn.staysAfterGame = element->staysAfterGame != 0;
    spawn.typeBits = static_cast<int32_t>(element->typeBits);
    spawn.elementId = element->id;
    spawn.driver = static_cast<int32_t>(Caff_Address(first)); // the spawner keeps them as 32-bit addresses
    spawn.secondRider = static_cast<int32_t>(Caff_Address(second));
    spawn.passenger = static_cast<int32_t>(Caff_Address(third));
    if (Entity* const vehicle = BlueprintSpawner_Spawn(&spawn))
        vehicle->spawnBlueprintId = spawn.blueprintId;
}

// 0x824F5AE0, type 23. Makes the element's block into a vehicle at its position and angles.
void LevelElementVehicleBlock_Run(LevelElement* element, GameWorld* world, uint32_t onRequest)
{
    auto* self = static_cast<LevelElementVehicleBlock*>(element);
    if ((self->onlyOnRequest && !onRequest) || !self->blockAsset)
        return;

    VehicleBlock* const block = VehicleBlock_CreateFromAsset(&self->blockAsset, nullptr, world, element->typeBits, 0);
    HudIndicators_AddForElement(element, world, self->indicatorName, reinterpret_cast<Object*>(block));
    if (!block)
        return;

    const Vec4 position{element->position[0], element->position[1], element->position[2], 0.0f};
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(element->anglesAndScale));
    SingleBlockSpawner spawn(world, &position, &rotation);
    spawn.block = block;
    spawn.turn = 0;
    spawn.isRaised = 1;
    spawn.isCentred = 1;
    spawn.gameRef = static_cast<int32_t>(element->gameRef);
    spawn.staysAfterGame = element->staysAfterGame != 0;
    SingleBlockSpawner_Spawn(&spawn);
}

namespace
{
// The direction normalized (zero stays zero), then each component the input has at exactly 0 taken from unit x.
// The Xbox compares per component, so an input with x at 0 comes out with x at 1.
Vec4 NormalizeOrUnitX(const Vec4& v)
{
    const float lengthSq = v.x * v.x + v.y * v.y + v.z * v.z;
    Vec4 out = {};
    if (lengthSq != 0.0f)
    {
        const float scale = 1.0f / std::sqrt(lengthSq);
        out = Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
    }
    return Vec4{v.x == 0.0f ? kVecUnitX.x : out.x, v.y == 0.0f ? kVecUnitX.y : out.y,
                v.z == 0.0f ? kVecUnitX.z : out.z, v.w == 0.0f ? kVecUnitX.w : out.w};
}

// The params World_CreateRope fills past the avatar's.
struct RopeSpanParams : AvatarParams
{
    uint8_t unk1C0[0x25C - 0x1C0];
    float ropeLength;     // 0x25C, the length
    float endPosition[3]; // 0x260, the end
    uint32_t startKind;   // 0x26C
    uint32_t endKind;     // 0x270
    uint32_t startAttach; // 0x274, the start's point, as a 32-bit address
    uint32_t endAttach;   // 0x278, the end's
    uint32_t limitsActiveCount;      // 0x27C
    uint8_t unk280[4];
    uint32_t limitsLastActive;   // 0x284
};

// The point's place in the world: by its entity's rotation and position, or by body's.
Vec4 PointPosition(const RopeAttachPoint* point, int32_t byBody)
{
    const Vec4 local = {point->pivot.x, point->pivot.y, point->pivot.z, 0.0f};
    const Vec4 rotation = byBody ? HavokRigidBody_Rotation(point->body) : point->entity->rotation;
    const Vec4 translation = byBody ? HavokEntity_Position(point->body) : point->entity->position;
    const Vec4 rotated = Quat_Rotate(rotation, local);
    return Vec4{rotated.x + translation.x, rotated.y + translation.y, rotated.z + translation.z,
                rotated.w + translation.w};
}

static_assert(sizeof(RopeAttachPoint) == sizeof(RopeAttachBlock));
static_assert(offsetof(RopeAttachPoint, body) == offsetof(RopeAttachBlock, body));
static_assert(offsetof(RopeAttachPoint, pivot) == offsetof(RopeAttachBlock, pivot));
static_assert(offsetof(RopeAttachPoint, usesChain) == offsetof(RopeAttachBlock, usesChain));

// The params have room for a 32-bit address, which a point on the caller's stack hasn't got. To be freed.
RopeAttachPoint* CopyPoint(const RopeAttachPoint& point)
{
    auto* const copy = static_cast<RopeAttachPoint*>(Mem_Alloc(sizeof(RopeAttachPoint)));
    *copy = point;
    return copy;
}
} // namespace

// 0x8253D7B8
void RopeAttachPoint_Init(RopeAttachPoint* point, Entity* entity, const Vec4* position, const Vec4* direction,
                          const Vec4* direction2, float coneLimit)
{
    std::memset(point, 0, 0x40);
    point->entity = entity;
    point->body = nullptr;
    point->pivot = *position;
    point->twist = NormalizeOrUnitX(*direction);
    point->coneLimit = coneLimit;
    point->twistLimit = 0.01f;
    point->planeLimit = 0.1f;
    point->tau = 0.8f;
    point->usesRagdoll = 0;
    point->maxFrictionTorque = 0.5f;
    point->copiesLayer = 0;
    point->usesChain = 0;
    point->plane = NormalizeOrUnitX(*direction2);
}

// 0x8253D138
Object* World_CreateRope(GameWorld* world, const AssetId* asset, const Vec4* start, const Vec4* end,
                             float length, bool startIsMagnet, RopeAttachPoint* startPoint, bool endIsMagnet,
                             RopeAttachPoint* endPoint, int32_t measuresLength, int32_t placesByBody)
{
    auto* const params = static_cast<RopeSpanParams*>(Asset_AllocCopy(asset));
    if (!params)
        return nullptr;
    params->worldAddress = Caff_Address(world);
    params->anglesAndScale[3] = 1.0f;
    RopeAttachPoint* const startCopy = startPoint ? CopyPoint(*startPoint) : nullptr;
    RopeAttachPoint* const endCopy = endPoint ? CopyPoint(*endPoint) : nullptr;
    Vec4 from = *start;
    if (startPoint)
    {
        params->startAttach = Caff_Address(startCopy);
        from = PointPosition(startPoint, placesByBody);
    }
    params->position[0] = from.x;
    params->position[1] = from.y;
    params->position[2] = from.z;
    Vec4 to = *end;
    if (endPoint)
    {
        params->endAttach = Caff_Address(endCopy);
        to = PointPosition(endPoint, placesByBody);
    }
    const Vec4 delta = {to.x - from.x, to.y - from.y, to.z - from.z, to.w - from.w};
    const float deltaSq = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
    Vec4 direction = {};
    if (deltaSq != 0.0f)
    {
        const float scale = 1.0f / std::sqrt(deltaSq);
        direction = Vec4{delta.x * scale, delta.y * scale, delta.z * scale, delta.w * scale};
    }
    Vec4 rotation;
    Quaternion_FromTwoVectors(&rotation, Vec4{kVecUnitZ.x, kVecUnitZ.y, kVecUnitZ.z, kVecUnitZ.w}, direction);
    AvatarParams_SetAnglesFromQuat(params, &rotation);
    params->endPosition[0] = to.x;
    params->endPosition[1] = to.y;
    params->endPosition[2] = to.z;
    params->ropeLength = measuresLength ? std::sqrt(deltaSq) : length;
    params->startKind = startIsMagnet;
    params->endKind = endIsMagnet;
    params->limitsActiveCount = 0;
    params->limitsLastActive = 0;
    Object* const object = Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
    if (startCopy)
        Mem_Free(startCopy);
    if (endCopy)
        Mem_Free(endCopy);
    Mem_Free(params);
    return object;
}

// 0x824F4CA0, type 27. Joins the element to its linkedElementId element with the ropeAsset object, as long as the gap
// plus extraLength; an end with 1 is held on the avatar, turned by the element's angles.
void LevelElementRope_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* const self = static_cast<LevelElementRope*>(element);
    const Vec4 position = {self->position[0], self->position[1], self->position[2], 0.0f};
    if (!self->linkedElementId)
        return;
    Entity* const avatar = static_cast<Entity*>(world->background);
    if (!avatar)
        return;
    const LevelElement* const other = LevelElements_FindById(world->elementLists, self->linkedElementId);
    const Vec4 otherPosition = {other->position[0], other->position[1], other->position[2], 0.0f};
    const float dx = position.x - otherPosition.x;
    const float dy = position.y - otherPosition.y;
    const float dz = position.z - otherPosition.z;
    const float length = self->extraLength + std::sqrt(dx * dx + dy * dy + dz * dz);

    constexpr float kQuarterTurn = 1.5707964f;
    const Vec4 zero = {};
    RopeAttachPoint startRecord;
    RopeAttachPoint* startPoint = nullptr;
    Vec4 start = position;
    if (self->startKind == 1)
    {
        const Vec4 direction = Vector3_MoveAlongAngles(zero, self->anglesAndScale[0], self->anglesAndScale[1], 1.0f);
        const Vec4 direction2 = Vector3_MoveAlongAngles(zero, self->anglesAndScale[0] + kQuarterTurn, self->anglesAndScale[1], 1.0f);
        RopeAttachPoint_Init(&startRecord, avatar, &position, &direction, &direction2, 0.6f);
        startPoint = &startRecord;
        start = zero;
    }
    RopeAttachPoint endRecord;
    RopeAttachPoint* endPoint = nullptr;
    Vec4 end = otherPosition;
    if (self->endKind == 1)
    {
        const Vec4 direction = Vector3_MoveAlongAngles(zero, other->anglesAndScale[0], other->anglesAndScale[1], 1.0f);
        const Vec4 direction2 =
            Vector3_MoveAlongAngles(zero, other->anglesAndScale[0] + kQuarterTurn, other->anglesAndScale[1], 1.0f);
        RopeAttachPoint_Init(&endRecord, avatar, &otherPosition, &direction, &direction2, 0.6f);
        endPoint = &endRecord;
        end = zero;
    }
    World_CreateRope(world, &self->ropeAsset, &start, &end, length, self->startKind == 2, startPoint, self->endKind == 2,
                         endPoint, 0, 0);
}

// 0x824F6148, type 31. Adds a pusher at the element, turned by its angles and a quarter turn back about x, then spawns
// effect there along y turned by the angles.
void LevelElementPusher_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    constexpr float kNoDuration = -1.0f;
    auto* const self = static_cast<LevelElementPusher*>(element);
    const Vec4 position = {self->position[0], self->position[1], self->position[2], 0.0f};
    const Vec4 up = {kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
    const Vec4 direction = Vector3_RotateByEuler(self->anglesAndScale, up);
    float s = 0.0f;
    float c = 0.0f;
    Math_SinCos(-0.78539819f, &s, &c);
    const Vec4 tilt = {s, 0.0f, 0.0f, c};
    const Vec4 rotation = Quat_Multiply(Quat_Normalize(Quat_FromEuler(self->anglesAndScale)), tilt);
    LevelPusher_Create(world->level, self->unk34, self->strength, self->length, self->nearRadius, self->farRadius, nullptr,
                         nullptr, position, rotation, 1, 1, 0);

    if (!self->effect)
        return;
    AssetKey key(self->effect);
    if (!FileManager_Contains(&key, kAnyDatabase))
        return;
    const float time = world->clock.time;
    EffectSpawnBlock block;
    std::memset(&block, 0, sizeof(block));
    block.placementFlags[0] = 1;
    block.position = position;
    block.placedPosition = position;
    block.placedAxis = direction;
    block.axis = direction;
    block.boneIndex = 0xFFFFFFFFu;
    block.boneBuffers = 0;
    block.marker = kEffectSpawnMarker;
    block.placementFlags[3] = 0;
    Effect_Spawn(world->effectManager, &self->effect, &block, false, static_cast<int32_t>(element->gameRef), nullptr, time,
                 kNoDuration, 0, 0);
}

// 0x824F3B38, type 24. Makes a props object; other classes are dropped.
void LevelElementProp_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementProp*>(element);
    auto* params = static_cast<LevelElementPropParams*>(Asset_AllocCopy(&self->propAsset));
    if (!params)
        return;

    for (int32_t type = ObjectTypes_Find(ObjCreateParams_ClassName(params)); type; type = ObjectType_Parent(type))
    {
        if (type != kPropsType)
            continue;
        AvatarParams_SetFromElement(params, element, world);
        params->leftoverKind = 2;
        params->leftoverAsset = self->leftoverAsset;
        params->destroyedStayTime = self->destroyedStayTime;
        params->leftoverCount = static_cast<uint8_t>(self->leftoverCount);
        params->looseBlockCount = self->looseBlockCount;
        Object* object = CreateFromParams(params);
        HudIndicators_AddForElement(element, world, self->indicatorName, object);
        break;
    }
    Mem_Free(params);
}

// 0x824F4F70, type 25. Places each object of the list, spread over a half circle when there are several.
void LevelElementCollectableArc_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementCollectableArc*>(element);
    if (!self->objectAssets)
        return;

    const AssetId* list = static_cast<const AssetId*>(Asset_Get(&self->objectAssets, 0));
    const AssetId* first = list;
    int32_t count = 0;
    for (const AssetId* id = list; id && *id; id = id[1] ? id + 1 : nullptr)
        ++count;

    // The Xbox spins forever on a list whose first id is 0; this stops instead.
    int32_t index = 0;
    for (const AssetId* id = list; id && *id; id = id[1] ? id + 1 : nullptr)
    {
        Vec4 position = LoadPoint(element->position);
        if (count > 1)
        {
            const float angle = static_cast<float>(index) / static_cast<float>(count - 1) * kPi - kHalfPi;
            Vec4 offset{};
            offset.x = Math_PolynomialSin(angle) * self->radius;
            offset.y = Math_PolynomialCos(angle) * self->radius;
            offset.z = 0.0f;
            const Vec4 turned = Vector3_RotateByEuler(element->anglesAndScale, offset);
            position = Vec4{turned.x + position.x, turned.y + position.y, turned.z + position.z,
                            turned.w + position.w};
        }
        Collectable_CreateAtSavedPlace(world, id, &position, element->anglesAndScale, 0, element->id, element->linkedElementId, element->gameRef,
                            element->staysAfterGame, 0);
        ++index;
    }
    if (first)
        Asset_Release(const_cast<AssetId*>(first));
}

// 0x824F4B08, type 28.
void LevelElementPortal_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementPortal*>(element);
    auto* params = static_cast<LevelElementPortalParams*>(Asset_AllocCopy(&self->portalAsset));
    if (!params)
        return;

    AvatarParams_SetFromElement(params, element, world);
    params->level = self->level;
    params->openingCutscene = self->openingCutscene;
    params->unk20C = self->unk8C;
    std::memcpy(params->gameFlagName, self->gameFlagName, sizeof(params->gameFlagName));
    params->requiredJiggies = self->requiredJiggies;
    std::memcpy(params->indicatorName, self->indicatorName, sizeof(params->indicatorName));
    CreateFromParams(params);
    Mem_Free(params);
}

// 0x824F3230, type 33.
void LevelElementBoltHead_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementBoltHead*>(element);
    if (!self->boltHeadAsset)
        return;
    auto* params = static_cast<LevelElementBoltHeadParams*>(Asset_AllocCopy(&self->boltHeadAsset));
    if (!params)
        return;

    AvatarParams_SetFromElement(params, element, world);
    params->boltHeadId = self->boltHeadId;
    if (!(self->waitTime <= 0.0f))
        params->waitTime = self->waitTime;
    std::memcpy(params->indicatorName, self->indicatorName, sizeof(params->indicatorName));
    CreateFromParams(params);
    Mem_Free(params);
}

// 0x824F3CE8, type 34. Adds the named indicator at the element for each local player still playing.
void LevelElementIndicator_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementIndicator*>(element);
    WorldLevel* level = world->level;
    const Vec4 position = LoadPoint(element->position);
    const int32_t indicator = HudIndicators_FindTypeByName(self->indicatorName);
    const uint32_t gameRef = element->gameRef;
    if (!level->gameIndicators)
        return;

    for (int32_t slot = 0; slot < kLocalPlayerSlots; ++slot)
    {
        Profile* player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        if (player->isLocal && player->isAI)
            continue;
        HudIndicators_Add(level->world, level->gameIndicators, player, nullptr, &position, indicator, 1, gameRef, &self->hologramModel,
                          false);
    }
}

// 0x824F60B8, type 35.
void LevelElementWeightSwitch_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementWeightSwitch*>(element);
    if (!self->switchAsset)
        return;
    auto* params = static_cast<LevelElementWeightSwitchParams*>(Asset_AllocCopy(&self->switchAsset));
    if (!params)
        return;

    AvatarParams_SetFromElement(params, element, world);
    params->switchId = self->switchId;
    if (!(self->requiredWeight <= 0.0f))
        params->requiredWeight = static_cast<int32_t>(self->requiredWeight);
    CreateFromParams(params);
    Mem_Free(params);
}

namespace
{
// The game state flag's index, 0 when there is no such flag.
uint32_t FlagIndex(const char* name)
{
    const int32_t index = WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                                         g_gameStateDefinition.flagNames + 1, name);
    return index == -1 ? 0 : static_cast<uint32_t>(index) + 1;
}

bool FlagSet(uint32_t flag)
{
    return g_session.players[0]->flags->data[flag >> 3] & (1 << (flag & 7));
}
} // namespace

// 0x82549B78. With a scene frame recorded, moves the position and rotation out of the task's frame entry (0x6000 with
// id 0) into g_leftLevel's playerTransform; false, changing nothing, without either.
bool WorldPendingTask_MoveToPlayerFrame(const GameWorld* world, const WorldPendingTask* task, Vec4* position,
                          Vec4* rotation)
{
    if (!Level_IsShowdownTown(&world->assetId) || !g_leftLevel.hasPlayerTransform)
        return false;
    const WorldPendingTaskPlacement* frame = nullptr;
    auto* const end = InlineArray_End<const WorldPendingTaskPlacement>(task->placements);
    for (auto* entry = InlineArray_Begin<const WorldPendingTaskPlacement>(task->placements); entry < end; ++entry)
    {
        if (!(entry->elementIdAndKind & 0x1FFF) && (entry->elementIdAndKind & 0xE000) == 0x6000)
        {
            frame = entry;
            break;
        }
    }
    if (!frame)
        return false;

    const Matrix44& scene = g_leftLevel.playerTransform;
    const Vec4 sceneRotation = Quat_Normalize(Quat_FromMatrix(scene));
    Matrix44 from = Matrix44_RotationQuaternion(Quaternion_Decompress32(&frame->rotation));
    from.r[3] = Vec4{frame->position[0], frame->position[1], frame->position[2], 1.0f};
    const Matrix44 inverse = Matrix_Inverse(from);
    const Vec4 p = *position;
    Vec4 local{};
    local.x = p.x * inverse.r[0].x + p.y * inverse.r[1].x + p.z * inverse.r[2].x + inverse.r[3].x;
    local.y = p.x * inverse.r[0].y + p.y * inverse.r[1].y + p.z * inverse.r[2].y + inverse.r[3].y;
    local.z = p.x * inverse.r[0].z + p.y * inverse.r[1].z + p.z * inverse.r[2].z + inverse.r[3].z;
    const Vec4 frameRotation = Quaternion_Decompress32(&frame->rotation);
    position->x = local.x * scene.r[0].x + local.y * scene.r[1].x + local.z * scene.r[2].x + scene.r[3].x;
    position->y = local.x * scene.r[0].y + local.y * scene.r[1].y + local.z * scene.r[2].y + scene.r[3].y;
    position->z = local.x * scene.r[0].z + local.y * scene.r[1].z + local.z * scene.r[2].z + scene.r[3].z;
    position->w = local.x * scene.r[0].w + local.y * scene.r[1].w + local.z * scene.r[2].w + scene.r[3].w;
    const Vec4 inverseFrame{-frameRotation.x, -frameRotation.y, -frameRotation.z, frameRotation.w};
    // The rotation, then out of the task's frame, then into the scene's.
    *rotation = Quat_Multiply(sceneRotation, Quat_Multiply(inverseFrame, *rotation));
    return true;
}

namespace
{
// Type 18's params, what Collectable_CreateOrQueue reads past the avatar's.
struct LevelElementCollectableParams : AvatarParams
{
    int32_t kind;   // 0x1C0, the kind: 1 a collectable, 3 made at once, any other queued on the world slot
    uint32_t index; // 0x1C4
    uint8_t unk1C8[4];
    uint32_t places; // 0x1CC, the queued items World_RunElementLists hands over
};
} // namespace

// 0x82542050. Makes or queues the asset's object, where the world's pending task left the element if it did.
Object* Collectable_CreateAtSavedPlace(GameWorld* world, const AssetId* id, const Vec4* position, const float* angles,
                            uint32_t collectableId, uint16_t elementId, uint16_t linkedElementId, uint32_t gameRef, uint8_t staysAfterGame,
                            uint8_t placesByBase)
{
    float turn[3] = {angles[0], angles[1], angles[2]};
    Vec4 at = *position;
    int32_t placed = 0;
    if (const WorldPendingTask* const task = world->pendingTask)
    {
        const WorldPendingTaskPlacement* found = nullptr;
        auto* const end = InlineArray_End<const WorldPendingTaskPlacement>(task->placements);
        for (auto* entry = InlineArray_Begin<const WorldPendingTaskPlacement>(task->placements); entry < end; ++entry)
        {
            if (elementId == (entry->elementIdAndKind & 0x1FFF) && !(entry->elementIdAndKind & 0xE000))
            {
                found = entry;
                break;
            }
        }
        if (found)
        {
            at = Vec4{found->position[0], found->position[1], found->position[2], 0.0f}; // w is v45 | v77, taken as 0
            QuaternionToAngles(Quaternion_Decompress32(&found->rotation), turn);
            placed = 1;
        }
    }
    return Collectable_CreateOrQueue(world, id, &at, turn, collectableId, elementId, linkedElementId, gameRef, staysAfterGame, placesByBase, placed);
}

// 0x82542280. Kind 3 params make their object now; a collectable the player has is skipped, and any other kind is
// queued for World_RunElementLists.
Object* Collectable_CreateOrQueue(GameWorld* world, const AssetId* id, const Vec4* position,
                                   const float* angles, uint32_t collectableId, uint16_t elementId, uint16_t linkedElementId,
                                   uint32_t gameRef, uint32_t staysAfterGame, uint32_t placesByBase, int32_t placed)
{
    if (!*id)
        return nullptr;
    auto* const params = static_cast<LevelElementCollectableParams*>(Asset_AllocCopy(id));
    if (!params)
        return nullptr;
    Object* object = nullptr;
    const int32_t kind = params->kind;
    if (!Player_HasCollectable(g_session.players[0], kind, static_cast<int32_t>(collectableId), world->levelNumber))
    {
        if (kind == 3)
        {
            params->position[0] = position->x;
            params->position[1] = position->y;
            params->position[2] = position->z;
            params->anglesAndScale[0] = angles[0];
            params->anglesAndScale[1] = angles[1];
            params->anglesAndScale[2] = angles[2];
            params->worldAddress = Caff_Address(world);
            params->elementId = elementId;
            params->linkedElementId = linkedElementId;
            params->gameRef = gameRef;
            params->staysAfterGame = staysAfterGame;
            params->index = collectableId;
            params->places = 0;
            object = Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
        }
        else
        {
            CollectableQueue_Add(world->level->queuedCollectables, id, kind, static_cast<uint16_t>(collectableId),
                                                position, elementId, gameRef, staysAfterGame, placesByBase, placed);
        }
    }
    Mem_Free(params);
    return object;
}

// 0x82510510. Adds an item at the position to the queue's entry for the asset, making the entry if there's room
// among the eight; kind 2 numbers the items in order, others take the collectableId.
CollectablePlacement* CollectableQueue_Add(CollectableQueue* queue,
                                                                   const AssetId* id, int32_t kind, uint16_t collectableId,
                                                                   const Vec4* position, uint16_t elementId,
                                                                   uint32_t gameRef, uint32_t staysAfterGame, uint32_t placesByBase,
                                                                   int32_t placed)
{
    uint32_t index = 0;
    while (index < queue->entryCount && !Movie_SameAsset(&queue->entries[index].paramsId, id))
        ++index;
    if (index == std::size(queue->entries))
        return nullptr;
    QueuedCollectables& entry = queue->entries[index];
    if (!entry.placements)
    {
        entry.paramsId = *id;
        entry.placements = Array_Create(sizeof(CollectablePlacement), 25);
        entry.gameRef = gameRef;
        entry.staysAfterGame = staysAfterGame;
        ++queue->entryCount;
    }
    auto* const item = static_cast<CollectablePlacement*>(Array_Push(&entry.placements));
    uint32_t number = collectableId;
    if (kind == 2)
        number = static_cast<uint32_t>((reinterpret_cast<uint8_t*>(item) - entry.placements->begin) /
                                       entry.placements->elementSize);
    item->elementId = elementId;
    item->angleAndLower = placesByBase != 0;
    item->indexAndMoved = static_cast<uint16_t>((number << 1) | (placed != 0));
    item->position[0] = position->x;
    item->position[1] = position->y;
    item->position[2] = position->z;
    return item;
}

// 0x824F35B8, type 36. Once neededFlagName is set and while unlockFlagName isn't, makes the object where the world's
// pending task left it, then a second one from riderAsset while its flag isn't set.
void LevelElementComponentCrate_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementComponentCrate*>(element);
    if (!self->crateAsset)
        return;
    const uint32_t needed = FlagIndex(self->neededFlagName);
    const uint32_t done = FlagIndex(self->unlockFlagName);
    if (done && FlagSet(done))
        return;
    if (needed && !FlagSet(needed))
        return;
    if (!AssetExists(self->crateAsset))
        return;
    auto* params = static_cast<LevelElementComponentCrateParams*>(Asset_AllocCopy(&self->crateAsset));
    if (!params)
        return;

    AvatarParams_SetFromElement(params, element, world);
    if (WorldPendingTask* const task = world->pendingTask)
    {
        const WorldPendingTaskPlacement* found = nullptr;
        auto* const end = InlineArray_End<const WorldPendingTaskPlacement>(task->placements);
        for (auto* entry = InlineArray_Begin<const WorldPendingTaskPlacement>(task->placements); entry < end; ++entry)
        {
            if (element->id == (entry->elementIdAndKind & 0x1FFF) && !(entry->elementIdAndKind & 0xE000))
            {
                found = entry;
                break;
            }
        }
        if (found)
        {
            // w is v45 | v77, taken as 0.
            Vec4 position{found->position[0], found->position[1], found->position[2], 0.0f};
            Vec4 rotation = Quaternion_Decompress32(&found->rotation);
            if (found->ageAndInFrame & 0x8000)
                WorldPendingTask_MoveToPlayerFrame(world, task, &position, &rotation);
            params->position[0] = position.x;
            params->position[1] = position.y;
            params->position[2] = position.z;
            AvatarParams_SetAnglesFromQuat(params, &rotation);
        }
    }
    if (self->unk38)
        params->unk1C0 = self->unk38;
    if (done)
        std::memcpy(params->unlockFlagName, self->unlockFlagName, sizeof(params->unlockFlagName));
    if (self->usesTint)
        params->tintIndex = self->tintIndex;

    Object* const object = CreateFromParams(params);
    if (object)
    {
        if (element->sitsOnBase)
            Entity_PlaceByBase(object);
        HudIndicators_AddForElement(element, world, self->indicatorName, object);
        auto* const entity = reinterpret_cast<Entity*>(object);
        if (self->usesTint)
        {
            Entity_SetModelValue(entity, 15, 0, false);
            Entity_SetModelValue(entity, 16, 2, false);
            if (self->setsModelValue17)
                Entity_SetModelValue(entity, 17, 1, false);
        }
        else if (self->modelVariation <= 2)
        {
            Entity_SetModelValue(entity, 15, static_cast<uint8_t>(self->modelVariation + 1), false);
        }
        else
        {
            Entity_SetModelValue(entity, 16, 1, false);
        }

        const uint32_t secondDone = self->riderAsset ? FlagIndex(self->riderLeftFlagName) : 0;
        if (self->riderAsset && !(secondDone && FlagSet(secondDone)))
        {
            if (auto* const second = static_cast<LevelElementComponentCrateRiderParams*>(Asset_AllocCopy(&self->riderAsset)))
            {
                second->position[0] = element->position[0];
                second->position[1] = element->position[1];
                second->position[2] = element->position[2];
                second->anglesAndScale[0] = element->anglesAndScale[0];
                second->anglesAndScale[1] = element->anglesAndScale[1];
                second->anglesAndScale[2] = element->anglesAndScale[2];
                second->worldAddress = Caff_Address(world);
                second->leftFlag = secondDone;
                second->seat = Caff_Address(object);
                CreateFromParams(second);
                Mem_Free(second);
            }
        }
    }
    Mem_Free(params);
}

// 0x824F6040, type 37.
void LevelElementWarpPad_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementWarpPad*>(element);
    if (!self->objectAsset)
        return;
    auto* params = static_cast<LevelElementWarpPadParams*>(Asset_AllocCopy(&self->objectAsset));
    if (!params)
        return;

    AvatarParams_SetFromElement(params, element, world);
    params->padId = self->padId;
    params->unk1C4 = self->unk3C;
    CreateFromParams(params);
    Mem_Free(params);
}

// 0x824F3BF8, type 38. Adds an entry at the element to the level's 0x471C array.
void LevelElementDialogEvent_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementDialogEvent*>(element);
    const Vec4 position = LoadPoint(element->position);
    auto* entry = static_cast<LevelElementDialogEventEntry*>(InlineArray_Push(&world->level->dialogEvents));
    entry->interval = self->interval;
    entry->gameRef = element->gameRef;
    entry->eventDuration = self->lifeTime;
    entry->eventRadius = self->hearingRange;
    entry->waitTimer = 0.0f;
    entry->dialogId = self->dialogAsset;
    entry->nextEventTimer = self->interval;
    entry->position = position;
}

// 0x824F5138, type 40.
void LevelElementTightrope_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementTightrope*>(element);
    if (!element->linkedElementId)
        return;
    LevelElement* target = LevelElements_FindById(Elements(world), element->linkedElementId);
    if (!target)
        return;

    LevelTubes_Add(&world->level->vehicleParams, self->hasNoTube, &self->tubeTexture, LoadPoint(element->position),
                              LoadPoint(target->position));
}

// 0x82531D40. Havok's shortest-arc rotation: none for nearly equal directions, a half turn about a perpendicular
// for nearly opposite ones.
void Quaternion_FromTwoVectors(Vec4* out, const Vec4& from, const Vec4& to)
{
    constexpr float kParallel = 0.99999f;       // flt_82109CE0
    constexpr float kOpposite = -0.99999f;      // flt_82109CE4
    constexpr float kNearlyOpposite = -0.999f;  // flt_82109CE8
    const float dot = from.x * to.x + from.y * to.y + from.z * to.z;
    if (!(dot <= kParallel))
    {
        *out = Vec4{0.0f, 0.0f, 0.0f, 1.0f}; // unk_8204F930
        return;
    }
    if (dot < kOpposite)
    {
        hkVector4_setPerpendicularNormalized(out, &from);
        return;
    }
    const Vec4 axis{from.y * to.z - from.z * to.y, from.z * to.x - from.x * to.z, from.x * to.y - from.y * to.x, 0.0f};
    const float w = std::sqrt((dot + 1.0f) * 0.5f);
    const float half = 0.5f / w;
    float scale = half;
    if (dot < kNearlyOpposite)
    {
        const float sine = std::sqrt(w * w - dot);
        const float length = std::sqrt(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
        scale = sine * w * 2.0f / length * half;
    }
    *out = Vec4{axis.x * scale, axis.y * scale, axis.z * scale, w};
}

// 0x82531E80. Adds a fixed capsule of radius 0.5 from one point to the other, with a tube over it unless noTube is
// set.
void LevelTubes_Add(LevelTubes* block, uint32_t noTube, const AssetId* texture,
                               const Vec4& from, const Vec4& to)
{
    constexpr uint32_t kFilterInfo = 23;
    constexpr int8_t kMotionFixed = 7;
    constexpr int32_t kShapeSize = 0x40;
    constexpr int32_t kShapeMemoryClass = 39;
    constexpr int32_t kBodySize = 0x200;
    constexpr int32_t kBodyMemoryClass = 45;
    constexpr float kRadius = 0.5f; // flt_82000B88
    constexpr Vec4 kAlong{kVecUnitZ.x, kVecUnitZ.y, kVecUnitZ.z, kVecUnitZ.w}; // v71
    auto* const entry = static_cast<LevelTube*>(InlineArray_Push(&block->tubes));
    entry->from = from;
    entry->to = to;
    entry->tube = noTube ? nullptr : new TightropeEffect(block->world, texture, from, to);
    const Vec4 span = Sub(from, to);
    const float length = std::sqrt(span.x * span.x + span.y * span.y + span.z * span.z);
    const float inverse = 1.0f / length;
    const Vec4 direction = Scale(Sub(to, from), inverse);
    Vec4 rotation;
    Quaternion_FromTwoVectors(&rotation, kAlong, direction);

    void* const shapeMemory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kShapeSize, kShapeMemoryClass);
    static_cast<HavokReferencedObject*>(shapeMemory)->memSizeAndFlags = kShapeSize;
    HavokReferencedObject* const shape =
        hkpCapsuleShape_ctor(shapeMemory, Vec4{0.0f, 0.0f, length, 0.0f}, Vec4{0.0f, 0.0f, 0.0f, 0.0f}, kRadius);
    HavokRigidBodyCinfo info;
    hkpRigidBodyCinfo_ctor(&info);
    info.collisionFilterInfo = kFilterInfo;
    info.motionType = kMotionFixed;
    info.position = from;
    info.materialAndLimits[2] = 0.0f;
    info.shape = shape;
    info.materialAndLimits[3] = 1.0f;
    info.contactShapeKeyCount = 2;
    info.rotation = rotation;
    void* const bodyMemory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kBodySize, kBodyMemoryClass);
    static_cast<HavokReferencedObject*>(bodyMemory)->memSizeAndFlags = kBodySize;
    entry->body = hkpRigidBody_ctorWithCinfo(bodyMemory, &info);
    HavokEntity_SetUserData(entry->body, block->world->background);
    WorldPhysics_AddBody(&block->world->physics, entry->body, 0);
    hkReferencedObject_removeReference(shape);
}

// 0x824F3DD0, type 41. Adds a cylinder at the element to the world's 0x668 array.
void LevelElementCylinderVolume_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementCylinderVolume*>(element);
    const Vec4 position = LoadPoint(element->position);
    auto* entry = static_cast<LevelElementCylinderVolumeEntry*>(InlineArray_Push(&world->cylinders.cylinders));
    entry->height = self->height;
    entry->radius = self->radius;
    entry->radiusSquared = self->radius * self->radius;
    entry->unk20 = self->unk34;
    entry->elementId = element->id;
    entry->base = position;
    entry->cylindersAddress = Caff_Address(&world->cylinders);
    entry->kindBits = self->kindBits;
    entry->gameRef = element->gameRef;
    entry->center = Vec4{position.x, self->height * 0.5f + position.y, position.z, 0.0f};
}

// 0x824F3F00, type 42. Makes a "jinjo_house" and tints it with the element's colour.
void LevelElementJinjoHouse_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementJinjoHouse*>(element);
    AssetId id;
    if (!NamedAssets_Find("jinjo_house", &id))
        return;
    auto* params = static_cast<AvatarParams*>(Asset_AllocCopy(&id));
    if (!params)
        return;

    AvatarParams_SetFromElement(params, element, world);
    std::memcpy(params->tagName, self->tagName, sizeof(params->tagName));
    auto* const house = reinterpret_cast<Entity*>(CreateFromParams(params));
    if (house && house->model)
    {
        const auto* const model = reinterpret_cast<const ModelInstance*>(house->model);
        RenderGraphInstance_SetTint(model->renderGraph, 0, ColorChannel(self->houseColor, 24), ColorChannel(self->houseColor, 16),
                                    ColorChannel(self->houseColor, 8));
    }
    Mem_Free(params);
}

// 0x824F3FE8, type 43. Makes a "jinjo_lockup".
void LevelElementJinjoLockup_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementJinjoLockup*>(element);
    AssetId id;
    if (!NamedAssets_Find("jinjo_lockup", &id))
        return;
    auto* params = static_cast<LevelElementJinjoLockupParams*>(Asset_AllocCopy(&id));
    if (!params)
        return;

    AvatarParams_SetFromElement(params, element, world);
    std::memcpy(params->tagName, self->tagName, sizeof(params->tagName));
    params->lockupDialog = self->lockupDialog;
    CreateFromParams(params);
    Mem_Free(params);
}

// 0x824F4070, type 44.
void LevelElementTaggedObject_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementTaggedObject*>(element);
    if (!self->objectAsset)
        return;
    auto* params = static_cast<AvatarParams*>(Asset_AllocCopy(&self->objectAsset));
    if (!params)
        return;

    AvatarParams_SetFromElement(params, element, world);
    std::memcpy(params->tagName, self->tagName, sizeof(params->tagName));
    CreateFromParams(params);
    Mem_Free(params);
}

// 0x824F4A70
void LevelElement45_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElement45*>(element);
    if (!self->objectAsset || !AssetExists(self->objectAsset))
        return;

    auto* params = static_cast<Element45Params*>(Asset_AllocCopy(&self->objectAsset));
    params->unk2FC = self->unk3C;
    AvatarParams_SetFromElement(params, element, world);
    CreateFromParams(params);
    Mem_Free(params);
}

// 0x824F39E8, type 11. Adds an entry for the element's facing box to the level's 0x4734 array; its grid entry is filled
// in by TownsfolkSpots_AddToGrid.
void LevelElementTownsfolkSpot_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    constexpr float kQuarterTurn = 1.5707964f; // flt_82109808
    auto* self = static_cast<LevelElementTownsfolkSpot*>(element);
    InlineArray& entries = world->level->townsfolkSpots.spots;

    LevelTownsfolkSpot entry{};
    const Vec4 facing = Vector3_MoveAlongYaw(Vec4{}, element->anglesAndScale[1], 1.0f);
    const Vec4 side = Vector3_RotateAboutY(facing, kQuarterTurn);
    entry.kind = self->kind;
    entry.position = Vec4{element->position[0], element->position[1], element->position[2], 0.0f};
    entry.facing = facing;
    entry.halfDepth = Scale(facing, self->depth * 0.5f);
    entry.halfWidth = Scale(side, self->width * 0.5f);
    entry.width = self->width;
    entry.depth = self->depth;
    entry.unk68 = self->unk40;
    entry.capacity = self->maxUsers;
    std::memcpy(InlineArray_Push(&entries), &entry, entries.elementSize);
}

// 0x82514D38. Puts each entry's unit box in the world's grid; kinds 5 and up keep the previous entry's centre.
void TownsfolkSpots_AddToGrid(TownsfolkSpots* block)
{
    const Vec4 kHalfExtent{1.0f, 1.0f, 1.0f, 0.0f};
    ObjectGrid* const grid = &block->world->objectGrid;
    Vec4 centre{};
    auto* entry = reinterpret_cast<LevelTownsfolkSpot*>(block->spots.data);
    auto* const end = reinterpret_cast<LevelTownsfolkSpot*>(block->spots.end);
    for (; entry < end; ++entry)
    {
        if (entry->kind < 2)
            centre = entry->position;
        else if (entry->kind < 5)
            centre = Add(entry->position, entry->halfDepth);
        entry->center = centre;
        ObjectGridEntry* const gridEntry = &entry->gridEntry;
        ObjectGridEntry_Init(gridEntry, entry);
        gridEntry->typeBits |= 0x200;
        gridEntry->min = Sub(entry->position, kHalfExtent);
        gridEntry->max = Add(entry->position, kHalfExtent);
        gridEntry->skipsAutoUpdate = 1;
        ObjectGrid_UpdateEntry(grid, gridEntry);
    }
    block->isInGrid = 1;
}

// 0x82515580. Moves the entry's locator to its model's frame, then takes the entry's position and facing from it.
void TownsfolkSpots_PlaceSpotByLocator(TownsfolkSpots* block, LevelTownsfolkSpot* entry)
{
    constexpr float kQuarterTurn = 1.5707964f; // flt_82109808
    Effect* const locator = entry->locator;
    if (const TownsfolkSpotFollow* follow = entry->follow)
    {
        ModelInstance* const model = follow->model;
        Matrix44 m = *Matrix4_GetIdentity();
        if (ModelInstance_GetBoneCount(reinterpret_cast<void**>(model)) > 1)
        {
            const auto* bones = static_cast<const EntityBones*>(model->boneSlots[block->world->frameIndex]);
            EntityBones_GetMatrix(&m, bones, 1);
        }
        locator->transformChanged = 1;
        locator->transform = Matrix44_Multiply(m, *follow->frame);
        EffectInstance_UpdatePlacement(locator->instance, block->world, true);
    }
    entry->position = locator->placedPosition;
    entry->facing = locator->placedAxis;
    entry->halfDepth = Scale(entry->facing, entry->depth * 0.5f);
    entry->halfWidth = Scale(Vector3_RotateAboutY(entry->facing, kQuarterTurn), entry->width * 0.5f);
}

// 0x821EC0A0. Refreshes the entry: kind 1 its half extents, kind 2 its locator, and kinds 2 and 5 up its grid box.
void TownsfolkSpots_UpdateSpot(TownsfolkSpots* block, LevelTownsfolkSpot* entry)
{
    constexpr float kQuarterTurn = 1.5707964f; // flt_82109808
    const Vec4 kHalfExtent{1.0f, 1.0f, 1.0f, 0.0f};
    const uint32_t kind = entry->kind;
    if (kind == 0 || kind == 3 || kind == 4)
        return;
    if (kind == 1)
    {
        entry->halfDepth = Scale(entry->facing, entry->depth * 0.5f);
        entry->halfWidth = Scale(Vector3_RotateAboutY(entry->facing, kQuarterTurn), entry->width * 0.5f);
        return;
    }
    if (kind == 2)
        TownsfolkSpots_PlaceSpotByLocator(block, entry);
    entry->gridEntry.min = Sub(entry->position, kHalfExtent);
    entry->gridEntry.max = Add(entry->position, kHalfExtent);
    ObjectGrid_UpdateEntry(&block->world->objectGrid, &entry->gridEntry);
}

// 0x8221C7A8. The entry's box: its yawed footprint, from the floor at its position up to its height.
void LevelElementFillerRegionEntry_GetBounds(const LevelElementFillerRegionEntry* entry, Vec4* min, Vec4* max)
{
    constexpr float kQuarterTurn = 1.5707964f; // flt_82109808
    const Vec4 facing = Vector3_MoveAlongYaw(Vec4{}, entry->angles[1], 1.0f);
    const Vec4 side = Vector3_RotateAboutY(facing, kQuarterTurn);
    Vec4 depth = Scale(facing, entry->depth * 0.5f);
    Vec4 width = Scale(side, entry->width * 0.5f);
    for (Vec4* half : {&depth, &width})
    {
        if (half->x > 0.0f)
            half->x = -half->x;
        if (half->z > 0.0f)
            half->z = -half->z;
    }
    Vec4 low = Add(depth, width);
    low.y = 0.0f;
    Vec4 high{-low.x, -low.y, -low.z, -low.w};
    high.y = entry->height;
    *min = Add(low, entry->position);
    *max = Add(high, entry->position);
}

// 0x82510658. Takes the level's time of day settings, scales each entry's maxCount by them and puts the entries in
// the world's grid. The Xbox doesn't check that the asset loaded.
void LevelFillers_ApplyTimeOfDaySettings(LevelFillers* block)
{
    struct TimeOfDaySettings
    {
        uint8_t unk00[8];
        int32_t maxFillers; // 0x08
        float countScale;   // 0x0C
        uint8_t unk10[0x40];
    };
    static_assert(sizeof(TimeOfDaySettings) == 0x50);

    const int32_t index = block->world->level->timeOfDayIndex;
    AssetId id = 0;
    if (NamedAssets_Find("timeofdaysettings", &id))
    {
        void* const data = Asset_Get(&id, 0);
        const TimeOfDaySettings& settings = static_cast<const TimeOfDaySettings*>(data)[index];
        block->maxFillers = settings.maxFillers;
        block->countScale = settings.countScale;
        Asset_Release(data);
    }

    ObjectGrid* const grid = &block->world->objectGrid;
    auto* entry = reinterpret_cast<LevelElementFillerRegionEntry*>(block->regions.data);
    auto* const end = reinterpret_cast<LevelElementFillerRegionEntry*>(block->regions.end);
    for (; entry < end; ++entry)
    {
        const float scaled = static_cast<float>(entry->maxCount) * block->countScale;
        entry->maxCount = static_cast<int32_t>(static_cast<float>(static_cast<int64_t>(scaled)));
        Vec4 min;
        Vec4 max;
        LevelElementFillerRegionEntry_GetBounds(entry, &min, &max);
        ObjectGridEntry* const gridEntry = &entry->gridEntry;
        ObjectGridEntry_Init(gridEntry, entry);
        gridEntry->typeBits |= 0x400;
        gridEntry->min = min;
        gridEntry->max = max;
        gridEntry->skipsAutoUpdate = 1;
        ObjectGrid_UpdateEntry(grid, gridEntry);
    }
    block->isInGrid = 1;
}

namespace
{
// vctsxs: toward zero, saturated, and 0 for a NaN.
int32_t ToIntSaturated(float value)
{
    if (value != value)
        return 0;
    if (value >= 2147483648.0f)
        return INT32_MAX;
    if (value <= -2147483648.0f)
        return INT32_MIN;
    return static_cast<int32_t>(value);
}

// fctiwz: likewise, but a NaN gives the most negative value.
int32_t ToIntTruncated(float value)
{
    return value != value ? INT32_MIN : ToIntSaturated(value);
}

// The Xbox's branch-free absolute value, which leaves the most negative value as it is.
int32_t AbsWrapped(int32_t value)
{
    const uint32_t sign = static_cast<uint32_t>(value >> 31);
    return static_cast<int32_t>((static_cast<uint32_t>(value) ^ sign) - sign);
}

// A game point as the navigation takes it: z, x and y, scaled by 100 (w gets x).
Vec4 ToNavigation(const Vec4& v)
{
    return Vec4{v.z * 100.0f, v.x * 100.0f, v.y * 100.0f, v.x * 100.0f};
}
} // namespace

// 0x82368110. Inclusive in x, y and z.
bool Aabb_ContainsPointMinMax(const float* point, const float* min, const float* max)
{
    if (point[0] < min[0] || point[1] < min[1] || point[2] < min[2])
        return false;
    if (point[0] > max[0] || point[1] > max[1] || point[2] > max[2])
        return false;
    return true;
}

// 0x82204F20. The navigation position at the point, raised by 30 first; out of range gives cell -1.
PathEnginePosition NavigationSetup_FindPositionBelow(const NavigationSetup* setup, const Vec4& point)
{
    constexpr int32_t kRange = 1500000;
    int32_t coords[3] = {ToIntSaturated(point.x), ToIntSaturated(point.y), ToIntSaturated(point.z)};
    coords[2] += 30;
    if (AbsWrapped(coords[0]) >= kRange || AbsWrapped(coords[1]) >= kRange)
        return PathEnginePosition{0, 0, -1};
    return PathEngineMesh_GetPositionBelow(setup->mesh, coords);
}

// 0x8236E830. The corners of the box with half sides a and b about the origin, as navigation pairs.
void Navigation_GetBoxCorners(const Vec4* a, const Vec4* b, int32_t* corners)
{
    const Vec4 minusA{-a->x, -a->y, -a->z, -a->w};
    const Vec4 points[4] = {Sub(minusA, *b), Add(minusA, *b), Add(*a, *b), Sub(*a, *b)};
    for (int32_t i = 0; i < 4; ++i)
    {
        const Vec4 point = ToNavigation(points[i]);
        corners[i * 2] = ToIntTruncated(point.x);
        corners[i * 2 + 1] = ToIntTruncated(point.y);
    }
}

// 0x8236E348. The game point at a navigation position, at the mesh's height there; w repeats z.
Vec4 NavigationSetup_ToWorldPosition(const NavigationSetup* setup, const PathEnginePosition* position)
{
    constexpr float kScale = 0.01f; // flt_821051C0
    const float height = PathEngineMesh_GetHeightAt(setup->mesh, position);
    const float x = static_cast<float>(position->x);
    const float y = static_cast<float>(position->y);
    return Vec4{y * kScale, height * kScale, x * kScale, x * kScale};
}

// 0x821F47C0. The local entity's position with the block's usesPlayerPosition set, else its camera's if it has one.
bool LevelFillers_GetViewerPosition(const LevelFillers* block, Vec4* out)
{
    const Entity* const entity = World_GetLocalPlayerActor(block->world);
    if (!entity)
        return false;
    if (block->usesPlayerPosition)
    {
        *out = entity->position;
        return true;
    }
    if (!entity->camera)
        return false;
    *out = entity->camera->camera.position;
    return true;
}

// 0x82510D08. Whether the point is in the entry's turned box, grown by the margin on each side. The Xbox's last
// matrix row comes from a vector register it doesn't set here; taken as (0, 0, 0, 1).
bool LevelElementFillerRegionEntry_ContainsPoint(const LevelElementFillerRegionEntry* entry, const Vec4& margin, const Vec4& point)
{
    float sa;
    float ca;
    float sb;
    float cb;
    float sc;
    float cc;
    Math_SinCos(entry->angles[0], &sa, &ca);
    Math_SinCos(entry->angles[1], &sb, &cb);
    Math_SinCos(entry->angles[2], &sc, &cc);
    const Matrix44 transform{{{sb * sa * sc + cc * cb, sc * ca, sc * cb * sa - cc * sb, 0.0f},
                              {sb * sa * cc - sc * cb, cc * ca, sc * sb + cc * cb * sa, 0.0f},
                              {sb * ca, -sa, cb * ca, 0.0f},
                              {entry->position.x, entry->position.y, entry->position.z, 1.0f}}};
    const Matrix44 inverse = Matrix_Inverse(transform);
    const Vec4 local{point.x * inverse.r[0].x + (point.y * inverse.r[1].x + (point.z * inverse.r[2].x + inverse.r[3].x)),
                     point.x * inverse.r[0].y + (point.y * inverse.r[1].y + (point.z * inverse.r[2].y + inverse.r[3].y)),
                     point.x * inverse.r[0].z + (point.y * inverse.r[1].z + (point.z * inverse.r[2].z + inverse.r[3].z)),
                     point.x * inverse.r[0].w + (point.y * inverse.r[1].w + (point.z * inverse.r[2].w + inverse.r[3].w))};
    const Vec4 min{entry->width * -0.5f - margin.x, -margin.y, entry->depth * -0.5f - margin.z, -margin.w};
    const Vec4 max{-min.x, entry->height + margin.x, -min.z, -min.w};
    return Aabb_ContainsPointMinMax(&local.x, &min.x, &max.x);
}

// 0x82510A18. A free navigation spot in the entry's box, trying 5 times; out is the point there, just above the
// entry's height.
bool LevelFillers_FindFreePlace(LevelFillers* block, const LevelElementFillerRegionEntry* entry, Vec4* out)
{
    constexpr int32_t kAttempts = 5;
    constexpr int32_t kSearchRange = 300;
    const NavigationSetup* const setup = block->world->navigation.setup;
    if (!setup)
        return false;
    const PathEnginePosition centre = NavigationSetup_FindPositionBelow(setup, ToNavigation(entry->position));
    if (centre.cell <= -1)
        return false;

    PathEngineContext* const context = setup->contexts[0];
    const Vec4 facing = Vector3_MoveAlongYaw(Vec4{}, entry->angles[1], 1.0f);
    const Vec4 depth = Scale(facing, entry->depth * 0.5f);
    const Vec4 side = Vector3_RotateAboutY(facing, kHalfPi);
    const Vec4 width = Scale(side, entry->width * 0.5f);
    int32_t corners[8];
    Navigation_GetBoxCorners(&depth, &width, corners);
    for (int32_t attempt = 0; attempt < kAttempts; ++attempt)
    {
        PathEnginePosition position = PathEngineMesh_GetRandomPositionInQuad(setup->mesh, context, &centre, corners, 0);
        if (position.cell <= -1)
            continue;
        position = PathEngineMesh_FindClosestFreePosition(setup->mesh, setup->shapes[2], context, &position, kSearchRange);
        if (position.cell > -1)
        {
            *out = NavigationSetup_ToWorldPosition(setup, &position);
            out->y = entry->position.y + 0.1f;
            return true;
        }
    }
    return false;
}

// 0x82510858. Places a random id from the entry's list at a free spot in its box with a random yaw, while the
// block is under its limit. An empty list returns without releasing the asset, as on the Xbox.
bool LevelFillers_QueueRandomFiller(LevelFillers* block, LevelElementFillerRegionEntry* entry, int32_t unk)
{
    constexpr float kTwoPi = 6.28318548f; // flt_8210987C
    if (block->placedFillers.count >= static_cast<uint32_t>(block->maxFillers) || !entry->fillerListId)
        return false;
    const auto* const ids = static_cast<const uint32_t*>(Asset_Get(&entry->fillerListId, 0));
    if (!ids)
        return false;
    int32_t count = 0;
    while (ids[count])
        ++count;
    if (!count)
        return false;
    const uint32_t id = ids[ToIntTruncated(RandomUnit() * static_cast<float>(count))];
    Asset_Release(const_cast<uint32_t*>(ids));

    Vec4 position;
    if (!LevelFillers_FindFreePlace(block, entry, &position))
        return false;
    FillerPlacement placed{};
    placed.assetId = id;
    placed.position = position;
    placed.angles[0] = 0.0f;
    placed.angles[1] = RandomUnit() * kTwoPi;
    placed.angles[2] = 0.0f;
    placed.region = entry;
    placed.unk30 = unk;
    std::memcpy(InlineArray_Push(&block->queuedFillers), &placed, block->queuedFillers.elementSize);
    ++entry->placedCount;
    block->stepsSinceQueued = 0;
    return true;
}

// 0x82510780. Marks the entries whose box holds the position, the local entity's when null, and fills those up
// to their limit, trying twice that many times.
void LevelFillers_FillRegionsAround(LevelFillers* block, const Vec4* position)
{
    Vec4 point;
    if (position)
        point = *position;
    else if (!LevelFillers_GetViewerPosition(block, &point))
        return;

    auto* const end = InlineArray_End<LevelElementFillerRegionEntry>(block->regions);
    for (auto* entry = InlineArray_Begin<LevelElementFillerRegionEntry>(block->regions); entry < end; ++entry)
    {
        const float margin = entry->fillMargin;
        entry->playerInside = LevelElementFillerRegionEntry_ContainsPoint(entry, Vec4{margin, margin, margin, margin}, point);
        if (!entry->playerInside || entry->placedCount >= entry->maxCount)
            continue;
        for (int32_t tries = entry->maxCount * 2; tries > 0; --tries)
        {
            LevelFillers_QueueRandomFiller(block, entry, 1);
            if (entry->placedCount >= entry->maxCount)
                break;
        }
    }
}

// 0x821BD8F8. Spawns the queued fillers while the block is under its limit, dropping each from the queue; one with
// something within 2 of the point 2 above it is taken off its entry's count instead.
void LevelFillers_SpawnQueued(LevelFillers* fillers)
{
    constexpr float kClearance = 2.0f; // flt_820FF0B0
    constexpr uint32_t kOverlapMask = 4;
    for (auto* placed = InlineArray_Begin<FillerPlacement>(fillers->queuedFillers);
         placed < InlineArray_End<FillerPlacement>(fillers->queuedFillers);
         InlineArray_RemoveUnordered(&fillers->queuedFillers, placed))
    {
        if (fillers->placedFillers.count >= static_cast<uint32_t>(fillers->maxFillers))
            break;
        Vec4 point = placed->position;
        point.y += kClearance;
        WorldQuery* const query = WorldQueries_ClaimQuery(fillers->world->queries);
        const int32_t blocked = WorldQuery_SphereOverlap(query, &point, kClearance, kOverlapMask, 0, 1);
        query->ignored.end = query->ignored.data;
        query->ignored.count = 0;
        query->world->objectGrid.slotsInUse[query->slot] = 0;
        if (blocked)
        {
            --placed->region->placedCount;
            continue;
        }
        Object* const object = World_SpawnObjectFromAssetUnscaled(fillers->world, &placed->position, placed->angles,
                                                                  &placed->assetId, nullptr, nullptr, 0, 0, 0);
        reinterpret_cast<Entity*>(object)->isFiller = 1;
        const PlacedFiller pair{object, placed->region};
        std::memcpy(InlineArray_Push(&fillers->placedFillers), &pair, fillers->placedFillers.elementSize);
    }
}

// 0x824F51D0, type 47. Adds an entry at the element to the level's 0x4784 array.
void LevelElementFillerRegion_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementFillerRegion*>(element);
    InlineArray& entries = world->level->fillers.regions;
    LevelElementFillerRegionEntry entry{};
    entry.dialogIndex = self->dialogIndex;
    entry.position = LoadPoint(element->position);
    entry.angles[0] = 0.0f;
    entry.angles[1] = element->anglesAndScale[1];
    entry.angles[2] = 0.0f;
    entry.width = self->width;
    entry.depth = self->depth;
    entry.height = self->height;
    entry.fillMargin = self->fillMargin;
    entry.roamMargin = self->spotMargin;
    entry.playerInside = 0;
    entry.maxCount = self->maxPlaced;
    entry.unk4C = 10.0f;
    entry.fillerListId = self->objectAssets;
    std::memcpy(InlineArray_Push(&entries), &entry, entries.elementSize);
}

// 0x824F4F00, type 48.
void LevelElementCourseAvatar_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementCourseAvatar*>(element);
    if (self->checkpointBits || !self->objectAsset)
        return;

    auto* params = static_cast<AvatarParams*>(Asset_AllocCopy(&self->objectAsset));
    params->modelVariant = self->modelVariant;
    AvatarParams_SetFromElement(params, element, world);
    CreateFromParams(params);
    Mem_Free(params);
}

namespace
{
// A record of the "commonshop_jolly" asset; a zero type ends the list.
struct ShopRecord
{
    int32_t kind;        // 0x00, the type; 7 is an item
    uint32_t recordSize; // 0x04, the record's size
    uint8_t unk08[0x29];
    char boughtFlagName[0x43]; // 0x31, the flag that marks the item bought
    uint32_t price;            // 0x74, the counter 57 value it needs
};
constexpr int32_t kShopItem = 7;
constexpr int32_t kShopCounter = 57;
} // namespace

// 0x82554198. Whether the first player can afford an item they haven't bought; flag bits go from the low bit up.
bool JollyShop_HasAffordableItem()
{
    Profile* player = g_session.players[0];
    const auto have = static_cast<uint32_t>(player->counters[kShopCounter]);
    AssetId id;
    NamedAssets_Find("commonshop_jolly", &id);
    auto* records = static_cast<uint8_t*>(Asset_Get(&id, 1));

    bool found = false;
    for (auto* record = reinterpret_cast<const ShopRecord*>(records); record->kind;
         record = reinterpret_cast<const ShopRecord*>(reinterpret_cast<const uint8_t*>(record) + record->recordSize))
    {
        if (record->kind != kShopItem || have < record->price)
            continue;
        const int32_t index = WorldChallenges_FindSortedName(
            static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1, g_gameStateDefinition.flagNames + 1,
            record->boughtFlagName);
        const uint32_t flag = index == -1 ? 0 : static_cast<uint32_t>(index) + 1;
        if (!(player->flags->data[flag >> 3] & (1 << (flag & 7))))
        {
            found = true;
            break;
        }
    }
    Asset_Release(records);
    return found;
}

// 0x824F4BA0, type 49. Makes the object here or, by chance, at an element further along the linkedElementId chain.
void LevelElementChanceObject_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementChanceObject*>(element);
    if (!self->objectAsset)
        return;
    auto* params = static_cast<AvatarParams*>(Asset_AllocCopy(&self->objectAsset));
    if (!params)
        return;

    if (!self->needsAffordableItem || JollyShop_HasAffordableItem())
    {
        LevelElementLists* lists = Elements(world);
        float roll = RandomUnit();
        uint16_t id = element->id;
        bool place = true;
        while (!(roll < self->placeChance))
        {
            roll -= self->placeChance;
            LevelElement* at = LevelElements_FindById(lists, id);
            id = at ? at->linkedElementId : 0;
            if (!id)
            {
                place = false;
                break;
            }
        }
        if (place)
        {
            AvatarParams_SetFromElement(params, LevelElements_FindById(lists, id), world);
            CreateFromParams(params);
        }
    }
    Mem_Free(params);
}

// 0x8236EA30. Without a cell both must lack one; otherwise cell and both coordinates must match.
bool PathEnginePosition_Equals(const PathEnginePosition* a, const PathEnginePosition* b)
{
    if (a->cell == -1)
        return b->cell == -1;
    return a->cell == b->cell && a->x == b->x && a->y == b->y;
}

// 0x82397228. Adds an off-mesh connection from one point to the other to the job's list; when the mesh holds its
// connections already, the one between the two end points is looked up instead.
void WorldNavigation_AddLink(WorldNavigation* job, uint32_t kind, float penalty, uint32_t gameRef, const Vec4& from,
                               const Vec4& to)
{
    constexpr float kNavigationScale = 100.0f; // flt_82000AD8
    NavigationLink link{};
    link.start = from;
    link.end = to;
    link.connectionIndex = -1;
    link.kind = kind;
    link.penalty = static_cast<int32_t>(penalty * kNavigationScale);
    link.gameRef = gameRef;
    NavigationSetup* const setup = job->meshOwner->setup;
    const PathEnginePosition start = NavigationSetup_FindPositionBelow(setup, ToNavigation(from));
    const PathEnginePosition end = NavigationSetup_FindPositionBelow(setup, ToNavigation(to));
    if (start.cell <= -1 || end.cell <= -1)
        return;
    PathEngineMesh* const mesh = setup->mesh;
    if (job->meshOwner->isPreprocessed)
    {
        const int32_t count = PathEngineMesh_GetConnectionCount(mesh);
        for (int32_t i = 0; i < count; ++i)
        {
            int32_t first = 0;
            int32_t second = 0;
            int32_t cost = 0;
            PathEngineMesh_GetConnection(mesh, i, &first, &second, &cost);
            const PathEnginePosition a = PathEngineMesh_GetEndPoint(mesh, first);
            const PathEnginePosition b = PathEngineMesh_GetEndPoint(mesh, second);
            if (PathEnginePosition_Equals(&a, &start) && PathEnginePosition_Equals(&b, &end))
            {
                link.connectionIndex = i;
                break;
            }
        }
        if (link.connectionIndex < 0)
            return;
    }
    else
    {
        int32_t first = -1;
        int32_t second = -1;
        const int32_t count = PathEngineMesh_GetEndPointCount(mesh);
        for (int32_t i = 0; i < count; ++i)
        {
            const PathEnginePosition point = PathEngineMesh_GetEndPoint(mesh, i);
            if (PathEnginePosition_Equals(&point, &start))
                first = i;
            else if (PathEnginePosition_Equals(&point, &end))
                second = i;
            if (first >= 0 && second >= 0)
                break;
        }
        if (first < 0)
            first = PathEngineMesh_AddEndPoint(mesh, &start);
        if (second < 0)
            second = PathEngineMesh_AddEndPoint(mesh, &end);
        link.connectionIndex = PathEngineMesh_AddConnection(mesh, first, second, link.penalty);
        if (link.connectionIndex < 0)
            return;
    }
    std::memcpy(InlineArray_Push(&job->links), &link, job->links.elementSize);
}

// 0x82364C30, type 50. Links the element and its linkedElementId element both ways, each from the side with linksOnward
// set.
void LevelElementNavigationLink_Run(LevelElement* element, GameWorld* world, uint32_t)
{
    auto* self = static_cast<LevelElementNavigationLink*>(element);
    if (!element->linkedElementId)
        return;

    auto* other = static_cast<LevelElementNavigationLink*>(LevelElements_FindById(Elements(world), element->linkedElementId));
    // The positions are loaded with w from v77, zero.
    const Vec4 here{element->position[0], element->position[1], element->position[2], 0.0f};
    const Vec4 there{other->position[0], other->position[1], other->position[2], 0.0f};
    if (self->linksOnward)
        WorldNavigation_AddLink(&world->navigation, self->linkKind, self->linkPenalty, element->gameRef, here, there);
    if (other->linksOnward)
        WorldNavigation_AddLink(&world->navigation, other->linkKind, other->linkPenalty, other->gameRef, there, here);
}
