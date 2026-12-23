#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/entity_phantom.h"
#include "game/objects.h"
#include "game/state_attack.h"
#include "game/worlds.h"

class WindFunnelEffect; // 0x82113DA4

// Nutty Acres' own avatars and props; Mr Patch is in game/avatars_nutty_acres_mr_patch.h. Each one's fields go on
// from its entity's.

constexpr int32_t kObjMsgAvatarSuckUpQuery = 62;               // objMsgId_Avatar_SuckUpQuery
constexpr int32_t kObjMsgActorStandingOnSolidObject = 103;     // objMsgId_Actor_StandingOnSolidObject
constexpr int32_t kObjMsgBanjoAvatarFreeze = 190;              // objMsgId_Banjo_Avatar_Freeze
constexpr int32_t kObjMsgBanjoChallengeTimerExpired = 256;     // objMsgId_Banjo_Challenge_TimerExpired

struct WorldMessageSuckUpQuery : WorldMessage // objMsgId_Avatar_SuckUpQuery, 96 bytes on the Xbox
{
    int32_t takesIt; // 0x04
    uint8_t unk08[8];
    Vec4 suckPosition;       // 0x10, where it's sucked to
    float strength;          // 0x20
    int32_t ignoresDistance; // 0x24
    uint8_t unk28[8];
    Vec4 unk30;         // 0x30
    Vec4 unk40;         // 0x40
    int32_t isAccepted; // 0x50, the answer: whether it can be
    int32_t callout;    // 0x54, the callout an actor gives for it
    uint8_t unk58[8];
};
static_assert(sizeof(WorldMessageSuckUpQuery) == 0x60);
struct WorldMessageStandingOnSolidObject : WorldMessage // objMsgId_Actor_StandingOnSolidObject, 12 bytes on the Xbox
{
    Entity* stander;  // 0x04, who stands on it
    uint8_t material; // 0x08, the material stood on
    uint8_t unk09[3];
};
struct WorldMessageFreeze : WorldMessage // objMsgId_Banjo_Avatar_Freeze, 8 bytes on the Xbox
{
    float duration; // 0x04, for how long
};
struct WorldMessageTimerExpired : WorldMessage // objMsgId_Banjo_Challenge_TimerExpired, 8 bytes on the Xbox
{
    int32_t isSuccess; // 0x04, clear when the time running out is a fail
};

// The bomb, which ticks through its challenge and goes off when the time runs out.
struct EntityAvatarNuttyAcresBombParams : AvatarParams
{
    uint32_t tickCue;             // 0x1C0, the ticking's cue
    float explosionStartRadius;   // 0x1C4, the explosion's radius at the start
    float explosionEndRadius;     // 0x1C8, and at the end
    float explosionTime;          // 0x1CC, how long it lasts
    float explosionEndStrength;   // 0x1D0, its strength at the end
    float explosionStartStrength; // 0x1D4, and at the start
    char damageRowName[0x40];     // 0x1D8, its name in the world's 0xEA0 table
    float tickSpeedUpTime;        // 0x218, the time the ticking takes to get to its fastest
};
static_assert(sizeof(EntityAvatarNuttyAcresBombParams) == 0x21C);
struct EntityAvatarNuttyAcresBomb : Entity // 2944 bytes on the Xbox
{
    Explosion explosion;          // 0xAC0, its explosion
    uint32_t tickCue;             // 0xB60, the ticking's cue
    AudioEmitterHandle tickSound; // 0xB64, and its sound
    int32_t isTicking;            // 0xB70, set while it ticks
    int32_t isExploding;          // 0xB74, set while it explodes
    float tickSpeedUpTime;        // 0xB78, the time the ticking takes to get to its fastest
    float tickTime;               // 0xB7C, the time so far
};

const ObjectClass* EntityAvatarNuttyAcresBomb_GetClass();                               // 0x824079E8
void EntityAvatarNuttyAcresBomb_GetSize(ObjectSizes* sizes);                            // 0x824079D0
int32_t EntityAvatarNuttyAcresBomb_Init(Object* object, const ObjCreateParams* params); // 0x82407A78
void EntityAvatarNuttyAcresBomb_Destroy(Object* object);                                // 0x82407B18
void EntityAvatarNuttyAcresBomb_HandleMessage(Object* object, void* message);           // 0x82407B58
void EntityAvatarNuttyAcresBomb_Slot5(Entity* entity, GameWorld* world);                // 0x82407CF8
void EntityAvatarNuttyAcresBomb_Slot6(Entity* entity, GameWorld* world);                // 0x82407D80

