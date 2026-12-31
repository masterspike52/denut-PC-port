#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/asset_handlers.h"
#include "game/entity.h"

// An entity's physics systems joining its world, and the movingParts entry each of their bodies gets.

struct ModelInstance;
struct ModelInstanceAttachment;

// A Havok asset's physics chunk past its two texts. Its pointers are the asset's 32-bit addresses.
struct HavokPhysicsChunk : HavokPackfileChunk
{
    uint32_t partKeys; // 0x10, per body, its part's shape keys: their data and count, 8 bytes each
    uint32_t partCount;
    uint32_t indices;     // 0x18, what each part holds up, for BreakOffPartsRegistry_AddParts
    uint32_t indexCount;  // 0x1C, their count
    uint32_t bodyRecords; // 0x20, HavokBodyRecord records
    uint32_t bodyRecordCount;
    uint32_t bodyRecordIndices; // 0x28, per body, its bodyRecords entry, negative for none
    uint32_t bodyRecordIndexCount;
    uint32_t constraintNames; // 0x30, 64-byte names of g_interactSounds entries
    uint32_t constraintNameCount;
    uint32_t constraintNameIndices; // 0x38, per constraint, its constraintNames entry, negative for none
    uint32_t constraintNameIndexCount; // 0x3C
};
// 192 bytes each: what a body sounds like, how it takes to water ("float" or "sink") and its effects.
struct HavokBodyRecord
{
    char sound[0x40];    // 0x00
    char buoyancy[0x40]; // 0x40
    char effect[0x40];   // 0x80
};
static_assert(sizeof(HavokBodyRecord) == 192);

// Places the system by the entity's transform, gives its bodies their entries and adds it to the world; with a
// breakable body, its bodies become parts of the entity's. The last three are the chunk's fields of those names.
void Entity_AddPhysicsSystem(Entity* entity, void* body, HavokAsset* asset, ModelInstance* model,
                              HavokReferencedObject* system, const Matrix44& transform,
                              ModelInstanceAttachment* attachment, uint32_t keys, uint32_t indices,
                              uint32_t indexCount); // 0x822AF040

// The entity's new entry for the body: how it moves its bone, floats, sounds and stands in the navigation.
MovingPart* Entity_AddMovingPart(Entity* entity, void* body, void* entityBody, uint32_t bone,
                                                     void** bones, ModelInstanceAttachment* attachment, int32_t hasBone,
                                                     const Matrix44& matrix, const Vec4& scale, int32_t sinks,
                                                     const char* sound, const char* effect); // 0x82349358
// Gives an entry whose body isn't on a hinge its place in the navigation, when the world has one.
void MovingPart_CreateNavigation(MovingPart* entry); // 0x82349D58
// Puts its agent there: the shape from its attachment's model for a breakable body, else its box's outline.
Navigation* MovingPart_PlaceNavigationAgent(MovingPart* entry, const Vec4& scale); // 0x82349E98
// Its body's position, and its rotation as angles; false without a body.
bool MovingPart_GetPositionAndAngles(const MovingPart* entry, Vec4* position, float* angles); // 0x8234A1F0
bool MovingPart_UpdateNavigationBox(MovingPart* entry); // 0x8234A370, sets its navigation's box

// The entry's actuator, made and put in the world when it has none.
HavokReferencedObject* MovingPart_GetOrCreateActuator(MovingPart* entry); // 0x82349C98
