#pragma once

#include <cstdint>

#include "core/array.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/state_attack.h"

class EntityAvatarProjectileNetObj;
struct AvatarProjectile;
struct CollisionContact;
struct TargetBox;

// The states a projectile goes through, each run by its class's own slot.
constexpr int32_t kProjectileStateIdle = 0; // out of the way: off the entity tree, and gone once orphaned
constexpr int32_t kProjectileStateLaunched = 1; // launched this step
constexpr int32_t kProjectileStateFlight = 2; // in flight
constexpr int32_t kProjectileStateExploding = 3; // it hit, and its explosion runs
constexpr int32_t kProjectileStateTimedOut = 4; // it ran out of time
constexpr int32_t kProjectileStateOver = 5; // over, waiting for its sounds
constexpr int32_t kProjectileState6 = 6;
constexpr int32_t kProjectileState7 = 7; // nothing runs

// The class table of entityAvatarProjectile, type 80, and of every class deriving from it. The Xbox hands most of the
// slots the projectile twice.
struct AvatarProjectileClass : AvatarClass
{
    void (*enterState)(AvatarProjectile* projectile, int32_t state, int32_t old); // 0x34, enters the state
    void (*leaveState)(AvatarProjectile* projectile, int32_t old, int32_t state); // 0x38, leaves it; -1 as it's removed
    void (*stepFlightBeforePhysics)(AvatarProjectile* projectile); // 0x3C, run in state 2 before the physics
    void (*stepIdle)(AvatarProjectile* projectile);                // 0x40, runs state 0
    void (*stepLaunched)(AvatarProjectile* projectile);            // 0x44, state 1
    void (*stepFlight)(AvatarProjectile* projectile);              // 0x48, state 2
    void (*stepExploding)(AvatarProjectile* projectile);           // 0x4C, state 3
    void (*stepTimedOut)(AvatarProjectile* projectile);            // 0x50, state 4
    void (*stepOver)(AvatarProjectile* projectile);                // 0x54, state 5
    void (*stepStateSix)(AvatarProjectile* projectile);            // 0x58, state 6
    // 0x5C, it hit the entity; hits holds all that entity's hits, and first is clear past the first entity of a step.
    void (*hitEntity)(AvatarProjectile* projectile, Entity* entity, const CastHit* hit, const Array* hits, // 0x5C
                  int32_t first);
};

// An entityAvatarProjectile, 3392 bytes on the Xbox. Its fields take the place of the entity's own from 0xAC0 on.
struct AvatarProjectile : Entity
{
    int32_t state;                 // 0xAC0, its state
    Entity* firedFrom;             // 0xAC4, the vehicle or avatar it's fired from
    VehicleBlock* firingBlock;     // 0xAC8, the block that fired it, or null
    Vec4 muzzleInBody;             // 0xAD0, where it leaves the block's body, in the body's space
    Vec4 directionInBody;          // 0xAE0, and the direction
    Vec4 launchOffset;             // 0xAF0, where it was launched, from firedFrom
    Vec4 launchPosition;           // 0xB00, and in the world
    Vec4 flightVelocity;           // 0xB30, the velocity it was launched with
    Vec4 unkB40;                   // 0xB40, cleared on entering state 2
    Vec4 previousPosition;         // 0xB50, where it was the step before
    int32_t keepsPreviousPosition; // 0xB60, set, the next step leaves previousPosition alone
    int32_t hasExplosion;          // 0xB64, set while explosion is its explosion
    Explosion explosion;           // 0xB70
    float damage;                  // 0xC10, its damage: damageScale times the damage table's
    float explosionStartRadius;    // 0xC14, explosion's startRadius
    float explosionEndRadius;      // 0xC18, its endRadius
    float explosionTime;           // 0xC1C, its duration
    float damageScale;             // 0xC20, scales its damage and its impulse
    int32_t damageTableRow;        // 0xC24, its row in the world's 0xEA0 table, or -1 for its own collision's
    Vec4 hitPosition;              // 0xC30, where it hit
    uint32_t contactFlags;         // 0xC40, the flags of the contacts it makes
    float flightSpeed;             // 0xC44, its speed
    float waterSpeed;              // 0xC48, its speed in water
    float flightTime;              // 0xC4C, how long it flies
    float flightTimeLeft;          // 0xC50, how long it has left, 0 for no limit
    int32_t holdsFlightTime;       // 0xC54, set, flightTimeLeft doesn't run
    TargetBox* target;             // 0xC58, the box of its target, or null
    uint32_t targetKinds;          // 0xC5C, the kinds of box it targets
    uint32_t targetSearchFlags;    // 0xC60, the flags of its target search
    int32_t shooterKind;           // 0xC64, shooter's targetKind, or 1
    Entity* shooter;               // 0xC68, the actor who fired it, or null
    InlineArray ignoredEntities;   // 0xC6C, IgnoredEntity entries: what it flies through
    int32_t isOrphaned;            // 0xC84, set once firedFrom left the world
    int32_t unkC88;                // 0xC88
    CalloutEffects flightEffects;  // 0xC8C, the effects of its flight
    int32_t ownerTimedOut;         // 0xCF4, set: on its owner's machine it ran out of time
    int32_t ownerHit;              // 0xCF8, set: there it hit, at ownerHitPosition
    Entity* hitVehicle;            // 0xCFC, the vehicle it hit
    uint32_t takesBodyFromAsset;   // 0xD00, its params'
    int32_t skipsNetTransform;                // 0xD04, likewise
    int32_t aimsAtLaunch;          // 0xD08, set, it's aimed at a target as it's launched
    float aimRange;                // 0xD0C, how far that looks
    float fullAimAngleScale;       // 0xD10, scales aimAngle to the angle it's turned all the way at
    float aimAngle;                // 0xD14, the angle it looks within
    Vec4 ownerHitPosition;         // 0xD20
    int32_t isInWater;             // 0xD30, set while it's in water
    float splashSize;              // 0xD34, the size of its splashes
    float unkD38;                  // 0xD38
    int32_t leavesTreeWhenIdle;    // 0xD3C, set, state 0 takes it off the entity tree
};

