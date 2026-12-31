#pragma once

#include <cstdint>

#include "core/math.h"

struct Array;
struct Entity;
struct GameWorld;
struct WorldActorGroups;
struct WorldCylinders;

// 64 bytes: a cylinder LevelElementCylinderVolume_Run (element type 41) adds to the world's 0x664 array.
struct LevelElementCylinderVolumeEntry
{
    Vec4 base;   // 0x00, the element's position, the cylinder's base
    Vec4 center; // 0x10, half the height above it, with w 0
    uint32_t unk20;
    uint32_t kindBits;   // 0x24, kind bits WorldCylinders_IsPointInside matches; 0 and 1 match any
    float height;        // 0x28, the height
    float radius;        // 0x2C, the radius
    float radiusSquared; // 0x30, radius squared
    uint32_t gameRef;    // 0x34, the element's
    uint16_t elementId;  // 0x38, the element's id
    uint8_t unk3A[2];
    uint32_t cylindersAddress; // 0x3C, the world's cylinders, as a 32-bit address
};

// 128 bytes: a member of a group, with the steering WorldActorGroup_SteerMembers works out for it.
struct WorldActorGroupMember
{
    Vec4 separation;     // 0x00, away from the members close by, scaled by separationWeight
    Vec4 cohesion;       // 0x10, towards the centre of those in view, scaled by cohesionWeight
    Vec4 alignment;      // 0x20, their forward axes, averaged and scaled by alignmentWeight
    Vec4 containment;    // 0x30, back towards its cylinder while outside it, scaled by containmentWeight
    Entity* entity;      // 0x40
    float neighborSpeed; // 0x44, the speed of the members close by, averaged
    uint8_t groupKindAndLookAngle[8];
    float viewAngle;        // 0x50, the angle another's forward axis has to be within, away from it
    float separationGap;    // 0x54, the gap at which they start pushing apart
    float separationWeight; // 0x58
    float cohesionWeight;   // 0x5C
    uint8_t unk60[4];
    float alignmentWeight; // 0x64
    uint8_t unk68[4];
    float containmentWeight; // 0x6C
    uint8_t unk70[0x10];
};

// 48 bytes: a group in the world's 0x638 array.
struct WorldActorGroup
{
    Vec4 gatherPoint; // 0x00, the point the group gathers at
    Vec4 forwardSum;  // 0x10, its members' forward axes summed, times their count
    int32_t index;    // 0x20, its index, matched against an entity's mind->groupId
    Entity* leader;   // 0x24, the member leading it
    Array* members;   // 0x28, WorldActorGroupMember
    uint32_t kind;    // 0x2C, the kind: 1 follows a leader; below 2 it keeps to cylinders of kind 2, 4 to kind 4
};

extern int32_t g_matchCylinderGameRefs; // never set: with it, cylinders also match by id

void WorldActorGroups_Update(WorldActorGroups* block); // 0x8226B3D0
void WorldActorGroup_SteerMembers(GameWorld* world, WorldActorGroup* entry); // 0x825116F0
WorldActorGroup* WorldActorGroups_FindGroupOf(WorldActorGroups* block,
                                                           const Entity* entity); // 0x82511678
bool WorldCylinders_IsPointInside(const WorldCylinders* cylinders, const Vec4& point, uint32_t kind, uint32_t id,
                           const LevelElementCylinderVolumeEntry** found); // 0x82512128
bool CylinderVolume_ContainsPoint(const LevelElementCylinderVolumeEntry* cylinder, const Vec4& point); // 0x82512230
