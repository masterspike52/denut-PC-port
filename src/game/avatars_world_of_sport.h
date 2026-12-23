#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/worlds.h"

// The World of Sport's own avatars, the ball and the test track's hurdle. All but the scoreboard keep their fields in
// their entity's 0xAC0 union (game/entity.h).

constexpr int32_t kObjMsgAvatarFallenOver = 28;                         // objMsgId_Avatar_FallenOver
constexpr int32_t kObjMsgBanjoChallengeMultiPlayerResetObject = 259;    // ..._Challenge_MultiPlayerResetObject

struct WorldMessageFallenOver : WorldMessage // objMsgId_Avatar_FallenOver, 8 bytes on the Xbox
{
    Entity* fallen; // 0x04, what fell
};
struct WorldMessageBoltHeadActivated : WorldMessage // objMsgId_Banjo_BoltHead_Activated, 24 bytes on the Xbox
{
    int32_t turnCount;  // 0x04, how many turns it has made
    uint8_t boltHeadId; // 0x08, the id of the bolt head
    uint8_t unk09[3];
    int32_t canTurnAgain;   // 0x0C, the answer: whether it can go on being turned
    int32_t releasesTurner; // 0x10, the Jig-O-Vend sets it when it can't
    int32_t keepsHold;      // 0x14, set, whoever turns it keeps hold of it
};
// objMsgId_Banjo_Challenge_MultiPlayerGetLastContactID, 12 bytes on the Xbox.
struct WorldMessageLastContactID : WorldMessage
{
    uint8_t isAnswered; // 0x04, set by an object that answers
    uint8_t unk05[3];
    Profile* player; // 0x08, the player
};

// Type 43: a ball, and through its params anything round that rolls, floats or hovers.
struct EntityAvatarBallParams : AvatarParams
{
    int32_t makesNoBody;        // 0x1C0, set, it has no body of its own making
    int32_t usesModelRadius;    // 0x1C4, set, its radius comes from its model
    float radius;               // 0x1C8, its radius
    float angularDamping;       // 0x1CC, its body's +0x188
    int32_t isInObjectGrid;     // 0x1D0, set to be in the world's object grid
    int32_t isBodyCentred;      // 0x1D4, set, its body is centred on it
    float restLinearDamping;    // 0x1D8, its body's +0x184 at rest
    float dampedSpeed;          // 0x1DC, the speed that falls to 0 at
    float waterDrag;            // 0x1E0, how much water slows it
    int32_t hoversUntilTouched; // 0x1E4, set to hover until something touches it
    int32_t floatsAtHeight;     // 0x1E8, set to float at floatHeight
    float floatHeight;          // 0x1EC, these four HavokActionFloatAtHeight's
    float floatDistance;        // 0x1F0
    float floatSpeed;           // 0x1F4
    float floatTime;            // 0x1F8, the time rather than its inverse
};
static_assert(sizeof(EntityAvatarBallParams) == 0x1FC);

const ObjectClass* EntityAvatarBall_GetClass();                               // 0x823F2360
void EntityAvatarBall_GetSize(ObjectSizes* sizes);                            // 0x823F2348
int32_t EntityAvatarBall_Init(Object* object, const ObjCreateParams* params); // 0x823F2400
void EntityAvatarBall_Slot5(Entity* entity, GameWorld* world);                // 0x823F24A0
void EntityAvatarBall_Slot6(Entity* entity, GameWorld* world);                // 0x823F2590
void EntityAvatarBall_HandleMessage(Object* object, void* message);           // 0x823F2880
void EntityAvatarBall_CreatePhysicsBody(Entity* entity);                      // 0x823F2B50
void EntityAvatarBall_CreateBodyAction(Entity* entity);                       // 0x823F2DA0
void EntityAvatarBall_AttachBasketballHoop(Entity* entity);                   // 0x823F2E98
void EntityAvatarBall_DetachBasketballHoop(Entity* entity);                   // 0x823F2F68
// Whether the ball is in water, or far enough under the height of the world's.
bool EntityAvatarTerroriumMudMonster_GetClass_callback_helper_823F2FF8(const Entity* entity); // 0x823F2FF8

