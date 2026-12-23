#pragma once

#include <cstdint>

#include "core/math.h"

struct Array;
struct Entity;
struct LevelElementLists;
struct LevelShape;
using AssetId = uint32_t;
struct Profile;
struct GameWorld;
struct WorldLevel;
class MultiplayerObject;
struct ChallengeGameRecord;
struct ObjectiveGroup;
struct MatchObjective;
struct WorldMessage;

// One objective kind's functions and size, 40 bytes on the Xbox.
struct ObjectiveKind
{
    void (*init)(MatchObjective*);                                                     // 0x00
    int32_t (*update)(MatchObjective*, int32_t, GameWorld*, Entity*, Profile*, float); // 0x04
    void (*destroy)(MatchObjective*);                                                  // 0x08
    int32_t (*getScore)(MatchObjective*, Profile*);                                    // 0x0C
    void (*getSideScores)(MatchObjective*, Profile*, int32_t*);                        // 0x10
    void (*draw)(MatchObjective*, uint32_t, uint32_t);                                 // 0x14
    void (*start)(MatchObjective*);                                                    // 0x18
    void (*stop)(MatchObjective*);                                                     // 0x1C
    void (*handleMessage)(MatchObjective*, const WorldMessage*);                       // 0x20
    uint32_t size;                                                                     // 0x24, the objective's size
};

extern const ObjectiveKind kObjectiveKinds[41]; // one per objective kind

// A point an objective marks, 60 bytes on the Xbox.
struct ObjectivePoint // 0x823D4C58
{
    int32_t shape;          // 0x00, its element's gateShape
    int32_t keepsState;     // 0x04, its element's pointKind; while set FnTable82100A40_util_823D4D20 leaves it alone
    float position[3];      // 0x08, the position
    float angles[3];        // 0x14, the angles
    float halfWidth;        // 0x20
    float halfExtent;       // 0x24
    float minSpeed;         // 0x28
    Entity* entity;         // 0x2C, the object at it, or null
    int32_t shownStates[2]; // 0x30, per player slot: the state it was last shown in
    uint16_t elementId;     // 0x38, its element
};

// The multiplayer game's objectives; the Xbox hands the ones that take the level its 0x1B60.
ObjectiveGroup* WorldHook4_util_825015F0(WorldLevel* level, int32_t id); // 0x825015F0
int32_t WorldHook4_util_824FC908(WorldLevel* level, int32_t id);         // 0x824FC908, state 9
void WorldHook4_shared_823D8D18(MatchObjective* objective); // 0x823D8D18, ends the objective

// Objective kind 3's finish message arrived for the rider's player value.
void FnTable82122488_util(WorldLevel* level, uint32_t value); // 0x82504DB8
// Puts the score, the pair and the time in the player's 0x2E4 field.
void FnTable82122488_util_helper(MultiplayerObject* player, int32_t score, const int32_t* pair, float time); // 0x824B2DC8

// Adds the world's objects with any of the flags, then the level's 0x14 ones, to the array; returns how many.
int32_t FnTable82100A40_shared_82549A38(GameWorld* world, uint32_t mask, Array** objects,
                                        uint32_t flags); // 0x82549A38
uint16_t FnTable82100A40_util_825496C0(const LevelElementLists* lists, uint32_t mask, int32_t group); // 0x825496C0
uint16_t FnTable82100A40_util_82549730(const LevelElementLists* lists, uint16_t id, uint32_t mask);   // 0x82549730

// Fills the point and shows it to each local player; selector 0 shows state 4, 1 state 1, others state 0.
void FnTable82100A40_shared_823D4C58(ObjectivePoint* point, int32_t shape, const Vec4* position, const float* angles,
                                     float halfWidth, float halfExtent, float minSpeed, Entity* entity, int32_t keepsState,
                                     int32_t selector, uint16_t elementId); // 0x823D4C58
void FnTable82100A40_util_823D4D20(ObjectivePoint* point, int32_t state, Profile* player); // 0x823D4D20

// Plays the level's multiplayer cue: 4 and 21 to 25 through the world's 0xB64 block, the rest of 0 to 20 and 26
// as sounds; 8 and others play nothing. The Xbox hands it the level's 0x1B98.
bool WorldHook4_util_823E7E90(WorldLevel* level, GameWorld* world, int32_t index); // 0x823E7E90

void Group8255A5E0(Profile* player); // 0x8255A5E0, hides the player's speed dial

// Who sits in the ride's next part of the kind (1 for any) after after's, or in its first without after; null when
// there's no such part or no one in it.
Entity* Vehicle_util_825F66B0(const Entity* ride, const Entity* after, int32_t kind); // 0x825F66B0
// Updates the vehicle's rider found by entity, or by seat when given; otherwise adds one.
void banjoactorNetObjVDTStateDriveVehicle_util_825F6540(Entity* vehicle, Entity* entity, int32_t kind,
                                                        const struct Entity_C40* seat, uint8_t unk2); // 0x825F6540

// Makes the asset's object at the cylinder region, scaled to fill it; its unscaled radius and height go out.
Entity* FnTable82100A40_shared(GameWorld* world, const LevelShape* region, const AssetId* asset,
                               float* radius, float* height); // 0x823AC738