// The coconut cocoon, which sucks up what is in a cone in front of it.
struct EntityAvatarNuttyAcresCoconutCocoonParams : AvatarParams
{
    uint32_t unk1C0;               // 0x1C0
    float unk1C4;                  // 0x1C4
    float reachRadius;             // 0x1C8, the reach's radius
    float reachLength;             // 0x1CC, and its length, whose sign gives the way it goes
    float suckTime;                // 0x1D0, how long sucking a thing up takes
    float unk1D4;                  // 0x1D4
    float coneCosine;              // 0x1D8, the cosine of the cone's angle
    float knockLooseImpact;        // 0x1DC, the impact that knocks it loose, 0 for none
    uint32_t knockLooseCue;        // 0x1E0, the cue as it is
    char suckedTypeNames[5][0x40]; // 0x1E4, the names of the object types it takes, or none for all that let it
    uint8_t needsClearPath;        // 0x324, set, nothing may be in the way
    uint8_t spinsTargets;          // 0x325, set, what it sucks up spins
    uint8_t isFixed;               // 0x326, set, it can't be knocked loose
    uint8_t startsOn;              // 0x327, set, it's on from the start
};
static_assert(sizeof(EntityAvatarNuttyAcresCoconutCocoonParams) == 0x328);
struct CoconutCocoonTarget // what it's sucking up, 144 bytes on the Xbox
{
    Entity* entity;         // 0x00
    int32_t state;          // 0x04, 1 while it's on its way, 0 to let it go
    CalloutEffects effects; // 0x08, its effects
    Vec4 startPosition;     // 0x70, where it started
    float timeLeft;         // 0x80, the time left
    uint8_t unk84[0xC];
};
struct EntityAvatarNuttyAcresCoconutCocoon : Entity // 3216 bytes on the Xbox
{
    uint32_t unkAC0;           // 0xAC0, from its params' 0x1C0
    EntityPhantom reach;       // 0xAD0, its reach
    int32_t isOn;              // 0xBA0, set while it's on
    float unkBA4;              // 0xBA4
    float reachRadius;         // 0xBA8, the reach's radius
    float reachLength;         // 0xBAC, and its length
    float coneCosine;          // 0xBB0, the cosine of the cone's angle
    float suckTime;            // 0xBB4, how long sucking a thing up takes
    Vec4 mouth;                // 0xBC0, its mouth, in its own space
    int32_t isKnockedLoose;    // 0xBD0, set once it's knocked loose
    int32_t isFixed;           // 0xBD4, set, it can't be
    int32_t spinsTargets;      // 0xBD8, set, what it sucks up spins
    float knockLooseImpact;    // 0xBDC, the impact that knocks it loose
    uint32_t knockLooseCue;    // 0xBE0, the cue then
    float unkBE4;              // 0xBE4
    int32_t needsClearPath;    // 0xBE8, set, nothing may be in the way
    InlineArray targets;       // 0xBEC, CoconutCocoonTargets
    CalloutEffects effects;    // 0xC00, its effects
    int32_t hasTargetInReach;  // 0xC68, set while there is something in its reach
    int32_t suckedTypes[5];    // 0xC6C, the object types it takes
    WindFunnelEffect* funnels; // 0xC80, the funnels at its mouth, or null
    float funnelTimeLeft;      // 0xC84, how long they stay once hasTargetInReach is clear
};

const ObjectClass* EntityAvatarNuttyAcresCoconutCocoon_GetClass();                               // 0x82407E80
void EntityAvatarNuttyAcresCoconutCocoon_GetSize(ObjectSizes* sizes);                            // 0x82407E68
int32_t EntityAvatarNuttyAcresCoconutCocoon_Init(Object* object, const ObjCreateParams* params); // 0x82407F10
void EntityAvatarNuttyAcresCoconutCocoon_Destroy(Object* object);                                // 0x82407FF8
void EntityAvatarNuttyAcresCoconutCocoon_Slot5(Entity* entity, GameWorld* world);                // 0x82408048
void EntityAvatarNuttyAcresCoconutCocoon_Slot6(Entity* entity, GameWorld* world);                // 0x82408228
void EntityAvatarNuttyAcresCoconutCocoon_HandleMessage(Object* object, void* message);           // 0x82408488
void UsesStr_airlock_laser(Entity* entity, int32_t on); // 0x82408738, turns it on or off
// Finds its mouth: the model's node 19, or null without one.
const EntityAudioPoint10* EntityAvatarNuttyAcresCoconutCocoon_GetClass_callback_helper(Entity* entity); // 0x824087F8
void EntityAvatarNuttyAcresCoconutCocoon_AddSuckTarget(Entity* entity, Entity* target); // 0x82408920
void EntityAvatarNuttyAcresCoconutCocoon_UpdateSuckTargets(Entity* entity);             // 0x82408A08
void EntityAvatarNuttyAcresCoconutCocoon_GetClass_callback_helper_824093C8(Entity* entity); // 0x824093C8, the effects
bool EntityAvatarNuttyAcresCoconutCocoon_IsTargetInCone(Entity* entity, const Entity* target); // 0x82409598
int32_t EntityAvatarNuttyAcresCoconutCocoon_GetClass_callback_helper_824096D8(Entity* entity,
                                                                              Entity* target); // 0x824096D8