struct AvatarProjectileParams : AvatarParams
{
    float explosionStartRadius;   // 0x1C0
    float explosionEndRadius;     // 0x1C4
    float explosionTime;          // 0x1C8
    char damageRowName[0x40];     // 0x1CC, its name in the world's 0xEA0 table, or empty
    float damageScale;            // 0x20C
    float multiplayerDamageScale; // 0x210, likewise while g_isOnline is set
    float flightTime;             // 0x214
    float flightSpeed;            // 0x218
    float waterSpeed;             // 0x21C
    float splashSize;             // 0x220
    float unk224;                 // 0x224, unkD38
    uint8_t unk228[0x18];
    uint32_t firedFrom;      // 0x240, as a 32-bit address
    uint32_t firingBlock;    // 0x244, as a 32-bit address
    int32_t usesNetObject;   // 0x248, set, a weapon's shots get net objects online
    int32_t skipsNetTransform;          // 0x24C
    int32_t aimsAtLaunch;    // 0x250
    float aimRange;          // 0x254
    float fullAimAngleScale; // 0x258
    float aimAngle;          // 0x25C
};
static_assert(sizeof(AvatarProjectileParams) == 0x260);

const AvatarProjectileClass* EntityAvatarProjectile_GetClass();        // 0x82412110
void entityAvatarProjectile_InitClass(AvatarProjectileClass* objectClass); // 0x82412168
void entityAvatarProjectile_GetSize(ObjectSizes* sizes);               // 0x824120F8
int32_t entityAvatarProjectile_Init(Object* object, const ObjCreateParams* params); // 0x8240FC00
void entityAvatarProjectile_Destroy(Object* object);                                // 0x8240FE70
void entityAvatarProjectile_HandleMessage(Object* object, void* message);           // 0x82410390
MultiplayerObject* entityAvatarProjectile_CreateNetObject(MultiplayerSession* party);         // 0x82411CD8
void entityAvatarProjectile_Step(Entity* entity, GameWorld* world);                // 0x8240FEC8
void entityAvatarProjectile_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x82410020
void entityAvatarProjectile_EnterState(AvatarProjectile* projectile, int32_t state, int32_t old); // 0x82410820
void entityAvatarProjectile_LeaveState(AvatarProjectile* projectile, int32_t old, int32_t state); // 0x82410AA8
void entityAvatarProjectile_StepLaunched(AvatarProjectile* projectile);                     // 0x82410BC0
void entityAvatarProjectile_StepExploding(AvatarProjectile* projectile);                     // 0x82410BD0
void entityAvatarProjectile_StepTimedOut(AvatarProjectile* projectile);                     // 0x82410C38
void entityAvatarProjectile_StepOver(AvatarProjectile* projectile);                     // 0x82410C90