// A cover that wobbles as it bounces off what touches it.
struct EntityAvatarWorldOfSportBallCoverParams : AvatarParams
{
    AssetId bounceCue;        // 0x1C0, the cue as it does
    float bounceInterval;     // 0x1C4, how long until it can again
    float unk1C8;             // 0x1C8
    float minWobble;          // 0x1CC, the wobble's least factor
    float maxWobble;          // 0x1D0, and its most
    float wobblePeriod;       // 0x1D4, how long a turn of it takes
    float wobbleTime;         // 0x1D8, how long it goes on
    float upwardSpeedShare;   // 0x1DC, how much of a body's speed up counts
    float sidewaysSpeedShare; // 0x1E0, and of its speed across
    float bounceImpulse;      // 0x1E4, how hard it bounces
    int32_t scalesByMass;     // 0x1E8, set to scale that by the body's mass
    int32_t pushesCentre;     // 0x1EC, set to act on the body's centre rather than where it touched
    int32_t unk1F0;           // 0x1F0
    float ignoreTime;         // 0x1F4, how long it leaves a body alone after
};
static_assert(sizeof(EntityAvatarWorldOfSportBallCoverParams) == 0x1F8);

// What a cover has bounced lately, 12 bytes on the Xbox.
struct WorldOfSportBallCoverEntry
{
    Entity* ball;          // 0x00
    float ignoreTimeLeft;  // 0x04, how long it still leaves it alone
    int32_t holdsActuator; // 0x08, set while it holds its actuator
};

const ObjectClass* EntityAvatarWorldOfSportBallCover_GetClass();                               // 0x82430B00
void EntityAvatarWorldOfSportBallCover_GetSize(ObjectSizes* sizes);                            // 0x82430AE8
int32_t EntityAvatarWorldOfSportBallCover_Init(Object* object, const ObjCreateParams* params); // 0x82430B90
void InlineArray_Free_thunk_82430C68(Object* object);                                          // 0x82430C68
void EntityAvatarWorldOfSportBallCover_Slot5(Entity* entity, GameWorld* world);                // 0x82430C70
void EntityAvatarWorldOfSportBallCover_Slot6(Entity* entity, GameWorld* world);                // 0x82430D38
void EntityAvatarWorldOfSportBallCover_HandleMessage(Object* object, void* message);           // 0x82430DC0
void EntityAvatarWorldOfSportBallCover_GetClass_callback_helper_82430EE0(Entity* entity,
                                                                         Entity* other); // 0x82430EE0, lists it
void EntityAvatarWorldOfSportBallCover_GetClass_callback_helper(Entity* entity); // 0x82430F88, its wobble
void EntityAvatarWorldOfSportBallCover_GetClass_callback_helper_824310A8(Entity* entity, Entity* other,
                                                                         const Vec4* point); // 0x824310A8, a bounce

// The dartboard: bodies that move up in groups, the platform among them tipping with who's on it.
struct EntityAvatarWorldOfSportDartboardPlatformParams : AvatarParams
{
    float moveTime;                   // 0x1C0, how long a move takes
    float platformRise;               // 0x1C4, how far up the platform goes in state 2
    float wreathRise;                 // 0x1C8, "group3" and "wreathblock" in state 3
    float fullRise;                   // 0x1CC, and all of them in state 4
    float maxTip;                     // 0x1D0, how far it tips, or 0 to sway by itself
    uint32_t platformChallengeGroups; // 0x1D4, the challenge groups that ask for state 2
    uint32_t wreathChallengeGroups;   // 0x1D8, for 3
    uint32_t fullChallengeGroups;     // 0x1DC, and for 4
    AssetId standInAsset;             // 0x1E0, a fixed avatar that stands in for its bodies, or none
    AssetId raisedAsset;              // 0x1E4, an avatar state 4 raises, or none
};
static_assert(sizeof(EntityAvatarWorldOfSportDartboardPlatformParams) == 0x1E8);