// Whether nothing is between the point and the target.
int32_t EntityAvatarNuttyAcresCoconutCocoon_GetClass_callback_helper_824097F0(Entity* entity, Entity* target,
                                                                              const Vec4& from); // 0x824097F0

// The fireball, hot or cold, which heat and water change over.
struct EntityAvatarNuttyAcresFireballParams : AvatarParams
{
    int32_t unk1C0;             // 0x1C0
    uint32_t unk1C4;            // 0x1C4
    int32_t startsHot;          // 0x1C8, set, it starts hot
    float waterChangeTime;      // 0x1CC, with those down to recoverTime its HeatState's
    float liquidHitChangeTime;  // 0x1D0
    float freezeChangeTime;     // 0x1D4
    float flamesChangeTime;     // 0x1D8
    float breathChangeTime;     // 0x1DC
    float burnOutTime;          // 0x1E0, the seconds it takes to go out by itself
    float recoverTime;          // 0x1E4
    uint32_t hotColour;         // 0x1E8, its colour while hot
    float unk1EC;               // 0x1EC
    uint32_t coldColour;        // 0x1F0, and cold
    float glowStrength;         // 0x1F4, how strong its glow is
    float colourScale;          // 0x1F8, scales the colour
    float pulseTime;            // 0x1FC, how long before it goes out it pulses
    int32_t endsWhenCold;       // 0x200, set, going cold ends it
    int32_t staysOnceCollected; // 0x204, set, it stays as it is once collected
    uint32_t unk208;            // 0x208
    AssetId indicatorAsset;     // 0x20C, the model its indicator shows
};
static_assert(sizeof(EntityAvatarNuttyAcresFireballParams) == 0x210);
struct EntityAvatarNuttyAcresFireball : Entity // 3136 bytes on the Xbox
{
    uint32_t unkAC0;            // 0xAC0, from its params' 0x208
    HeatState heat;             // 0xAC4, how hot it is
    int32_t unkB24;             // 0xB24, from its params' 0x1C0
    uint32_t unkB28;            // 0xB28, from 0x1C4
    uint32_t hotColour;         // 0xB2C, its colour while hot
    float unkB30;               // 0xB30, from 0x1EC
    uint32_t coldColour;        // 0xB34, its colour while cold
    float glowStrength;         // 0xB38, how strong its glow is
    float colourScale;          // 0xB3C, scales the colour
    float timeSinceChange;      // 0xB40, the time since it changed over
    float burnOutTime;          // 0xB44, the seconds it takes to go out by itself
    float pulseTime;            // 0xB48, how long before that it pulses
    int32_t endsWhenCold;       // 0xB4C, set, going cold ends it
    int32_t staysOnceCollected; // 0xB50, set, it stays as it is once collected
    int32_t wasCollected;       // 0xB54, set once something was collected
    uint8_t unkB58[4];
    float tintWeight;               // 0xB5C, the weight of its tint, 0 to 1
    CalloutEffects fireEffects;     // 0xB60, the effects of its fire
    CalloutEffects changingEffects; // 0xBC8, and while it's changing over
    int32_t showsHotEffects;        // 0xC30, set while its hot effects show
    int32_t showsColdEffects;       // 0xC34, and its cold ones
    int32_t startedChangingEffects; // 0xC38, set once changingEffects was started
    AssetId indicatorAsset;         // 0xC3C, the model its indicator shows
};

const ObjectClass* EntityAvatarNuttyAcresFireball_GetClass();                               // 0x824098D0
void EntityAvatarNuttyAcresFireball_GetSize(ObjectSizes* sizes);                            // 0x824098B8
int32_t EntityAvatarNuttyAcresFireball_Init(Object* object, const ObjCreateParams* params); // 0x82409970
void EntityAvatarNuttyAcresFireball_Slot5(Entity* entity, GameWorld* world);                // 0x82409AE8
void EntityAvatarNuttyAcresFireball_Slot6(Entity* entity, GameWorld* world);                // 0x8240A120
void EntityAvatarNuttyAcresFireball_HandleMessage(Object* object, void* message);           // 0x8240A1A0
void EntityAvatarNuttyAcresFireball_UpdateGlowTint(Entity* entity);                         // 0x8240A410
void EntityAvatarNuttyAcresFireball_util(Entity* entity); // 0x8240A528, what shows it changed over
void EntityAvatarNuttyAcresFireball_GetClass_callback_helper(Entity* entity); // 0x8240A610, sets its heat hazes up
// Looks for material 12 from 10 metres above from to to; whether it was there.
int32_t EntityAvatarNuttyAcresFireball_util_82549138(HeatState* state, GameWorld* world, const Vec4* from,
                                                     Entity* entity, const Vec4& to); // 0x82549138
