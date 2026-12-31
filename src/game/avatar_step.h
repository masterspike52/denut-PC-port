#pragma once

#include <cstdint>

#include "core/math.h"

struct CollisionInfo;
struct Entity;
struct InlineArray;
struct ModelInstance;
struct PhysicsWaterState;
struct RenderGraphInstance;
struct GameWorld;
struct LightProbes;
struct Frustum; // 0x82E1B5F4

// What avatar_Step (0x82218AC8) steps an entity with, in its order.

void avatar_UpdateVisibilityAndPulse(Entity* entity); // 0x82219B88, the viewports it's in view of, and its pulse
bool Frustum_SphereVisible(const Frustum* view, const Vec4* centre, float radius); // 0x82219AD0
void avatar_SpawnWaterImpactBubbles(Entity* entity, GameWorld* world);             // 0x8229E698
void avatar_UpdateAttachedFx(Entity* entity, GameWorld* world);                    // 0x8229D990
void avatar_UpdateModelAndTint(Entity* entity);    // 0x82219660, its model and what follows it
void avatar_StepNetObject(Entity* entity);     // 0x82216700, its net object
void avatar_SendNetChanges(Entity* entity); // 0x8236A890, sends its net object's changes when it's local
void avatar_UpdateNetFollow(Entity* entity);    // 0x822165E0, ends the move to where a remote one was last
void Entity_UpdateCollisionSoundsAndEffects(Entity* entity);    // 0x8221A8A0, its collision sounds and effects
void MovingPartList_UpdateSoundsAndEffects(InlineArray* parts, GameWorld* world); // 0x82349728, its bodies'
// Sounds and effects for the info's contacts, then forgets them. Far from every camera both run without contacts.
void CollisionInfo_UpdateSoundsAndEffects(CollisionInfo* info, Entity* entity, const PhysicsWaterState* water, float mass,
                          const Vec4& low, const Vec4& high, const Vec4& velocity, const Vec4& angularVelocity,
                          const Vec4& soundPosition); // 0x8221A668
void avatar_UpdateAmbientLight(Entity* entity); // 0x82218CD8, its model's ambient light
void RenderGraph_SetAmbientLight(LightProbes* probes, RenderGraphInstance* graph,
                                 const Matrix44* transform); // 0x82218D60
void ModelInstance_LightAttachments(const ModelInstance* instance,
                                 LightProbes* probes); // 0x822E7228, the attached models', all the way down