// One of its bodies, 256 bytes on the Xbox.
struct WorldOfSportDartboardPart
{
    Entity_758* part;               // 0x00
    Vec4 startRotation;             // 0x10, its rotation at the start
    Matrix44 startTransform;        // 0x20, its transform then
    Matrix44 inverseStartTransform; // 0x60, the inverse of that
    int32_t isPlatform;             // 0xA0, set for the platform itself
    int32_t followsPlatform;        // 0xA4, set for what goes along with it
    int32_t usesBodyTransform;      // 0xA8, set, its bone takes its body's place alone
    Vec4 statePositions[4];         // 0xC0, where it goes in states 1 to 4
};

const ObjectClass* EntityAvatarWorldOfSportDartboardPlatform_GetClass();                               // 0x824312F8
void EntityAvatarWorldOfSportDartboardPlatform_GetSize(ObjectSizes* sizes);                            // 0x824312E0
int32_t EntityAvatarWorldOfSportDartboardPlatform_Init(Object* object, const ObjCreateParams* params); // 0x82431388
void EntityAvatarWorldOfSportDartboardPlatform_Destroy(Object* object);                                // 0x82431518
void EntityAvatarWorldOfSportDartboardPlatform_Slot5(Entity* entity, GameWorld* world);                // 0x824315B0
void EntityAvatarWorldOfSportDartboardPlatform_Slot6(Entity* entity, GameWorld* world);                // 0x824315E0
void EntityAvatarWorldOfSportDartboardPlatform_HandleMessage(Object* object, void* message);           // 0x82431778
// Adds a body with how far up it goes in states 2, 3 and 4; null for a null one.
WorldOfSportDartboardPart* EntityAvatarWorldOfSportDartboardPlatform_AddPhysicsPart(
    Entity* entity, Entity_758* part, int32_t isPlatform, int32_t followsPlatform, int32_t usesBodyTransform, const Vec4& up2, const Vec4& up3,
    const Vec4& up4); // 0x82431A28
// Likewise each one with the name, found into parts; gives the last.
WorldOfSportDartboardPart* EntityAvatarWorldOfSportDartboardPlatform_AddPhysicsPartsByName(
    Entity* entity, const char* name, InlineArray* parts, int32_t isPlatform, int32_t followsPlatform, int32_t usesBodyTransform,
    const Vec4& up2, const Vec4& up3, const Vec4& up4); // 0x82431CD8
void EntityAvatarWorldOfSportDartboardPlatform_AddPhysicsPartGroups(Entity* entity); // 0x82431D90
void EntityAvatarWorldOfSportDartboardPlatform_GetClass_callback_helper(Entity* entity); // 0x82431F40, moves them
// Tips or sways the platform.
void EntityAvatarWorldOfSportDartboardPlatform_GetClass_callback_helper_824323D0(Entity* entity); // 0x824323D0
// Poses their bones.
void EntityAvatarWorldOfSportDartboardPlatform_GetClass_callback_helper_82432EA0(Entity* entity); // 0x82432EA0
// Sets the bone of the part, whose own frame goes on before the matrix.
void EntityAvatarWorldOfSportDartboardPlatform_GetClass_callback_helper_82349940(Entity_758* part,
                                                                                 GameWorld* world,
                                                                                 const Matrix44* m); // 0x82349940
// The transform of the part's body now, or the identity without one.
Matrix44* EntityAvatarWorldOfSportDartboardPlatform_shared(Matrix44* out, const Entity_758* part); // 0x82349BE0

// A domino. It has only the avatar's params.
const ObjectClass* EntityAvatarWorldOfSportDomino_GetClass();                               // 0x824335B8
void EntityAvatarWorldOfSportDomino_GetSize(ObjectSizes* sizes);                            // 0x824335A0
int32_t EntityAvatarWorldOfSportDomino_Init(Object* object, const ObjCreateParams* params); // 0x82433648
void EntityAvatarWorldOfSportDomino_Slot6(Entity* entity, GameWorld* world);                // 0x824336A8
void EntityAvatarWorldOfSportDomino_HandleMessage(Object* object, void* message);           // 0x824336F0
void EntityAvatarWorldOfSportDomino_UpdateState(Entity* entity);                            // 0x82433768
bool EntityAvatarWorldOfSportDomino_IsToppled(Entity* entity);                              // 0x82433890