uint32_t Color_LerpRGB(uint32_t a, uint32_t b, float t); // 0x82366860, a at t = 1, b at t = 0, with a's low byte

// What a props class's params have in place of the avatar's, before its own.
struct NuttyAcresPropsParams : AvatarParams
{
    uint8_t propsParams[0xEC]; // 0x1C0, the props class's
};
static_assert(sizeof(NuttyAcresPropsParams) == 0x2AC);

// The cooking egg, which flames and the world's kind 1 water cook and its kind 0 water cools.
struct EntityPropsNuttyAcresCookingEggParams : NuttyAcresPropsParams
{
    float waterCookTime;  // 0x2AC, the seconds it cooks in kind 1 water
    float flamesCookTime; // 0x2B0, and in flames
    float waterCoolTime;  // 0x2B4, the seconds it cools in kind 0 water, 0 for never
    float airCoolTime;    // 0x2B8, and in the air
    uint8_t unk2BC[0x40];
    uint32_t unk2FC; // 0x2FC
};
static_assert(sizeof(EntityPropsNuttyAcresCookingEggParams) == 0x300);
struct EntityPropsNuttyAcresCookingEgg : Entity // 3280 bytes on the Xbox
{
    uint32_t unkBC0;      // 0xBC0, from its params' 0x2FC
    int32_t isCooked;     // 0xBC4, set while it's cooked
    float changeProgress; // 0xBC8, how far it is toward changing over, 0 to 1
    float waterCookTime;  // 0xBCC, the seconds it cooks in kind 1 water
    float flamesCookTime; // 0xBD0, and in flames
    float waterCoolTime;  // 0xBD4, the seconds it cools in kind 0 water
    float airCoolTime;    // 0xBD8, and in the air
    float initialSize;    // 0xBDC, its size as it was made
    float tintWeight;     // 0xBE0, the weight of its tint, 0 to 1
    uint8_t unkBE4[4];
    float flamesTimeLeft; // 0xBE8, how long the last flames still count for
    int32_t unkBEC;       // 0xBEC
    uint8_t unkBF0[4];
    int32_t coolsAsInWater;        // 0xBF4, set, it cools as in water
    CalloutEffects cookedEffects;  // 0xBF8, the effects while it's cooked
    CalloutEffects cookingEffects; // 0xC60, and as it cooks
    int32_t breathDamageRow;       // 0xCC8, "weldarsbreath" in the world's 0xEA0 table, or -1
};

const ObjectClass* EntityPropsNuttyAcresCookingEgg_GetClass();                               // 0x824422F0
void EntityPropsNuttyAcresCookingEgg_GetSize(ObjectSizes* sizes);                            // 0x824422D8
int32_t EntityPropsNuttyAcresCookingEgg_Init(Object* object, const ObjCreateParams* params); // 0x82442380
void EntityPropsNuttyAcresCookingEgg_Slot5(Entity* entity, GameWorld* world);                // 0x82442418
void EntityPropsNuttyAcresCookingEgg_HandleMessage(Object* object, void* message);           // 0x824428C8
void EntityPropsNuttyAcresCookingEgg_ApplyTintAndGlow(Entity* entity);                       // 0x824429D0
// Whether it's in the world's water of the kind.
int32_t EntityPropsNuttyAcresCookingEgg_GetClass_callback_helper_82442A88(Entity* entity, GameWorld* world,
                                                                          uint32_t kind); // 0x82442A88

// The statue, which sounds like one thing up to a height and like another above it.
struct EntityPropsNuttyAcresStatueParams : NuttyAcresPropsParams
{
    float materialHeight;         // 0x2AC, the height, in its own space
    char lowerMaterialName[0x40]; // 0x2B0, the name of the g_physicsSounds entry up to there
    char upperMaterialName[0x40]; // 0x2F0, and above
};
static_assert(sizeof(EntityPropsNuttyAcresStatueParams) == 0x330);
struct EntityPropsNuttyAcresStatue : Entity // 3024 bytes on the Xbox
{
    float materialHeight;  // 0xBC0, the height
    int32_t lowerMaterial; // 0xBC4, the g_physicsSounds entry up to there, or -1
    int32_t upperMaterial; // 0xBC8, and above
};

const ObjectClass* EntityPropsNuttyAcresStatue_GetClass();                               // 0x82442B58
void EntityPropsNuttyAcresStatue_GetSize(ObjectSizes* sizes);                            // 0x82442B40
int32_t EntityPropsNuttyAcresStatue_Init(Object* object, const ObjCreateParams* params); // 0x82442BE8
void EntityPropsNuttyAcresStatue_HandleMessage(Object* object, void* message);           // 0x82442C38