void entityAvatarProjectile_SetState(AvatarProjectile* projectile, int32_t state);        // 0x82410790
void entityAvatarProjectile_WriteNetState(AvatarProjectile* projectile, int32_t state); // 0x82410690
// Scales its velocity as it enters or leaves the water, with a splash.
void entityAvatarProjectile_UpdateWaterEntry(AvatarProjectile* projectile); // 0x82410CE0
// Checks the way out of the barrel: 0 when something in it was hit, 2 when it may not be fired, else 1. ignoreShooter
// is set for firedFrom to join what it flies through.
int32_t entityAvatarProjectile_CheckMuzzle(AvatarProjectile* projectile, int32_t* ignoreShooter); // 0x82411378

// Launches it from the position along the direction, at its speed on top of velocity; with exact set, at velocity.
void entityAvatarProjectile_Launch(AvatarProjectile* projectile, const Vec4* position, const Vec4* rotation,
                          const Vec4* direction, const Vec4* velocity, uint32_t kinds, uint32_t flags, Entity* actor,
                          TargetBox* target, bool exact); // 0x82410E60
// Turns the direction toward its target, looking for one first.
void entityAvatarProjectile_AimAtTarget(AvatarProjectile* projectile, const Vec4* position, Vec4* direction); // 0x82411A98
void entityAvatarProjectile_Orphan(AvatarProjectile* projectile); // 0x82411220, what fired it is gone
// Tells who fired it how they feel about the hit.
void entityAvatarProjectile_SendMoodReaction(AvatarProjectile* projectile, const Entity* entity); // 0x824112C8
// Has it touch the entity at the hit, with the velocity times scale as the impulse.
CollisionContact* entityAvatarProjectile_AddHitContact(AvatarProjectile* projectile, Entity* entity, const Vec4* velocity, float scale,
                                       const CastHit* hit, uint32_t flags, void** part); // 0x823AC578
// Whether it hits the entity at the point: anything but what fired it, and that once it has left it.
bool entityAvatarProjectile_CanHitEntity(const AvatarProjectile* projectile, const Entity* entity, const Vec4& point); // 0x823AC618
// Adds the entity to an array of IgnoredEntity once, the world's avatar only with always set; false if it was there.
bool IgnoredEntities_Add(InlineArray* array, const GameWorld* world, Entity* entity,
                          int32_t always); // 0x823AA040
bool Entity_RunHitCallouts(Entity* entity, const Vec4* point, const Vec4* normal); // 0x823A5608, its callouts for a hit

void EntityAvatarProjectileNetObj_Step(EntityAvatarProjectileNetObj* net);          // 0x82416B00
bool EntityAvatarProjectileNetObj_IsFinished(EntityAvatarProjectileNetObj* net); // 0x82416EE8, all machines done
void EntityAvatarProjectileNetObj_WriteHit(EntityAvatarProjectileNetObj* net, const Entity* hit); // 0x82417000
void entityAvatarProjectile_WriteNetTransform(EntityAvatarProjectileNetObj* net);                            // 0x82417170
// Whether it hit an object that has a net object.
bool EntityAvatarProjectileNetObj_HasHitNetObject(EntityAvatarProjectileNetObj* net); // 0x82417278

// Inlined all over the projectiles.
namespace projectile
{
EntityAvatarProjectileNetObj* Net(const AvatarProjectile* projectile); // its net object, or null
bool IsLocal(const Entity* entity);                                    // on this machine, by its net object or isLocal
bool IsRemote(const Entity* entity);                                   // another machine's, while g_isOnline is set
void SetPosition(Entity* entity, const Vec4& position);                // through its parent frame when it has one
bool WorldRuns(const GameWorld* world);                                // whether projectiles step
Entity* HitEntity(const WorldQueryResult& result);                     // the entity of a query's result
Vec4 Direction(const Vec4& v);                                         // v at length 1, w clear
void Send(Entity* entity, void* message);

// Whether it was launched by the block the hit is on; false without a block on either side.
bool HitsOwnBlock(const AvatarProjectile* projectile, const CastHit& hit);
// Whether the hit counts: not on its own block, and on nothing it flies through.
bool Takes(const AvatarProjectile* projectile, const CastHit& hit);
// Moves previousPosition half a metre toward the end and keeps it for the next step, when it got over 0.1 from it.
void PullBack(AvatarProjectile* projectile, const Vec4& end);

// A world query, given back at the end.
class Query
{
public:
    explicit Query(GameWorld* world);
    ~Query();
    Query(const Query&) = delete;
    Query& operator=(const Query&) = delete;
    void Ignore(Entity* entity);
    void IgnoreList(const AvatarProjectile* projectile); // what the projectile flies through
    // Casts a sphere from one point to the other, into the entry's results.
    int32_t Cast(const Vec4& from, Vec4 to, float radius);
    // The first hit of a result.
    const CastHit& First(int32_t result) const;

    WorldQuery* entry;
};
} // namespace projectile