// A basketball hoop, which rises with each point.
struct EntityAvatarWorldOfSportHoopParams : AvatarParams
{
    float moveTime;          // 0x1C0, how long a move takes
    float risePerPoint;      // 0x1C4, how far each point takes it
    float maxRise;           // 0x1C8, how far up it may go
    float riseDelay;         // 0x1CC, how long after a point it does
    float scoreRadius;       // 0x1D0, the radius of the cylinder that scores
    float scoreLength;       // 0x1D4, and its length
    char ballTypeName[0x40]; // 0x1D8, the name of the object type that does
    AssetId hoverCue;        // 0x218, the cue as it hovers
    AssetId riseCue;         // 0x21C, and as it rises
};
static_assert(sizeof(EntityAvatarWorldOfSportHoopParams) == 0x220);

// A ball that went into the hoop, 20 bytes on the Xbox.
struct WorldOfSportHoopEntry
{
    Entity* ball;          // 0x00
    float timeSinceEntry;  // 0x04, the time since it last came in
    int32_t isInside;      // 0x08, set while it's in it
    int32_t canScore;      // 0x0C, set until it has scored
    int32_t canBeReported; // 0x10, likewise
};
// The sound at one of its "hoverEffect" locators, 48 bytes on the Xbox.
struct WorldOfSportHoopSound
{
    AudioEmitterHandle emitter; // 0x00
    Vec4 position;              // 0x10, the locator's place
    Vec4 direction;             // 0x20, and its direction
};

const ObjectClass* EntityAvatarWorldOfSportHoop_GetClass();                               // 0x82433A20
void EntityAvatarWorldOfSportHoop_GetSize(ObjectSizes* sizes);                            // 0x82433A08
int32_t EntityAvatarWorldOfSportHoop_Init(Object* object, const ObjCreateParams* params); // 0x82433AC0
void InlineArray_Free_thunk_82433BD8(Object* object);                                     // 0x82433BD8
MultiplayerObject* EntityAvatarWorldOfSportHoop_Slot4(MultiplayerSession* party);         // 0x82434B58
void EntityAvatarWorldOfSportHoop_Slot5(Entity* entity, GameWorld* world);                // 0x82433BE0
void EntityAvatarWorldOfSportHoop_Slot6(Entity* entity, GameWorld* world);                // 0x82433CA8
void EntityAvatarWorldOfSportHoop_HandleMessage(Object* object, void* message);           // 0x82434110
int32_t EntityAvatarWorldOfSportHoop_SetState(Entity* entity, int32_t state);             // 0x824344B0
void EntityAvatarWorldOfSportHoop_util_helper(Entity* entity, float y, float time); // 0x82434588, sends it to a height
// Lists the balls in it.
void EntityAvatarWorldOfSportHoop_GetClass_callback_helper(Entity* entity); // 0x82434638
// Scores the ones that are new.
void EntityAvatarWorldOfSportHoop_GetClass_callback_helper_824347A0(Entity* entity); // 0x824347A0
void EntityAvatarWorldOfSportHoop_SetHoverBoostEffects(Entity* entity, int32_t boost); // 0x824348A8
void EntityAvatarWorldOfSportHoop_CollectHoverEffectLocators(Entity* entity);        // 0x82434AA0

// A hurdle that rises out of the ground for a challenge.
struct EntityAvatarWorldOfSportHurdleParams : AvatarParams
{
    float riseTime;   // 0x1C0, how long it takes to rise
    float sinkTime;   // 0x1C4, and to go down
    float riseHeight; // 0x1C8, how far up it goes
};
static_assert(sizeof(EntityAvatarWorldOfSportHurdleParams) == 0x1CC);

// One of its "fixedDustLocator"s, 160 bytes on the Xbox.
struct WorldOfSportHurdleDust
{
    Effect* locator; // 0x00, the locator
    Vec4 position;   // 0x10, where the dust goes
    Vec4 direction;  // 0x20, and which way
    CalloutEffects effects; // 0x30
};

const ObjectClass* EntityAvatarWorldOfSportHurdle_GetClass();                               // 0x82434CF0
void EntityAvatarWorldOfSportHurdle_GetSize(ObjectSizes* sizes);                            // 0x82434CD8
int32_t EntityAvatarWorldOfSportHurdle_Init(Object* object, const ObjCreateParams* params); // 0x82434D80
void InlineArray_Free_thunk_82434DE0(Object* object);                                       // 0x82434DE0
void EntityAvatarWorldOfSportHurdle_Slot5(Entity* entity, GameWorld* world);                // 0x82434DE8
void EntityAvatarWorldOfSportHurdle_Slot6(Entity* entity, GameWorld* world);                // 0x82434E98
void EntityAvatarWorldOfSportHurdle_HandleMessage(Object* object, void* message);           // 0x82435078
int32_t EntityAvatarWorldOfSportHurdle_SetState(Entity* entity, int32_t state); // 0x82435188, 0 when it can't
void EntityAvatarWorldOfSportHurdle_CollectDustLocators(Entity* entity);        // 0x824353F8

// A stall that makes a pizza each time its bolt head is turned.
struct EntityAvatarWorldOfSportPizzaStallParams : AvatarParams
{
    uint8_t unk1C0[0x40];
    float pizzaSpeed;   // 0x200, how fast they leave it
    AssetId pizzaAsset; // 0x204, what it makes
    uint32_t maxPizzas; // 0x208, how many it can have out
    uint8_t unk20C[8];
};
static_assert(sizeof(EntityAvatarWorldOfSportPizzaStallParams) == 0x214);

// A pizza it made, 20 bytes on the Xbox.
struct WorldOfSportPizzaStallEntry
{
    Entity* pizza;        // 0x00
    float age;            // 0x04, how old it is
    int32_t unk08;        // 0x08, 1
    int32_t isFullSize;   // 0x0C, set once it's as big as it gets
    int32_t wasActivated; // 0x10, set once its body has been activated
};

const ObjectClass* EntityAvatarWorldOfSportPizzaStall_GetClass();                               // 0x82435528
void EntityAvatarWorldOfSportPizzaStall_GetSize(ObjectSizes* sizes);                            // 0x82435510
int32_t EntityAvatarWorldOfSportPizzaStall_Init(Object* object, const ObjCreateParams* params); // 0x824355B8
void InlineArray_Free_thunk_82435648(Object* object);                                           // 0x82435648
void EntityAvatarWorldOfSportPizzaStall_Slot5(Entity* entity, GameWorld* world);                // 0x82435650
void EntityAvatarWorldOfSportPizzaStall_Slot6(Entity* entity, GameWorld* world);                // 0x82435790
void EntityAvatarWorldOfSportPizzaStall_HandleMessage(Object* object, void* message);           // 0x82435810
void EntityAvatarWorldOfSportPizzaStall_SpawnPizzaAtLocator(Entity* entity);                    // 0x82435988
int32_t EntityAvatarWorldOfSportPizzaStall_GetSpawnLocatorTransform(Entity* entity, Vec4* position, float* angles,
                                                                    Vec4* direction); // 0x82435A90, 0 without one

// A rostrum with three places.
struct EntityAvatarWorldOfSportRostrumParams : AvatarParams
{
    float boxSize[3];           // 0x1C0, the size of the box round it
    char standerTypeName[0x40]; // 0x1CC, the name of the object type that stands on it
    float placeRange;           // 0x20C, how far off in x or z a place still counts
    float placeHeightRange;     // 0x210, and in height
    float maxStandSpeed;        // 0x214, the speed that's too fast to stand
    float placeHeight;          // 0x218, how high over it they are
};
static_assert(sizeof(EntityAvatarWorldOfSportRostrumParams) == 0x21C);

const ObjectClass* EntityAvatarWorldOfSportRostrum_GetClass();                               // 0x82435B80
void EntityAvatarWorldOfSportRostrum_GetSize(ObjectSizes* sizes);                            // 0x82435B68
int32_t EntityAvatarWorldOfSportRostrum_Init(Object* object, const ObjCreateParams* params); // 0x82435C10
void EntityAvatarWorldOfSportRostrum_Slot6(Entity* entity, GameWorld* world);                // 0x82435CA0
void EntityAvatarWorldOfSportRostrum_HandleMessage(Object* object, void* message);           // 0x82435EF8
// Whether the other stands on a place no one has yet, which it then takes.
int32_t EntityAvatarWorldOfSportRostrum_GetClass_callback_helper(Entity* entity, const Entity* other); // 0x82436180
const EntityAudioPoint10* EntityAvatarWorldOfSportRostrum_util(const Entity* entity, uint32_t id); // 0x823A8C58
// The node's position in the entity's own space.
int32_t EntityAvatarWorldOfSportRostrum_util_823A8CD8(const EntityAudioPoint10* node, const Entity* entity,
                                                      Vec4* out); // 0x823A8CD8
// Takes what HudIndicators_AddForLocalPlayers added away again.
void HudIndicators_RemoveForLocalPlayers(Entity* entity, HudIndicatorSet* set, const Vec4* position); // 0x8253CF90

// The scoreboard, text scrolling along a 64 by 32 grid of lights.
struct EntityAvatarWorldOfSportScoreboardParams : AvatarParams
{
    AssetId lightTexture; // 0x1C0, the texture of a light
};
static_assert(sizeof(EntityAvatarWorldOfSportScoreboardParams) == 0x1C4);

constexpr int32_t kScoreboardTextLength = 2048;

// Its object; the text is too long for the union.
struct EntityWorldOfSportScoreboard : Entity
{
    D3DTexture* boardTexture;    // 0xAC0, what its model shows
    TextureRecord* lightTexture; // 0xAC4, the light's
    char16_t text[kScoreboardTextLength]; // 0xAC8, "scoreboard"
    float firstCharacterX;  // 0x1AC8, where firstCharacter is drawn
    void* font;             // 0x1AD0, "Common Arial"
    int32_t firstCharacter; // 0x1AD4, the first character drawn
    int32_t characterCount; // 0x1AD8, how many there are
};

const ObjectClass* EntityAvatarWorldOfSportScoreboard_GetClass();                               // 0x82436328
void EntityAvatarWorldOfSportScoreboard_GetSize(ObjectSizes* sizes);                            // 0x82436310
int32_t EntityAvatarWorldOfSportScoreboard_Init(Object* object, const ObjCreateParams* params); // 0x824363B0
void EntityAvatarWorldOfSportScoreboard_Destroy(Object* object);                                // 0x824364C8
void EntityAvatarWorldOfSportScoreboard_Slot5(Entity* entity, GameWorld* world);                // 0x82436530
void EntityAvatarWorldOfSportScoreboard_RenderTexture(EntityWorldOfSportScoreboard* entity);    // 0x82436578

// A sumo block, which only sounds its impacts.
struct EntityAvatarWorldOfSportSumoBlockParams : AvatarParams
{
    AssetId impactCue;    // 0x1C0, its impact cue
    float impactInterval; // 0x1C4, how long until it can play again
    float minImpulse;     // 0x1C8, the impulse it takes
};
static_assert(sizeof(EntityAvatarWorldOfSportSumoBlockParams) == 0x1CC);

const ObjectClass* EntityAvatarWorldOfSportSumoBlock_GetClass();                               // 0x82436B70
void EntityAvatarMiscAnimDelete_callback(ObjectSizes* sizes); // 0x82436B58, entityAvatarMiscAnimDelete's too
int32_t EntityAvatarWorldOfSportSumoBlock_Init(Object* object, const ObjCreateParams* params); // 0x82436C00
void EntityAvatarWorldOfSportSumoBlock_Slot5(Entity* entity, GameWorld* world);                // 0x82436C28

// The test track's hurdle. It has only the avatar's params, and its size step is MultiRef_callback_82443B20.
const ObjectClass* EntityPropsTestTrackHurdle_GetClass();                               // 0x82443B38
int32_t EntityPropsTestTrackHurdle_Init(Object* object, const ObjCreateParams* params); // 0x82443BC8
void EntityPropsTestTrackHurdle_Destroy(Object* object);                                // 0x82443C28
void EntityPropsTestTrackHurdle_Slot5(Entity* entity, GameWorld* world);                // 0x82443C80
void EntityPropsTestTrackHurdle_HandleMessage(Object* object, void* message);           // 0x82443CC8
