#include "game/worlds.h"

#include <cmath>
#include <cstring>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/vector_constants.h"
#include "game/asset_handlers.h"
#include "game/audio.h"
#include "game/audio_main.h"
#include "game/camera.h"
#include "game/draw_context.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_main.h"
#include "game/input.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/r1_audio.h"
#include "game/random_points.h"
#include "game/replay_recorder.h"
#include "game/session.h"
#include "game/world_effects.h"
#include "game/world_query.h"
#include "libraries/havok.h"
#include "physics/description.h"

namespace
{
constexpr int32_t kEmitterModelMade = 7;
constexpr uint32_t kModelAssetType = 5;
constexpr float kSpawnStopped = -1.0f; // spawnInterval; also timeLeft's "no limit"
constexpr float kSpawnBurst = -2.0f;
constexpr float kSpawnNone = -3.0f;
constexpr uint32_t kEmitterFlagTurnByAngles = 0x2; // spawn points are also turned by angles
constexpr uint32_t kEmitterFlagShapeEdge = 0x4;
constexpr uint32_t kEmitterFlagEndWhenDone = 0x8; // with no emitter left under it
constexpr uint32_t kEmitterFlagJitter = 0x10;
constexpr uint32_t kEmitterFlagFaceCamera = 0x80;
constexpr uint32_t kEmitterFlagSpin = 0x8000;
constexpr uint32_t kAttachNode = 0;
constexpr uint32_t kAttachModelNode = 1;
constexpr uint32_t kAttachFixed = 3;

// The PowerPC fsel: b when a >= 0, else c (also for a NaN).
float Fsel(float a, float b, float c)
{
    return a >= 0.0f ? b : c;
}

constexpr float kPi = 3.1415927f;
constexpr float kHalfPi = 1.5707964f;     // flt_82109808
constexpr float kTwoPi = 6.2831855f;      // flt_8210987C
constexpr float kChildEmitterTime = 0.01f; // flt_821051C0

// The particle's flags.
constexpr uint32_t kParticleCollideWorld = 0x1;
constexpr uint32_t kParticlePitchFromVelocity = 0x2;
constexpr uint32_t kParticleRandomSpinOnBounce = 0x4;
constexpr uint32_t kParticleYawFromVelocity = 0x8;
constexpr uint32_t kParticleCollideNearPlane = 0x10;
constexpr uint32_t kParticleSpin = 0x40;
constexpr uint32_t kParticleDrag = 0x80;
// The particle's runningFlags.
constexpr uint16_t kParticleOscillates = 0x1;
constexpr uint16_t kParticleRangesRun = 0x2;
constexpr uint16_t kParticleFrameRuns = 0x4;
constexpr uint16_t kParticleHasLife = 0x8;
constexpr uint32_t kEmitterFlagScriptByDistance = 0x4000;

// The last particle collision, at 0x82DF0C70 on the Xbox.
struct ParticleHit
{
    int32_t hitKind;     // 0x00, 0 none, 1 the world, 2 the camera's near plane
    uint8_t surfaceType; // 0x04, the surface's byte 0x23
    uint8_t unk05[3];
    uint32_t surfaceFlags; // 0x08, the surface's flags; 8 scales a bounce by the particle's bounceScale
    uint8_t unk0C[4];
    Vec4 normal;     // 0x10, the surface's normal
};
ParticleHit g_lastParticleHit; // 0x82DF0C70

// A particle script record's header.
struct ParticleScriptRecord
{
    uint32_t size; // 0x00, its size
    int32_t type;  // 0x04, its type; 2 ends the script
};

// The start of the hit records, types 7028 to 7037: most only apply while the particle's hits are from firstHit up to
// endHit (always when firstHit is 0), and then at the chance chance.
struct ParticleHitRecord
{
    ParticleScriptRecord unk00;
    uint8_t unk08[4];
    uint32_t firstHit; // 0x0C
    int32_t endHit;    // 0x10
    float chance;      // 0x14
};
struct ParticleHitSpawnRecord // 7029 and 7036
{
    ParticleHitRecord hit;   // 0x00
    AssetId emitterScriptId; // 0x18, the emitter script asset
    int32_t facesVelocity;   // 0x1C, set to face along the particle's velocity
    uint32_t events;         // 0x20, its events
};
struct ParticleHitEventRecord // 7031
{
    ParticleHitRecord hit; // 0x00
    uint32_t events;       // 0x18, its events, raised on a near plane hit
};
struct ParticleHitBounceRecord // 7032
{
    ParticleHitRecord hit;  // 0x00
    float velocityScale;    // 0x18, the particle's bounceScale
    float spinScale;        // 0x1C, the particle's spinBounceScale
    float rockScale;        // 0x20, scales angleRangeX to angleRangeZ
    int32_t randomizesSpin; // 0x24, set for a random spin
};
struct ParticleHitCueRecord // 7033
{
    ParticleHitRecord hit; // 0x00
    uint32_t soundCue;     // 0x18, the cue
};
struct ParticleHitEndRecord // 7034
{
    ParticleScriptRecord unk00;
    uint8_t unk08[4];
    uint32_t firstHit; // 0x0C, the first hit it applies on, or 0 for all
    float chance;      // 0x10, its chance
};
struct ParticleHitRumbleRecord // 7037
{
    ParticleHitRecord hit; // 0x00
    AssetId rumbleId;      // 0x18, the rumble asset
    uint32_t events;       // 0x1C, its events
};

// The other script records Particle_RunScript reads, by their fields' kinds.
struct ParticleScriptFloats
{
    ParticleScriptRecord unk00;
    float values[3]; // 0x08, a value, or a range's ends, then a third
};
struct ParticleScriptWords
{
    ParticleScriptRecord header; // 0x00
    uint32_t values[2];          // 0x08
};
struct ParticleScriptColorRecord // 7001, 7002, 7009 and 7010
{
    ParticleScriptRecord unk00;
    uint8_t channels[10]; // 0x08
};
struct ParticleScriptFadeRecord // 7009 and 7010: a colour, then the range of the fade's time
{
    ParticleScriptRecord unk00;
    uint8_t target[4]; // 0x08
    float timeMin;     // 0x0C
    float timeMax;     // 0x10
};
struct ParticleScriptRangesRecord // 7020, 7023 and 7027
{
    ParticleScriptRecord unk00;
    float valuesMin[3];      // 0x08, the lowest values
    float valuesMax[3];      // 0x14, the highest
    uint32_t startsAtRandom; // 0x20, start at random
    float start[3];          // 0x24, the start
    float speeds[3];         // 0x30, the speeds
};

constexpr uint32_t kParticleFlag20 = 0x20;
constexpr uint32_t kEmitterFlagStreaks = 0x2000;
constexpr float kDegreesToRadians = 0.017453292f; // flt_820FF5C0
constexpr float kMinFadeTime = 0x1.AD7F2Ap-23f;   // flt_82109B24
constexpr uint16_t kParticleDying = 0xFFFD;

// The game's inlined random number: an LCG step, its low 23 bits as the mantissa of a float in [1, 2).
uint32_t RandomBits()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return (g_randomSeed & 0x7FFFFF) | 0x3F800000;
}

// The same as a float in [0, 1).
float RandomUnit()
{
    const uint32_t bits = RandomBits();
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value - 1.0f;
}

// Whether a roll comes in under the chance; as on the Xbox, a NaN chance always does.
bool Roll(float chance)
{
    return !(RandomUnit() >= chance);
}

bool InHitWindow(const ParticleHitRecord* record, const Particle* particle)
{
    return !record->firstHit ||
           (particle->hitCount >= static_cast<int32_t>(record->firstHit) && particle->hitCount < record->endHit);
}

// Moves the value towards the target by the speed over the time; on arrival it lands there and the speed is cleared.
void Approach(float* value, float target, float* speed, float time)
{
    const float step = *speed * time;
    const float left = std::fabs(target - *value) - step;
    *speed = left >= 0.0f ? *speed : 0.0f;
    const float move = left >= 0.0f ? step : 0.0f;
    const float current = *value;
    *value = left >= 0.0f ? (target - current >= 0.0f ? move : -move) + current : target;
}

// An angle brought to [-pi, pi] by whole turns.
float WrapAngle(float angle)
{
    constexpr float kInvTwoPi = 0.15915494f;     // flt_82109928
    constexpr double kTwoPiDouble = 6.2831854820251465; // dbl_82109930
    const float turns = angle * kInvTwoPi;
    const float whole = static_cast<float>(std::nearbyint(turns));
    return static_cast<float>((static_cast<double>(turns) - whole) * kTwoPiDouble);
}

// The world's frame time, or 0 while its clock is held.
float EmitterFrameTime(const GameWorld* world)
{
    return world->clock.stopTime <= 0.0f ? world->clock.timeScale * g_frameTime : 0.0f;
}

Vec4 VecAdd(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 VecSub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 VecScale(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

Vec4 VecMul(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w};
}

float RandomBetween(float low, float high)
{
    return (high - low) * RandomUnit() + low;
}

// x, y and z of v through the first three rows of the matrix, plus its last row.
Vec4 TransformPoint(const Matrix44& m, const Vec4& v)
{
    const Vec4 zPart = VecAdd(VecScale(m.r[2], v.z), m.r[3]);
    const Vec4 yPart = VecAdd(VecScale(m.r[1], v.y), zPart);
    return VecAdd(VecScale(m.r[0], v.x), yPart);
}

Vec4 RotateByEmitter(const ParticleEmitter* emitter, const Vec4& v)
{
    return TransformPoint(emitter->rotation, v);
}

// The rotation from rotationAngles's angles, as in Vector3_RotateByEuler, with v76 (0, 0, 0, 1) as the last row.
void BuildRotation(ParticleEmitter* emitter)
{
    float sa;
    float ca;
    float sb;
    float cb;
    float sc;
    float cc;
    Math_SinCos(emitter->rotationAngles[0], &sa, &ca);
    Math_SinCos(emitter->rotationAngles[1], &sb, &cb);
    Math_SinCos(emitter->rotationAngles[2], &sc, &cc);
    emitter->rotation.r[0] = Vec4{sb * sa * sc + cc * cb, sc * ca, sc * cb * sa - cc * sb, 0.0f};
    emitter->rotation.r[1] = Vec4{sb * sa * cc - sc * cb, cc * ca, sc * sb + cc * cb * sa, 0.0f};
    emitter->rotation.r[2] = Vec4{sb * ca, -sa, cb * ca, 0.0f};
    emitter->rotation.r[3] = Vec4{kVecUnitW.x, kVecUnitW.y, kVecUnitW.z, kVecUnitW.w};
}

// Moves the three angles by their speed over the time.
void AdvanceAngles(float* angles, const float* speed, float time)
{
    for (int32_t i = 0; i < 3; ++i)
        angles[i] = speed[i] * time + angles[i];
}

// Moves offsetAngles by its speed, and rotationAngles too under the spin flag.
void AdvanceEmitterAngles(ParticleEmitter* emitter, float time)
{
    AdvanceAngles(emitter->offsetAngles, emitter->offsetSpinSpeeds, time);
    if (emitter->flags & kEmitterFlagSpin)
    {
        emitter->rotationChanged = 1;
        AdvanceAngles(emitter->rotationAngles, emitter->rotationSpeeds, time);
    }
}

// An emitter by its index: bits 8-15 pick the table, bits 0-7 the entry.
ParticleEmitter* EmitterAt(const ParticleManager* emitters, int32_t index)
{
    return emitters->tables[(index >> 8) & 0xFF]->entries[index & 0xFF];
}

// Sets a hit's child emitter off as a burst and runs it once.
void StartChild(GameWorld* world, ParticleEmitter* child)
{
    child->spawnInterval = kSpawnBurst;
    ParticleEmitter_FollowAttachment(child, kChildEmitterTime);
    child->hasPendingBurst = 1;
    child->updateCount = 1;
    child->awaitsDraw = 0;
    child->lastPosition = child->currentPosition;
    ParticleEmitter_Update(world, child, kChildEmitterTime);
}

// Fills the static spawn parameters with a position and angles.
void SetSpawnPlace(ParticleSpawnParams* params, const Vec4& position, const float* angles)
{
    params->position[0] = position.x;
    params->position[1] = position.y;
    params->position[2] = position.z;
    params->flags |= 1 | 4;
    params->angles[0] = angles[0];
    params->angles[1] = angles[1];
    params->angles[2] = angles[2];
}

void FreeUsedParticles(ParticleEmitter* emitter)
{
    for (int32_t i = 0; i < emitter->capacity; ++i)
    {
        Particle* const particle = &emitter->Particles()[i];
        if (particle->nextFree == kParticleInUse)
            ParticleEmitter_FreeParticle(emitter, particle);
    }
}
} // namespace

// 0x821BB5F0. Updates each emitter's model, then runs and drops the emitters whose model is made.
void ParticleManager_UpdateModelEmitters(ParticleManager* emitters)
{
    for (ParticleEmitterTable* const table : emitters->tables)
    {
        GameWorld* const world = emitters->world;
        for (int32_t i = 0; i < table->count; ++i)
        {
            ParticleEmitter* const emitter = table->entries[i];
            if (!emitter)
                continue;
            ParticleEmitter_UpdateModel(world, emitter);
            if (emitter->state == kEmitterModelMade && !ParticleEmitter_Update(world, emitter, EmitterFrameTime(world)))
                ParticleEmitterTable_DestroyAt(table, i);
        }
    }
}

// 0x8226D238. Runs and drops the emitters whose model isn't made.
void ParticleManager_UpdateModellessEmitters(ParticleManager* emitters)
{
    for (ParticleEmitterTable* const table : emitters->tables)
    {
        GameWorld* const world = emitters->world;
        for (int32_t i = 0; i < table->count; ++i)
        {
            ParticleEmitter* const emitter = table->entries[i];
            if (emitter && emitter->state != kEmitterModelMade &&
                !ParticleEmitter_Update(world, emitter, EmitterFrameTime(world)))
                ParticleEmitterTable_DestroyAt(table, i);
        }
    }
}

// 0x82325280. Destroys the emitter in the slot, as ParticleEmitter_Destroy without force, and empties the slot.
void ParticleEmitterTable_DestroyAt(ParticleEmitterTable* table, int32_t index)
{
    ParticleEmitter_Destroy(table->entries[index], false);
    table->entries[index] = nullptr;
}

// 0x82324D50. Frees the emitter and everything it holds; without force, one with a draw object only flags that.
void ParticleEmitter_Destroy(ParticleEmitter* emitter, bool force)
{
    if (!force && emitter->drawObject)
    {
        ParticleEmitterObject* const owner = emitter->drawObject;
        owner->emitterInUse = 0;
        owner->isReleased = 1;
        emitter->drawObject = nullptr;
        return;
    }

    GameWorld* const world = emitter->manager->world;
    FreeUsedParticles(emitter);
    AudioEmitter_Release(&emitter->sound, true, 0);
    if (emitter->model)
        DelayedRelease_Free(emitter->model);
    if (emitter->debrisAsset)
        Asset_Release(emitter->debrisAsset);

    if (world->effectManager)
    {
        if (auto* const system = static_cast<EffectGroupSystem*>(world->effectManager->systems[kEffectGroupSystem]))
        {
            for (EffectRenderer::Node* node = system->firstNode; node; node = node->next)
            {
                auto* const item = static_cast<EffectGroupInstance*>(node->instance);
                if (item && item->emitter == emitter)
                {
                    item->emitterIndex = -1;
                    item->emitter = nullptr;
                    item->ownerEffect->isActive = 0;
                    break;
                }
            }
        }
    }

    if (emitter->script && emitter->ownsScript)
        Asset_Release(emitter->script);
    if (!emitter->borrowsTexture && emitter->texture)
        Asset_Release(emitter->texture);
    if (!emitter->borrowsSecondTexture && emitter->secondTexture)
        Asset_Release(emitter->secondTexture);
    for (void* const asset : emitter->definitionAssets)
    {
        if (asset)
            Asset_Release(asset);
    }
    if (ParticleEmitter* const parent = emitter->parent)
    {
        --parent->holderCount;
        if (parent->childIndex != -1 && EmitterAt(parent->manager, parent->childIndex) == emitter)
            parent->childIndex = -1;
    }
    Mem_Free(emitter);
}

// 0x82325490. Lets go of the emitter's own assets and its model, freeing its particles with the model.
void ParticleEmitter_ReleaseAssets(ParticleEmitter* emitter)
{
    if (emitter->texture && !emitter->borrowsTexture)
    {
        Asset_Release(emitter->texture);
        emitter->texture = nullptr;
    }
    if (emitter->secondTexture && !emitter->borrowsSecondTexture)
    {
        Asset_Release(emitter->secondTexture);
        emitter->secondTexture = nullptr;
    }
    if (emitter->model)
    {
        DelayedRelease_Free(emitter->model);
        emitter->model = nullptr;
        FreeUsedParticles(emitter);
    }
    if (emitter->debrisAsset)
    {
        Asset_Release(emitter->debrisAsset);
        emitter->debrisAsset = nullptr;
    }
}

// 0x82327948. Makes the model the emitter asks for in pendingModelId, then updates its particles once it has one.
void ParticleEmitter_UpdateModel(GameWorld* world, ParticleEmitter* emitter)
{
    if (emitter->pendingModelId)
    {
        ParticleEmitter_ReleaseAssets(emitter);
        FreeUsedParticles(emitter);
        emitter->model = ModelInstance_Create(&emitter->pendingModelId, 0, nullptr, 0);
        ModelObjectState_UpdateShownObjects(&emitter->model->objectState, 0);
        AssetId id = 0;
        if (emitter->pendingModelId)
        {
            id = emitter->pendingModelId;
            AssetId_SetType(&id, kModelAssetType);
        }
        emitter->debrisAsset = Asset_Get(&id, 0);
        emitter->state = kEmitterModelMade;
        emitter->pendingModelId = 0;
    }
    if (emitter->state == kEmitterModelMade)
        ParticleEmitter_UpdateParticles(world, emitter, EmitterFrameTime(world));
}

// 0x82327078. Updates the used particles, freeing finished ones, and rebuilds the box around them from the
// emitter's position.
void ParticleEmitter_UpdateParticles(GameWorld* world, ParticleEmitter* emitter, float time)
{
    emitter->boundsLow = emitter->position;
    emitter->boundsHigh = emitter->position;
    // Uninitialised on the Xbox, and a hit leaves hits as the particle before set it.
    int32_t hit = 0;
    int32_t hits = 0;
    for (uint16_t i = 0; i < emitter->capacity; ++i)
    {
        Particle* const particle = &emitter->Particles()[i];
        if (particle->nextFree != kParticleInUse)
            continue;
        if (!ParticleEmitter_UpdateParticle(world, particle, time, &hit, &hits))
        {
            ParticleEmitter_FreeParticle(emitter, particle);
            continue;
        }
        const float radius = particle->radius;
        float* const min = &emitter->boundsLow.x;
        float* const max = &emitter->boundsHigh.x;
        for (int32_t axis = 0; axis < 3; ++axis)
        {
            const float low = (&particle->position.x)[axis] - radius;
            min[axis] = Fsel(min[axis] - low, low, min[axis]);
        }
        for (int32_t axis = 0; axis < 3; ++axis)
        {
            const float high = (&particle->position.x)[axis] + radius;
            max[axis] = Fsel(max[axis] - high, max[axis], high);
        }
        if (hit && hits == 1)
            ParticleEmitter_PlayHitEffects(world, emitter, particle, RandomUnit() < 0.5f);
    }
}

// 0x8232B170. Runs the particle for the time: its life, animations, movement and script; false once it's done.
// hit is set when its collision check hit; otherwise hits gets its hit count.
bool ParticleEmitter_UpdateParticle(GameWorld* world, Particle* particle, float time, int32_t* hit,
                                    int32_t* hits)
{
    const uint16_t flags = particle->runningFlags;
    ParticleEmitter* const emitter = particle->emitter;
    if (flags & kParticleHasLife)
    {
        if (particle->lifeLeft <= time)
            return false;
        particle->lifeLeft -= time;
    }
    if (flags & kParticleFrameRuns)
        AnimatedRange_Update(&particle->frameRange, time);

    int32_t events = 0;
    if (Particle_Move(world, particle, &events, time))
    {
        *hit = 1;
        return events == 0;
    }
    *hit = 0;
    *hits = particle->hitCount;
    ParticleColorFade_Update(&particle->colorFade, time);
    Approach(&particle->radius, particle->targetRadius, &particle->radiusSpeed, time);
    // The Xbox passes no time here; f1 still holds it from the fade.
    if (particle->runningFlags & kParticleOscillates)
        SineOscillator3_Update(&particle->oscillator, time);
    if (particle->runningFlags & kParticleRangesRun)
    {
        AnimatedRange_Update(&particle->angleRangeX, time);
        AnimatedRange_Update(&particle->angleRangeY, time);
        AnimatedRange_Update(&particle->angleRangeZ, time);
    }
    particle->scriptWait -= time;

    if (emitter->flags & kEmitterFlagScriptByDistance)
    {
        const Vec4 offset = VecSub(particle->position, emitter->position);
        if (!(offset.x * offset.x + offset.y * offset.y + offset.z * offset.z <= emitter->nearScriptDistanceSquared))
        {
            if (!emitter->nearScript)
            {
                // The Xbox stores the find before this one, so a single 7006 record leaves nearScript null.
                const auto* record = static_cast<const uint8_t*>(particle->script);
                const void* found = nullptr;
                for (;;)
                {
                    const auto* header = reinterpret_cast<const ParticleScriptRecord*>(record);
                    if (header->type == 2)
                        break;
                    if (header->type == 7006)
                    {
                        emitter->nearScript = found;
                        found = record + header->size;
                    }
                    record += header->size;
                }
            }
            if (emitter->nearScript)
                particle->script = emitter->nearScript;
        }
    }
    return Particle_RunScript(particle, &particle->script);
}

// 0x8232B878. Moves the values the flags pick towards their targets; every 6th update the ones that arrived stop.
void ParticleColorFade_Update(ParticleColorFade* fade, float time)
{
    const uint32_t flags = fade->movingParts;
    if (flags & 1)
    {
        for (int32_t i = 0; i < 3; ++i)
            Approach(&fade->currentValues[i], fade->targets[i], &fade->speeds[i], time);
    }
    if (flags & 2)
        Approach(&fade->currentValues[3], fade->targets[3], &fade->speeds[3], time);
    if (flags & 4)
        Approach(&fade->currentValues[4], fade->targets[4], &fade->speeds[4], time);
    if (fade->checkCountdown-- > 0)
        return;
    if ((flags & 1) && fade->currentValues[0] == fade->targets[0] && fade->currentValues[1] == fade->targets[1] &&
        fade->currentValues[2] == fade->targets[2])
        fade->movingParts &= ~1u;
    if ((flags & 2) && fade->currentValues[3] == fade->targets[3])
        fade->movingParts &= ~2u;
    if ((flags & 4) && fade->currentValues[4] == fade->targets[4])
        fade->movingParts &= ~4u;
    fade->checkCountdown = 5;
}

// 0x8234ABB0. Where the rigid body is at its world's current time.
Vec4 HavokRigidBody_GetCurrentPosition(void* body)
{
    Matrix44 transform;
    hkpMotion_approxTransformAt(HavokEntity_Motion(body), hkpWorld_GetCurrentTime(HavokEntity_World(body)), &transform);
    return transform.r[3];
}

// 0x8234ABF8. A fixed body on the shape, belonging to owner.
HavokReferencedObject* RigidBody_CreateFixed(const HavokReferencedObject* shape, void* owner, float friction,
                                             float restitution, const Vec4& position, const Vec4& rotation)
{
    constexpr int8_t kMotionFixed = 7;
    constexpr int32_t kBodySize = 0x200;
    constexpr int32_t kBodyMemoryClass = 45;
    LoadingScreen_RunBeside([shape] { physics::PrepareShape(shape); });
    HavokRigidBodyCinfo info;
    hkpRigidBodyCinfo_ctor(&info);
    info.collisionFilterInfo = 1;
    info.motionType = kMotionFixed;
    info.position = position;
    info.quality = 1;
    info.rotation = rotation;
    info.materialAndLimits[2] = friction;
    info.shape = shape;
    info.materialAndLimits[3] = restitution;
    info.contactShapeKeyCount = 2;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kBodySize, kBodyMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kBodySize;
    HavokReferencedObject* const body = hkpRigidBody_ctorWithCinfo(memory, &info);
    HavokEntity_SetUserData(body, owner);
    return body;
}

// 0x8221CFC8
void HavokRigidBody_GetCurrentPositionAndRotation(void* body, Vec4* position, Vec4* rotation)
{
    Matrix44 transform;
    hkpMotion_approxTransformAt(HavokEntity_Motion(body), hkpWorld_GetCurrentTime(HavokEntity_World(body)), &transform);
    hkQuaternion_setFromRotation(rotation, &transform);
    *position = transform.r[3];
}

// 0x8234ACD8. A dynamic body on the shape, belonging to owner.
HavokReferencedObject* RigidBody_CreateDynamic(const HavokReferencedObject* shape, void* owner, uint32_t filterInfo,
                                               const HavokMassProperties* mass, float friction, float restitution,
                                               const Vec4& position, const Vec4& rotation)
{
    constexpr int8_t kMotionDynamic = 1;
    constexpr int32_t kBodySize = 0x200;
    constexpr int32_t kBodyMemoryClass = 45;
    HavokRigidBodyCinfo info;
    hkpRigidBodyCinfo_ctor(&info);
    info.collisionFilterInfo = filterInfo;
    info.shape = shape;
    info.position = position;
    info.rotation = rotation;
    for (int32_t i = 0; i < 3; ++i)
        info.inertiaTensor[i] = mass->inertiaTensor[i];
    info.centerOfMass = mass->centerOfMass;
    info.mass = mass->mass;
    info.materialAndLimits[2] = friction;
    info.materialAndLimits[3] = restitution;
    info.motionType = kMotionDynamic;
    info.deactivationTypes[0] = 2;
    info.quality = 4;
    info.contactShapeKeyCount = 2;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kBodySize, kBodyMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kBodySize;
    HavokReferencedObject* const body = hkpRigidBody_ctorWithCinfo(memory, &info);
    HavokEntity_SetUserData(body, owner);
    return body;
}

// 0x82324168. Sweeps from to to through the world (a sphere when radius isn't 0), to stopping at a hit whose surface
// then goes to g_lastParticleHit.
bool World_SweepParticle(GameWorld* world, const Vec4* from, Vec4* to, float radius)
{
    constexpr uint32_t kParticleQueryMask = 0x1000C;
    WorldQuery* entry = WorldQueries_ClaimQuery(world->queries);
    const int32_t hit = radius == 0.0f ? WorldQuery_CastRay(entry, from, to, kParticleQueryMask, 0, 0)
                                       : WorldQuery_SphereCast(entry, from, to, radius, kParticleQueryMask, 0, 0, 0);
    if (hit)
    {
        const auto* record = reinterpret_cast<const CastHit*>(entry->results[0].hits->begin);
        g_lastParticleHit.surfaceType = record->surface;
        g_lastParticleHit.surfaceFlags = record->surfaceFlags;
        g_lastParticleHit.normal = record->normal;
    }
    entry->ignored.count = 0;
    entry->ignored.end = entry->ignored.data;
    entry->world->objectGrid.slotsInUse[entry->slot] = 0;
    return hit != 0;
}

// 0x823243B0. Moves the particle for the time. With a rigid body it just follows the body; otherwise it moves by its
// velocity, checked every few updates against the near plane or the world, then turns, falls and slows. True when
// that check hit; events then gets what the hit records raised.
bool Particle_Move(GameWorld* world, Particle* particle, int32_t* events, float time)
{
    if (particle->isResting)
        return false;
    if (void* const body = particle->body)
    {
        particle->position = HavokRigidBody_GetCurrentPosition(body);
        Matrix44 transform;
        hkpMotion_approxTransformAt(HavokEntity_Motion(body), hkpWorld_GetCurrentTime(HavokEntity_World(body)), &transform);
        Vec4 rotation;
        hkQuaternion_setFromRotation(&rotation, &transform);
        QuaternionToAngles(rotation, particle->angles);
        return false;
    }

    Vec4 next = VecAdd(VecScale(particle->velocity, time), particle->position);
    if (--particle->collisionCheckCountdown > 0)
    {
        g_lastParticleHit.hitKind = 0;
    }
    else
    {
        bool hitSomething = false;
        if ((particle->flags & kParticleCollideNearPlane) &&
            Particle_ClipMoveToNearPlane(&particle->lastCheckPosition, &next, &g_lastParticleHit.normal))
        {
            particle->checksSinceHit = 0;
            g_lastParticleHit.hitKind = 2;
            g_lastParticleHit.surfaceType = 0;
            hitSomething = true;
        }
        else if ((particle->flags & kParticleCollideWorld) &&
                 World_SweepParticle(world, &particle->lastCheckPosition, &next, particle->radius * particle->collisionRadiusScale))
        {
            if (!particle->checksSinceHit)
                particle->isResting = 1;
            g_lastParticleHit.hitKind = 1;
            particle->checksSinceHit = 0;
            hitSomething = true;
        }
        else
        {
            ++particle->checksSinceHit;
            particle->collisionCheckCountdown = 3;
            g_lastParticleHit.hitKind = 0;
        }
        if (hitSomething)
        {
            particle->position = next;
            ++particle->hitCount;
            *events = Particle_RunHitScript(world, particle); // 0x8232B130
        }
        particle->lastCheckPosition = next;
    }
    particle->position = next;

    float angle;
    if ((particle->flags & kParticlePitchFromVelocity) && Vector3_PitchAngle(&angle, particle->velocity))
        particle->angles[0] = angle - kHalfPi;
    if ((particle->flags & kParticleYawFromVelocity) && Vector3_ToYaw(&angle, particle->velocity))
        particle->angles[1] = angle;
    if (particle->flags & kParticleSpin)
        AdvanceAngles(particle->angles, particle->angularVelocity, time);
    if (particle->angleWrapCountdown-- <= 0)
    {
        for (float& value : particle->angles)
            value = WrapAngle(value);
        particle->angleWrapCountdown = 8;
    }
    particle->velocity.y = particle->verticalAcceleration * time + particle->velocity.y;
    if (particle->flags & kParticleDrag)
    {
        const float slow = particle->drag * time;
        particle->velocity = VecScale(particle->velocity, 1.0f - Fsel(slow - 1.0f, 1.0f, slow));
    }
    return g_lastParticleHit.hitKind != 0;
}

// 0x823A8200. Cuts the segment at the plane z = -5 in g_viewMatrix's space: true when it crosses, with to moved
// back to there. normal, when given, gets the plane's normal through the same matrix.
bool Particle_ClipMoveToNearPlane(const Vec4* from, Vec4* to, Vec4* normal)
{
    static const Vec4 kPlane{0.0f, 0.0f, -1.0f, 0.0f}; // unk_82DA29A0
    constexpr float kPlaneOffset = 5.0f;               // flt_82104B08
    const Vec4 start = TransformPoint(g_viewMatrix, *from);
    const Vec4 delta = VecSub(TransformPoint(g_viewMatrix, *to), start);
    float t;
    if (!Plane_IntersectSegment(&kPlane, kPlaneOffset, &start, &delta, &t))
        return false;
    *to = VecAdd(VecScale(VecSub(*to, *from), t), *from);
    if (normal)
        *normal = TransformPoint(g_viewMatrix, kPlane);
    return true;
}

// 0x82324240. Bounces the particle off the last hit's surface: slowed by bounceScale on a surface with flag 8, its spin
// picked at random or scaled by spinBounceScale, then its velocity mirrored in the normal.
void Particle_Bounce(Particle* particle)
{
    if (g_lastParticleHit.surfaceFlags & 8)
        particle->velocity = VecScale(particle->velocity, particle->bounceScale);
    if (particle->flags & kParticleRandomSpinOnBounce)
    {
        const float half = (particle->angularVelocity[2] + particle->angularVelocity[1] + particle->angularVelocity[0]) * 0.5f;
        particle->angularVelocity[0] = RandomBetween(-half, half);
        particle->angularVelocity[1] = RandomBetween(-half, half);
        particle->angularVelocity[2] = RandomBetween(-half, half);
        particle->flags |= kParticleSpin;
    }
    else
    {
        for (float& speed : particle->angularVelocity)
            speed *= particle->spinBounceScale;
    }
    const Vec4& normal = g_lastParticleHit.normal;
    const Vec4& velocity = particle->velocity;
    const float dot = velocity.x * normal.x + velocity.y * normal.y + velocity.z * normal.z;
    particle->velocity = VecSub(velocity, VecScale(normal, dot + dot));
}

// 0x8232A738. Where to put what the particle's hit makes: 0.05 out along the surface normal, with the normal's
// angles, the yaw turned by pi.
void Particle_GetHitPlacement(const Particle* particle, Vec4* position, float* angles)
{
    constexpr float kOut = 0.05f; // 0x82108A2C
    *position = particle->position;
    const Vec4 normal = g_lastParticleHit.normal;
    Vector3_ToPitchYaw(&angles[0], &angles[1], normal);
    angles[2] = 0.0f;
    angles[1] += kPi;
    *position = VecAdd(VecScale(normal, kOut), *position);
}

float g_particleFastFallSpeed = -20.0f; // 0x82DA32C8

// 0x82329930. A 7006 record's condition: 0 rising, 1 not falling faster than g_particleFastFallSpeed, 2 the colour
// still fading, 3 under three hits, 4 no hits, 5 scriptWait positive.
bool Particle_IsScriptConditionMet(const Particle* particle, const void* record)
{
    switch (static_cast<const ParticleScriptWords*>(record)->values[0])
    {
    case 0:
        return particle->velocity.y >= 0.0f;
    case 1:
        return !(particle->velocity.y < g_particleFastFallSpeed);
    case 2:
        for (const float speed : particle->colorFade.speeds)
        {
            if (speed != 0.0f)
                return true;
        }
        return false;
    case 3:
        return particle->hitCount < 3;
    case 4:
        return particle->hitCount == 0;
    case 5:
        return particle->scriptWait > 0.0f;
    default:
        return false;
    }
}

// 0x8232BAB8. Fades the colour's first three values to r, g and b over time; with no time they're set at once.
void ParticleColorFade_SetTargetRgb(ParticleColorFade* fade, uint8_t r, uint8_t g, uint8_t b, float time)
{
    fade->targets[1] = static_cast<float>(g);
    fade->targets[0] = static_cast<float>(r);
    fade->targets[2] = static_cast<float>(b);
    for (int32_t i = 0; i < 3; ++i)
    {
        if (!(time <= kMinFadeTime))
        {
            fade->speeds[i] = std::fabs(fade->targets[i] - fade->currentValues[i]) / time;
        }
        else
        {
            fade->currentValues[i] = fade->targets[i];
            fade->speeds[i] = 0.0f;
        }
    }
    if (fade->speeds[0] == 0.0f && fade->speeds[1] == 0.0f && fade->speeds[2] == 0.0f)
        fade->movingParts &= ~1u;
    else
        fade->movingParts |= 1u;
}

// 0x82324838. Sets the particle's spin; a rigid body gets it as its angular velocity instead of flag 0x40.
void Particle_SetSpin(Particle* particle, const float* angles)
{
    particle->angularVelocity[0] = angles[0];
    particle->angularVelocity[1] = angles[1];
    particle->angularVelocity[2] = angles[2];
    if (void* const body = particle->body)
    {
        const Vec4 velocity{particle->angularVelocity[0], particle->angularVelocity[1], particle->angularVelocity[2], 0.0f};
        hkpRigidBody_setAngularVelocity(body, &velocity);
        return;
    }
    if (EulerAngles_IsZero(angles))
        particle->flags &= ~kParticleSpin;
    else
        particle->flags |= kParticleSpin;
}

// 0x8232B370. Starts the particle's sine waves between low and high, at speeds in degrees a second from phases in
// degrees (or random ones); they stay off when low and high are within 0.05 or, without random, the speeds within 10.
void Particle_StartOscillation(Particle* particle, const Vec4* phases, int32_t random, const Vec4* speeds,
                                  const Vec4* low, const Vec4* high)
{
    constexpr float kSameBound = 0.05f;  // 0x82108A2C
    constexpr float kStillSpeed = 10.0f; // 0x821089C0
    const auto within = [](float a, float b, float c, float bound) {
        return a >= -bound && a <= bound && b >= -bound && b <= bound && c >= -bound && c <= bound;
    };
    const Vec4 span = VecSub(*low, *high);
    if (within(span.x, span.y, span.z, kSameBound) ||
        (!random && within(speeds->x, speeds->y, speeds->z, kStillSpeed)))
    {
        particle->runningFlags &= ~kParticleOscillates;
        return;
    }
    SineOscillator3& oscillator = particle->oscillator;
    float start[3];
    if (random)
    {
        start[2] = Random_AngleInRange(0.0f, kTwoPi);
        start[1] = Random_AngleInRange(0.0f, kTwoPi);
        start[0] = Random_AngleInRange(0.0f, kTwoPi);
    }
    else
    {
        start[0] = phases->x * kDegreesToRadians;
        start[1] = phases->y * kDegreesToRadians;
        start[2] = phases->z * kDegreesToRadians;
    }
    oscillator.phases[0] = start[0];
    oscillator.phases[1] = start[1];
    oscillator.phases[2] = start[2];
    oscillator.phases[3] = 0.0f;
    oscillator.wrapCountdown = 10;
    oscillator.speeds[0] = speeds->x * kDegreesToRadians;
    oscillator.speeds[1] = speeds->y * kDegreesToRadians;
    oscillator.speeds[2] = speeds->z * kDegreesToRadians;
    oscillator.speeds[3] = 0.0f;
    const float lows[3] = {low->x, low->y, low->z};
    const float highs[3] = {high->x, high->y, high->z};
    for (int32_t i = 0; i < 3; ++i)
    {
        oscillator.amplitudes[i] = (highs[i] - lows[i]) * 0.5f;
        oscillator.centres[i] = oscillator.amplitudes[i] + lows[i];
    }
    SineOscillator3_Update(&oscillator, 0.0f);
    particle->runningFlags |= kParticleOscillates;
}

// 0x8232B570. Runs the particle's angleRangeX to angleRangeZ between low and high at speeds, from start or at random;
// they stay off when low and high are within 0.1 of each other as angles or, without random, the speeds within 5.
void Particle_StartAngleRanges(Particle* particle, const float* start, int32_t random, const float* speeds,
                                  const float* low, const float* high)
{
    constexpr float kSameAngle = 0.1f; // flt_820FF3BC
    constexpr float kStillSpeed = 5.0f; // flt_82104B08
    if ((Math_AngleDiffWithin(low[0], high[0], kSameAngle) && Math_AngleDiffWithin(low[1], high[1], kSameAngle) &&
         Math_AngleDiffWithin(low[2], high[2], kSameAngle)) ||
        (!random && Math_AngleDiffWithin(speeds[0], 0.0f, kStillSpeed) &&
         Math_AngleDiffWithin(speeds[1], 0.0f, kStillSpeed) && Math_AngleDiffWithin(speeds[2], 0.0f, kStillSpeed)))
    {
        particle->runningFlags &= ~kParticleRangesRun;
        return;
    }
    AnimatedRange* ranges[3] = {&particle->angleRangeX, &particle->angleRangeY, &particle->angleRangeZ};
    for (AnimatedRange* range : ranges)
        *range = AnimatedRange{};
    for (int32_t i = 0; i < 3; ++i)
        AnimatedRange_SetBounds(ranges[i], low[i], high[i]);
    for (int32_t i = 0; i < 3; ++i)
        AnimatedRange_SetSpeed(ranges[i], speeds[i]);
    float values[3];
    if (random)
    {
        values[2] = Random_AngleInRange(low[2], high[2]);
        values[1] = Random_AngleInRange(low[1], high[1]);
        values[0] = Random_AngleInRange(low[0], high[0]);
    }
    else
    {
        values[0] = start[0];
        values[1] = start[1];
        values[2] = start[2];
    }
    for (int32_t i = 0; i < 3; ++i)
    {
        AnimatedRange* range = ranges[i];
        const float value = Fsel(values[i] - range->lowerBound, values[i], range->lowerBound);
        range->current = Fsel(values[i] - range->upperBound, range->upperBound, value);
    }
    for (AnimatedRange* range : ranges)
    {
        if (range->lowerBound != range->upperBound)
            range->flags = kAnimatedRangeRising | kAnimatedRangeBounce;
    }
    particle->runningFlags |= kParticleRangesRun;
}

namespace
{
// The time a fade record picks from its range, kept in the particle's waitRange until the range changes.
float PickFadeTime(Particle* particle, float low, float high)
{
    if (particle->waitRange[0] != low || particle->waitRange[1] != high)
    {
        particle->waitRange[2] = RandomBetween(low, high);
        particle->waitRange[0] = low;
        particle->waitRange[1] = high;
    }
    return particle->waitRange[2];
}

void SetSpinSpeed(Particle* particle, float speed)
{
    particle->angularVelocity[2] = speed;
    particle->angularVelocity[1] = 0.0f;
    particle->angularVelocity[0] = 0.0f;
    if (speed == 0.0f)
        particle->flags &= ~kParticleSpin;
    else
        particle->flags |= kParticleSpin;
}

// A colour value picked between two bytes, wrapped to a byte as fctidz leaves it; spans of the first four are
// unsigned, so a falling one wraps first.
float PickColorByte(float span, float low, float t)
{
    return static_cast<float>(static_cast<uint8_t>(static_cast<int64_t>(std::fma(span, t, low))));
}

// Low to high, or with low above high a pick from high to low whose sign is a coin toss.
float RandomSignedBetween(float low, float high)
{
    if (!(low > high))
        return RandomBetween(low, high);
    const float pick = RandomUnit();
    const float value = (low - high) * RandomUnit() + high;
    return pick > 0.5f ? value : -value;
}

void KillParticle(Particle* particle)
{
    Particle_RemoveRigidBody(particle->emitter->manager->world, particle);
    particle->nextFree = kParticleDying;
    ++particle->emitter->deadCount;
}

Vec4 LoadFloat3(const float* values)
{
    return Vec4{values[0], values[1], values[2], 0.0f};
}
} // namespace

// 0x82329A50. Runs the particle's script from *script until a record that waits (7006, left in place) or ends it;
// true while the particle goes on. A first 7006 on condition 5 waits out scriptWait before anything runs.
bool Particle_RunScript(Particle* particle, const void** script)
{
    const auto* first = static_cast<const ParticleScriptWords*>(*script);
    if (first->header.type == 7006 && first->values[0] == 5)
    {
        if (particle->scriptWait > 0.0f)
            return true;
        *script = reinterpret_cast<const uint8_t*>(*script) + 0xC;
    }
    ParticleEmitter* const emitter = particle->emitter;
    ParticleColorFade& fade = particle->colorFade;
    for (;;)
    {
        const auto* record = static_cast<const uint8_t*>(*script);
        const int32_t type = reinterpret_cast<const ParticleScriptRecord*>(record)->type;
        const auto* floats = reinterpret_cast<const ParticleScriptFloats*>(record);
        const auto* words = reinterpret_cast<const ParticleScriptWords*>(record);
        const auto* colors = reinterpret_cast<const ParticleScriptColorRecord*>(record);
        const auto* fadeRecord = reinterpret_cast<const ParticleScriptFadeRecord*>(record);
        const auto* ranges = reinterpret_cast<const ParticleScriptRangesRecord*>(record);
        const auto advance = [script, record](size_t size) { *script = record + size; };
        switch (type)
        {
        case 2:
            return true;
        case 7001:
            advance(0x10);
            fade.movingParts = 0;
            for (int32_t i = 0; i < 5; ++i)
                fade.currentValues[i] = static_cast<float>(colors->channels[i]);
            break;
        case 7002:
        {
            const float t = RandomUnit();
            advance(0x14);
            for (int32_t i = 0; i < 4; ++i)
            {
                const uint8_t low = colors->channels[i];
                const float span = static_cast<float>(static_cast<uint32_t>(colors->channels[i + 4] - low));
                fade.currentValues[i] = PickColorByte(span, static_cast<float>(low), t);
            }
            fade.movingParts = 0;
            const float span = static_cast<float>(colors->channels[9] - colors->channels[8]);
            fade.currentValues[4] = PickColorByte(span, static_cast<float>(colors->channels[8]), t);
            break;
        }
        case 7003:
            advance(0xC);
            particle->verticalAcceleration = emitter->scale * floats->values[0];
            break;
        case 7004:
            advance(0x10);
            particle->verticalAcceleration = RandomBetween(floats->values[0], floats->values[1]) * emitter->scale;
            break;
        case 7006:
            advance(0xC);
            if (Particle_IsScriptConditionMet(particle, record))
            {
                *script = record;
                return true;
            }
            break;
        case 7007:
            advance(8);
            return false;
        case 7008:
            advance(8);
            KillParticle(particle);
            break;
        case 7009:
        {
            advance(0x14);
            const float time = PickFadeTime(particle, fadeRecord->timeMin, fadeRecord->timeMax);
            fade.targets[3] = static_cast<float>(fadeRecord->target[0]);
            if (!(time <= kMinFadeTime))
            {
                fade.speeds[3] = std::fabs(fade.targets[3] - fade.currentValues[3]) / time;
            }
            else
            {
                fade.currentValues[3] = fade.targets[3];
                fade.speeds[3] = 0.0f;
            }
            if (fade.speeds[3] == 0.0f)
                fade.movingParts &= ~2u;
            else
                fade.movingParts |= 2u;
            break;
        }
        case 7010:
        {
            advance(0x14);
            const float time = PickFadeTime(particle, fadeRecord->timeMin, fadeRecord->timeMax);
            ParticleColorFade_SetTargetRgb(&fade, fadeRecord->target[0], fadeRecord->target[1], fadeRecord->target[2],
                                           time);
            break;
        }
        case 7011:
            advance(0xC);
            particle->lifeLeft = floats->values[0];
            particle->runningFlags |= kParticleHasLife;
            break;
        case 7012:
            advance(0x10);
            particle->runningFlags |= kParticleHasLife;
            particle->lifeLeft = RandomBetween(floats->values[0], floats->values[1]);
            break;
        case 7013:
            advance(0xC);
            SetSpinSpeed(particle, floats->values[0] * kDegreesToRadians);
            break;
        case 7014:
            advance(0x10);
            SetSpinSpeed(particle, RandomBetween(floats->values[0] * kDegreesToRadians,
                                                 floats->values[1] * kDegreesToRadians));
            break;
        case 7015:
            advance(0xC);
            particle->radius = floats->values[0] * particle->radiusScale;
            break;
        case 7016:
            advance(0x10);
            particle->radius = RandomBetween(floats->values[0], floats->values[1]) * particle->radiusScale;
            break;
        case 7017:
        {
            advance(0x14);
            particle->targetRadius = floats->values[0] * particle->radiusScale;
            const float time = PickFadeTime(particle, floats->values[1], floats->values[2]);
            if (!(time <= kMinFadeTime))
            {
                particle->radiusSpeed = std::fabs(particle->targetRadius - particle->radius) / time;
            }
            else
            {
                particle->radius = particle->targetRadius;
                particle->radiusSpeed = 0.0f;
            }
            break;
        }
        case 7018:
            advance(0x10);
            if (words->values[0])
            {
                particle->flags |= kParticlePitchFromVelocity;
                emitter->flags |= kEmitterFlagStreaks;
            }
            if (words->values[1])
                particle->flags |= kParticleYawFromVelocity;
            break;
        case 7019:
            advance(0xC);
            particle->flags |= kParticleCollideWorld;
            particle->collisionRadiusScale = floats->values[0];
            break;
        case 7020:
        {
            advance(0x3C);
            const Vec4 low = LoadFloat3(ranges->valuesMin);
            const Vec4 high = LoadFloat3(ranges->valuesMax);
            const Vec4 start = LoadFloat3(ranges->start);
            const Vec4 speeds = LoadFloat3(ranges->speeds);
            Particle_StartOscillation(particle, &start, static_cast<int32_t>(ranges->startsAtRandom), &speeds, &low, &high);
            break;
        }
        case 7021:
            advance(0xC);
            if (words->values[0] == 0)
                KillParticle(particle);
            else if (words->values[0] == 1)
                return false;
            break;
        case 7022:
        {
            advance(0x10);
            const float low = floats->values[0];
            const float high = floats->values[1];
            particle->scriptWait = particle->waitRange[0] == low && particle->waitRange[1] == high ? particle->waitRange[2]
                                                                                       : RandomBetween(low, high);
            particle->waitRange[0] = -1.0f;
            particle->waitRange[1] = -1.0f;
            particle->waitRange[2] = -1.0f;
            break;
        }
        case 7023:
        {
            advance(0x20);
            float angles[3];
            for (int32_t i = 0; i < 3; ++i)
                angles[i] = RandomSignedBetween(ranges->valuesMin[i], ranges->valuesMax[i]);
            for (float& angle : angles)
                angle *= kDegreesToRadians;
            Particle_SetSpin(particle, angles);
            break;
        }
        case 7024:
            advance(0x10);
            particle->bounceScale = floats->values[0];
            particle->radius = floats->values[1];
            break;
        case 7025:
            advance(8);
            particle->flags |= kParticleRandomSpinOnBounce;
            break;
        case 7026:
            advance(0xC);
            particle->drag = floats->values[0];
            if (particle->drag == 0.0f)
                particle->flags &= ~kParticleDrag;
            else
                particle->flags |= kParticleDrag;
            break;
        case 7027:
            advance(0x3C);
            Particle_StartAngleRanges(particle, ranges->start, static_cast<int32_t>(ranges->startsAtRandom), ranges->speeds,
                                         ranges->valuesMin, ranges->valuesMax);
            break;
        // The hit records only mark how the particle collides here.
        case 7028:
        case 7029:
        case 7030:
        case 7031:
        case 7032:
        case 7034:
        case 7035:
        case 7036:
        case 7037:
        {
            static constexpr uint8_t kSizes[10] = {0x4C, 0x24, 0x24, 0x1C, 0x28, 0x1C, 0x14, 0x18, 0x24, 0x20};
            advance(kSizes[type - 7028]);
            particle->flags |= type == 7030 || type == 7031 ? kParticleCollideWorld | kParticleCollideNearPlane
                                                            : kParticleCollideWorld;
            if (words->values[0])
                particle->flags |= kParticleFlag20;
            break;
        }
        case 7033:
            advance(0x1C);
            if (words->values[0])
                particle->flags |= kParticleFlag20;
            break;
        default:
            return type < 7000 || type > 8028;
        }
    }
}

namespace
{
// Every script record's type and size, from the table at 0x82107908 (which also names each one).
struct ScriptRecordSize
{
    int32_t type;
    uint32_t size;
};
constexpr ScriptRecordSize kScriptRecordSizes[] = {
    {2, 0x8},     {3, 0xC},     {4, 0x10},    {5, 0xC},     {2001, 0x8},  {2002, 0x8},  {2003, 0x8},
    {4001, 0xC},  {4002, 0xC},  {4003, 0xC},  {4004, 0xC},  {4005, 0xC},  {4006, 0xC},  {4007, 0xC},
    {4008, 0x14}, {7001, 0x10}, {7002, 0x14}, {7003, 0xC},  {7004, 0x10}, {7005, 0x8},  {7006, 0xC},
    {7007, 0x8},  {7008, 0x8},  {7009, 0x14}, {7010, 0x14}, {7011, 0xC},  {7012, 0x10}, {7013, 0xC},
    {7014, 0x10}, {7015, 0xC},  {7016, 0x10}, {7017, 0x14}, {7018, 0x10}, {7019, 0xC},  {7020, 0x3C},
    {7021, 0xC},  {7022, 0x10}, {7023, 0x20}, {7024, 0x10}, {7025, 0x8},  {7026, 0xC},  {7027, 0x3C},
    {7028, 0x4C}, {7029, 0x24}, {7030, 0x24}, {7031, 0x1C}, {7032, 0x28}, {7033, 0x1C}, {7034, 0x14},
    {7035, 0x18}, {7036, 0x24}, {7037, 0x20}, {8001, 0x8},  {8002, 0xC},  {8003, 0x18}, {8004, 0x1C},
    {8005, 0x18}, {8006, 0x18}, {8007, 0x20}, {8008, 0x28}, {8009, 0x20}, {8010, 0x14}, {8011, 0x14},
    {8012, 0x14}, {8013, 0x14}, {8014, 0x14}, {8015, 0x58}, {8016, 0xC},  {8017, 0x1C}, {8018, 0x10},
    {8019, 0x10}, {8020, 0xC},  {8021, 0x10}, {8022, 0xC},  {8023, 0x18}, {8024, 0x7C}, {8025, 0x14},
    {8026, 0xC},  {8027, 0x10},
};

// The size the Xbox steps over a record by; for a type the table lacks it reads the word before the table, 1.0f's
// bits, and runs off.
uint32_t ScriptRecordSizeOf(int32_t type)
{
    for (const ScriptRecordSize& entry : kScriptRecordSizes)
    {
        if (entry.type == type)
            return entry.size;
    }
    return 0x3F800000;
}

// opCode_Emitter_Create: makes the emitter.
struct EmitterCreateRecord // 8017
{
    ParticleScriptRecord unk00;
    uint8_t tableIndex;  // 0x08, its table, 0 to 2; three on unless 8015 has facesCamera at 1
    uint8_t unk09;
    uint16_t particleCount;   // 0x0A, its particle count
    AssetId particleScriptId; // 0x0C, its particles' script
    uint32_t soundCue;        // 0x10, a cue played from it
    int32_t facesCamera;      // 0x14, set to face the camera
    float heightScale;        // 0x18, its aspectRatio
};

// opCode_Emitter_SetDraw25D: a texture (or a model) and how its particles animate through it.
struct EmitterDrawRecord // 8015
{
    ParticleScriptRecord unk00;
    AssetId drawAssetId;         // 0x08, a texture, or a model to make
    AssetId secondTextureId;     // 0x0C, a second texture
    int32_t usesDrawObject;      // 0x10, set for a draw object
    uint32_t depthMode;          // 0x14, the emitter's
    int32_t frameMode;           // 0x18, how frameRange runs: 1 wrap, 2 bounce from a random direction, 3 still
    float frameSpeed;            // 0x1C, the frameRange speed
    float frameSpeedVariation;   // 0x20, how far it varies, in percent
    int32_t startsAtRandomFrame; // 0x24, a random start
    int32_t facesCamera;         // 0x28
    int32_t litByVelocity;       // 0x2C, flag 0x100
    int32_t additive;            // 0x30, flag 0x200
    int32_t sortsParticles;      // 0x34, flag 0x400
    uint32_t highlightColour; // 0x38, the emitter's highlightColour
    float highlightPower;                 // 0x3C, its highlightPower
    float displacementReach;                 // 0x40, the draw object path's displacementReach
    uint32_t secondColour;       // 0x44, and its secondColor
    int32_t usesSpatialTexture;  // 0x48, flag 0x800 with a second texture
    float spatialSize;           // 0x4C, the emitter's
    float unk50;                 // 0x50, its unk180
    int32_t isUnlit;             // 0x54, flag 0x20000
};

// opCode_Emitter_SetPrimitive Circle to Tube: a spawn shape's size and angle ranges in degrees.
struct EmitterShapeRecord // 8003 to 8009
{
    ParticleScriptRecord unk00;
    int32_t spawnsOnEdge; // 0x08, spawn on the edge
    float values[7];      // 0x0C
};

// opCode_Emitter_SetVelocityFromCentre.
struct EmitterVelocityRecord // 8023
{
    ParticleScriptRecord unk00;
    uint32_t centreMode; // 0x08, 0 away from position, 1 away from currentPosition
    float speedMin;      // 0x0C, the lowest speed
    float speedMax;      // 0x10, and highest
    float velocityScale; // 0x14, the velocity scale
};

// opCode_Emitter_SetVelocitySpray: a spray of angle ranges, with the shape and turn it comes from.
struct EmitterSprayRecord // 8024
{
    ParticleScriptRecord unk00;
    uint32_t sprayMode;      // 0x08, 0 to 2 for velocity modes 3 to 5
    float speedMin;          // 0x0C, the lowest speed
    float speedMax;          // 0x10, and highest
    float velocityScale;     // 0x14, the velocity scale
    float angles[3][2];      // 0x18, each axis's lowest and highest in degrees
    float turnSpeed[3];      // 0x30, the turn's speed
    float turn[3];           // 0x3C, the turn
    int32_t addsTurn;        // 0x48, set to add the turn to the emitter's angles
    uint32_t spawnShape;     // 0x4C, the spawn shape
    float shapeSize[3];      // 0x50, its size
    float shapeAnglesMin[3]; // 0x5C, its lowest angles
    float shapeAnglesMax[3]; // 0x68, and highest
    int32_t spawnsOnEdge;    // 0x74, spawn on its edge
    int32_t awayFromCentre;  // 0x78, set for velocity mode 2 instead
};

constexpr float kHalf = 0.5f;                // flt_82000B88
constexpr float kFullTurnDegrees = 360.0f;   // flt_82109B2C
constexpr float kPercent = 0.01f;            // flt_821051C0
constexpr int32_t kEmitterDrawObject = 4;
constexpr int32_t kEmitterArrows = 6;
constexpr int32_t kDrawObjectBucket = 0x22;
constexpr uint32_t kEmitterFlagLitByVelocity = 0x100;
constexpr uint32_t kEmitterFlagAdditive = 0x200;
constexpr uint32_t kEmitterFlagSortParticles = 0x400;
constexpr uint32_t kEmitterFlagSpatialTexture = 0x800;
constexpr uint32_t kEmitterFlagDrawObjectFacesEye = 0x1000;
constexpr uint32_t kEmitterFlagUnlit = 0x20000;

void SetFlag(uint32_t* flags, uint32_t flag, bool on)
{
    *flags = on ? *flags | flag : *flags & ~flag;
}

// The upper end of a range in degrees, a turn on when it's under the lower end; the Xbox's two compares differ only
// for a NaN, which turnOnNaN covers.
float UpperAngle(float low, float high, bool turnOnNaN)
{
    const bool under = turnOnNaN ? !(low <= high) : low > high;
    return under ? high + kFullTurnDegrees : high;
}

void SetEdgeFlag(ParticleEmitter* emitter, int32_t edge)
{
    if (edge)
        emitter->flags |= kEmitterFlagShapeEdge;
}

void SetSpinFlag(ParticleEmitter* emitter)
{
    SetFlag(&emitter->flags, kEmitterFlagSpin, !EulerAngles_IsZero(emitter->rotationSpeeds));
}

void ScaleAngles(float* out, const float* degrees)
{
    for (int32_t i = 0; i < 3; ++i)
        out[i] = degrees[i] * kDegreesToRadians;
}
} // namespace

// 0x82326538. The first record of the type from record on, or null once the end record (2) comes first.
const void* ParticleDef_FindChunk(const void* record, int32_t type)
{
    const auto* at = static_cast<const uint8_t*>(record);
    int32_t current = reinterpret_cast<const ParticleScriptRecord*>(at)->type;
    if (current == type)
        return at;
    while (current != 2)
    {
        at += ScriptRecordSizeOf(current);
        current = reinterpret_cast<const ParticleScriptRecord*>(at)->type;
        if (current == type)
            return at;
    }
    return nullptr;
}

// 0x823589D8. Whether a multiplayer game holds too many objects for another emitter: maps 10 and 11 of its
// objectsByClass together over 50 with more than one local player, else over 100.
bool Multiplayer_HasTooManyObjects()
{
    uint32_t count = 0;
    if (g_slaveParty->state == 5)
    {
        const auto& maps = g_slaveParty->netObjects->objectsByClass;
        count = static_cast<uint32_t>(maps.at(10).size() + maps.at(11).size());
    }
    const bool split = g_session.hasFirstPlayer && static_cast<uint32_t>(g_session.playerCount) > 1;
    return count > (split ? 50u : 100u);
}

// 0x822D7CA8. The parameters' position, or a zero one.
const float* OptionalVector3_GetOrZero(const ParticleSpawnParams* params)
{
    static const float kZero[3] = {}; // flt_82E2B9A8, a function-local static
    return params && (params->flags & 1) ? params->position : kZero;
}

// 0x82324A38. Gives the emitter its particles' script: the one given, else the asset id loads (which it then owns).
// The script's 7036 record names a child emitter script, whose 8017 and 8015 records name the rest of definitionAssets.
void ParticleEmitter_SetScript(ParticleEmitter* emitter, void* script, const AssetId* id)
{
    // Released without clearing, so a script with no 7036 record leaves definitionAssets pointing at freed assets.
    if (emitter->script)
    {
        Asset_Release(emitter->script);
        for (void* const asset : emitter->definitionAssets)
        {
            if (asset)
                Asset_Release(asset);
        }
    }
    if (script)
    {
        emitter->script = script;
        emitter->ownsScript = 0;
    }
    else if (id && *id)
    {
        emitter->script = Asset_Get(id, 0);
        emitter->ownsScript = 1;
    }
    if (!emitter->script)
        return;

    const auto* spawn = static_cast<const ParticleHitSpawnRecord*>(ParticleDef_FindChunk(emitter->script, 7036));
    if (!spawn || !spawn->emitterScriptId)
        return;
    emitter->definitionAssets[0] = Asset_Get(&spawn->emitterScriptId, 0);
    if (!emitter->definitionAssets[0])
        return;
    // Without an 8017 record the Xbox hands Asset_Get a null id.
    const auto* create = static_cast<const EmitterCreateRecord*>(ParticleDef_FindChunk(emitter->definitionAssets[0], 8017));
    emitter->definitionAssets[1] = Asset_Get(create ? &create->particleScriptId : nullptr, 0);
    if (const auto* draw = static_cast<const EmitterDrawRecord*>(ParticleDef_FindChunk(emitter->definitionAssets[0], 8015)))
    {
        if (draw->drawAssetId)
            emitter->definitionAssets[2] = Asset_Get(&draw->drawAssetId, 0);
        if (draw->secondTextureId)
            emitter->definitionAssets[3] = Asset_Get(&draw->secondTextureId, 0);
    }
}

// 0x82324C08. A new emitter with count particles, all free and chained, at the position and angles.
ParticleEmitter* ParticleEmitter_Create(ParticleManager* emitters, void* script, const AssetId* id,
                                        uint16_t count, const Vec4* position, const float* angles)
{
    // Room for one particle more than it has, as on the Xbox.
    const size_t size = sizeof(ParticleEmitter) + sizeof(Particle) * (static_cast<size_t>(count) + 1);
    auto* const emitter = static_cast<ParticleEmitter*>(Mem_Alloc(static_cast<uint32_t>(size)));
    std::memset(emitter, 0, size);
    emitter->manager = emitters;
    emitter->capacity = static_cast<int16_t>(count);
    emitter->spawnShape = 0;
    emitter->spawnInterval = kSpawnNone;
    emitter->childIndex = -1;
    emitter->timeLeft = kSpawnStopped;
    emitter->scale = 1.0f;
    emitter->particleRadiusScale = 1.0f;
    emitter->aspectRatio = 1.0f;
    Particle* const particles = emitter->Particles();
    for (int16_t i = 0; i < emitter->capacity - 1; ++i)
        particles[i].nextFree = static_cast<uint16_t>(i + 1);
    // With no particles this lands just before the first one.
    particles[emitter->capacity - 1].nextFree = 0xFFFF;
    emitter->position = *position;
    emitter->angles[0] = angles[0];
    emitter->angles[1] = angles[1];
    emitter->angles[2] = angles[2];
    emitter->rotationChanged = 1;
    emitter->velocityMode = 0;
    emitter->state = kEmitterArrows;
    ParticleEmitter_SetScript(emitter, script, id);
    emitter->sound.emitter = nullptr;
    emitter->sound.source = -1;
    emitter->sound.workspace = 0xFFFFFFFF;
    return emitter;
}

// 0x82325820. Makes the 8017 record's emitter in the first free slot of its table, keeping its index in
// lastEmitterIndex (-1 when the table is full or multiplayer has too many objects).
ParticleEmitter* ParticleEmitter_CreateInFreeSlot(ParticleManager* emitters, const void* record, void* script,
                                                  const Vec4* position, const float* angles)
{
    const auto* create = static_cast<const EmitterCreateRecord*>(record);
    const auto* draw = static_cast<const EmitterDrawRecord*>(ParticleDef_FindChunk(record, 8015));
    const bool not25D = draw ? draw->depthMode != 1 : true;
    const uint16_t count = create->particleCount;
    int32_t table = create->tableIndex;
    int32_t index = -1;
    if (!Multiplayer_HasTooManyObjects())
    {
        if (not25D)
            table += 3;
        ParticleEmitterTable* const entries = emitters->tables[table];
        int32_t slot = -1;
        for (int32_t i = 0; i < entries->count; ++i)
        {
            if (!entries->entries[i])
            {
                slot = i;
                break;
            }
        }
        if (slot != -1)
        {
            entries->entries[slot] = ParticleEmitter_Create(emitters, script, &create->particleScriptId, count, position, angles);
            index = static_cast<uint16_t>((table << 8) | (slot & 0xFF));
        }
    }
    emitters->lastEmitterIndex = index;
    return index == -1 ? nullptr : EmitterAt(emitters, index);
}

// 0x82325558. Gives the emitter its textures and how its particles' frameRange runs through their frames; returns
// the top frame. The speed varies by the fraction either way.
uint32_t ParticleEmitter_SetTextures(ParticleEmitter* emitter, TextureAsset* texture, void* texture2, float speed,
                                    float variance, uint32_t depthMode, int32_t mode, int32_t randomStart,
                                    int32_t facesCamera, int32_t litByVelocity, int32_t additive, int32_t sortsParticles,
                                    uint32_t highlightColour, float highlightPower, int32_t usesSpatialTexture, float spatialSize, float unk180,
                                    int32_t isUnlit)
{
    ParticleEmitter_ReleaseAssets(emitter);
    emitter->texture = texture;
    emitter->secondTexture = texture2;
    const uint8_t frames = static_cast<uint8_t>(TextureAsset_GetFrameCount(texture));
    emitter->lastFrame = frames ? static_cast<uint8_t>(TextureAsset_GetFrameCount(texture)) - 1u : 0u;
    emitter->highlightPower = highlightPower;
    emitter->spatialSize = spatialSize;
    emitter->unk180 = unk180;
    emitter->depthMode = depthMode;
    emitter->frameFlags = 0;
    emitter->highlightColour = highlightColour;
    emitter->lowFrameSpeed = (1.0f - variance) * speed;
    emitter->highFrameSpeed = (variance + 1.0f) * speed;
    if (texture2 && !usesSpatialTexture)
        emitter->state = facesCamera ? 1 : 3;
    else
        emitter->state = facesCamera ? 0 : 2;
    if (mode == 1)
        emitter->frameFlags = 4;
    else if (mode == 2)
        emitter->frameFlags = 8;
    else if (mode == 3)
        emitter->frameFlags = 0x10;
    if (randomStart)
        emitter->frameFlags |= 1;
    SetFlag(&emitter->flags, kEmitterFlagLitByVelocity, litByVelocity != 0);
    SetFlag(&emitter->flags, kEmitterFlagAdditive, additive != 0);
    SetFlag(&emitter->flags, kEmitterFlagUnlit, isUnlit != 0);
    SetFlag(&emitter->flags, kEmitterFlagSortParticles, sortsParticles != 0);
    SetFlag(&emitter->flags, kEmitterFlagSpatialTexture, usesSpatialTexture && texture2);
    return emitter->lastFrame;
}

// 0x82325758. Gives the emitter its textures and a draw object of its own.
void ParticleEmitter_CreateDrawObject(ParticleEmitter* emitter, GameWorld* world, void* texture, void* texture2,
                                float displacementReach, uint32_t secondColour, int32_t facesCamera)
{
    ParticleEmitter_ReleaseAssets(emitter);
    emitter->displacementReach = displacementReach;
    emitter->texture = texture;
    emitter->state = kEmitterDrawObject;
    emitter->secondTexture = texture2;
    emitter->secondColor = secondColour;
    SetFlag(&emitter->flags, kEmitterFlagDrawObjectFacesEye, facesCamera != 0);
    emitter->drawObject = new ParticleEmitterObject(world, emitter);
}

ParticleEmitterObject::ParticleEmitterObject(GameWorld* world, ParticleEmitter* emitter)
    : LinkedWorldObject(world, kDrawObjectBucket), emitter(emitter), isReleased(0), emitterInUse(0)
{
    flags |= 7;
}

// 0x8230E3A8
ParticleEmitterObject::~ParticleEmitterObject()
{
    if (emitter && !emitterInUse)
        ParticleEmitter_Destroy(emitter, true);
}

// 0x8230E408. GetEngineStatus, shared with other classes.
int32_t ParticleEmitterObject::Update(float, int32_t)
{
    return isReleased;
}

// 0x8230E410. The Xbox passes its own third register through as the viewport; the port's BeginDraw has none.
void ParticleEmitterObject::BeginDraw(const RenderFrameMessage* message)
{
    CalloutSpriteEffect_ResolveAndSetRenderState(message->drawContext->device, 0, nullptr);
}

// 0x8230E420. Draws the emitter when its particles' box is in view. The Xbox also passes a zeroed byte the test never reads.
void ParticleEmitterObject::Draw(const RenderFrameMessage* message, int32_t)
{
    if (Frustum_TestBox(&g_cameraFrustum, &emitter->boundsLow, &emitter->boundsHigh) != 0)
    {
        emitter->awaitsDraw = 0;
        ParticleEmitter_DrawPerturb(emitter, message->drawContext->device, message->viewport);
    }
}

// 0x82325940. Reads emitter records from *script: 8017 makes the emitter (unless one is given), the rest set it up.
// It stops at the first other record, true unless that is 8000 or 8028. Records before 8017 need a given emitter.
bool ParticleManager_RunEmitterScript(ParticleManager* emitters, ParticleEmitter* emitter, const void** script,
                         void* scriptAsset, void* texture, void* texture2, const ParticleSpawnParams* params)
{
    for (;;)
    {
        const auto* record = static_cast<const uint8_t*>(*script);
        const int32_t type = reinterpret_cast<const ParticleScriptRecord*>(record)->type;
        const auto* floats = reinterpret_cast<const ParticleScriptFloats*>(record);
        const auto* words = reinterpret_cast<const ParticleScriptWords*>(record);
        const auto* shape = reinterpret_cast<const EmitterShapeRecord*>(record);
        const auto advance = [script, record](size_t size) { *script = record + size; };
        switch (type)
        {
        case 8001: // SetPrimitivePoint
            advance(0x8);
            emitter->shapeSize.x = 0.0f;
            emitter->shapeSize.y = 0.0f;
            emitter->spawnShape = 0;
            emitter->shapeSize.z = 0.0f;
            break;
        case 8002: // SetPrimitiveLine
            emitter->spawnShape = 1;
            advance(0xC);
            emitter->shapeSize.x = floats->values[0];
            emitter->shapeSize.y = 0.0f;
            emitter->shapeSize.z = 0.0f;
            break;
        case 8003: // SetPrimitiveCircle
            emitter->spawnShape = 2;
            advance(0x18);
            emitter->shapeSize.x = shape->values[0] * kHalf;
            emitter->shapeSize.y = 0.0f;
            emitter->shapeSize.z = shape->values[0] * kHalf;
            SetEdgeFlag(emitter, shape->spawnsOnEdge);
            emitter->shapeLowAngles[1] = shape->values[1] * kDegreesToRadians;
            emitter->shapeHighAngles[1] = UpperAngle(shape->values[1], shape->values[2], true) * kDegreesToRadians;
            break;
        case 8004: // SetPrimitiveEllipse
            emitter->spawnShape = 2;
            advance(0x1C);
            emitter->shapeSize.x = shape->values[0] * kHalf;
            emitter->shapeSize.y = 0.0f;
            emitter->shapeSize.z = shape->values[1] * kHalf;
            SetEdgeFlag(emitter, shape->spawnsOnEdge);
            emitter->shapeLowAngles[1] = shape->values[2] * kDegreesToRadians;
            emitter->shapeHighAngles[1] = UpperAngle(shape->values[2], shape->values[3], false) * kDegreesToRadians;
            break;
        case 8005: // SetPrimitiveFrame
            emitter->spawnShape = 3;
            emitter->shapeSize.x = shape->values[1];
            emitter->shapeSize.y = 0.0f;
            emitter->shapeSize.z = shape->values[2];
            advance(0x18);
            SetEdgeFlag(emitter, shape->spawnsOnEdge);
            break;
        case 8006: // SetPrimitiveCuboid
            emitter->spawnShape = 4;
            emitter->shapeSize = LoadFloat3(shape->values);
            advance(0x18);
            SetEdgeFlag(emitter, shape->spawnsOnEdge);
            break;
        case 8007: // SetPrimitiveSphere
            emitter->spawnShape = 5;
            advance(0x20);
            emitter->shapeSize.x = shape->values[0] * kHalf;
            emitter->shapeSize.y = shape->values[0] * kHalf;
            emitter->shapeSize.z = shape->values[0] * kHalf;
            SetEdgeFlag(emitter, shape->spawnsOnEdge);
            emitter->shapeLowAngles[1] = shape->values[1] * kDegreesToRadians;
            emitter->shapeHighAngles[1] = UpperAngle(shape->values[1], shape->values[2], true) * kDegreesToRadians;
            emitter->shapeLowAngles[0] = shape->values[3] * kDegreesToRadians;
            emitter->shapeHighAngles[0] = UpperAngle(shape->values[3], shape->values[4], true) * kDegreesToRadians;
            break;
        case 8008: // SetPrimitiveEllipsoid
            emitter->spawnShape = 5;
            advance(0x28);
            emitter->shapeSize = LoadFloat3(shape->values);
            SetEdgeFlag(emitter, shape->spawnsOnEdge);
            emitter->shapeLowAngles[1] = shape->values[3] * kDegreesToRadians;
            emitter->shapeHighAngles[1] = UpperAngle(shape->values[3], shape->values[4], true) * kDegreesToRadians;
            emitter->shapeLowAngles[0] = shape->values[5] * kDegreesToRadians;
            emitter->shapeHighAngles[0] = UpperAngle(shape->values[5], shape->values[6], false) * kDegreesToRadians;
            break;
        case 8009: // SetPrimitiveTube
            emitter->spawnShape = 6;
            advance(0x20);
            emitter->shapeSize = LoadFloat3(shape->values);
            SetEdgeFlag(emitter, shape->spawnsOnEdge);
            emitter->shapeLowAngles[0] = shape->values[3] * kDegreesToRadians;
            emitter->shapeHighAngles[0] = UpperAngle(shape->values[3], shape->values[4], true) * kDegreesToRadians;
            break;
        case 8010: // SetPrimitivePYR
            advance(0x14);
            ScaleAngles(emitter->rotationAngles, floats->values);
            emitter->rotationChanged = 1;
            break;
        case 8011: // SetPrimitiveSpin
            advance(0x14);
            ScaleAngles(emitter->rotationSpeeds, floats->values);
            SetSpinFlag(emitter);
            break;
        case 8012: // SetPrimitiveOffset
            advance(0x14);
            emitter->offset = LoadFloat3(floats->values);
            break;
        case 8013: // SetBasePYR
            advance(0x14);
            ScaleAngles(emitter->offsetAngles, floats->values);
            break;
        case 8014: // SetBaseSpin
            advance(0x14);
            ScaleAngles(emitter->offsetSpinSpeeds, floats->values);
            break;
        case 8015: // SetDraw25D
        {
            const auto* draw = reinterpret_cast<const EmitterDrawRecord*>(record);
            advance(0x58);
            if (!draw->drawAssetId)
                break;
            if (AssetId_GetType(draw->drawAssetId) != AssetType_Texture)
            {
                emitter->pendingModelId = draw->drawAssetId;
                emitter->depthMode = draw->depthMode;
                break;
            }
            void* first = texture;
            if (first)
                emitter->borrowsTexture = 1;
            else
                first = Asset_Get(&draw->drawAssetId, 0);
            void* second = nullptr;
            if (draw->secondTextureId)
            {
                if (texture2)
                {
                    second = texture2;
                    emitter->borrowsSecondTexture = 1;
                }
                else
                {
                    second = Asset_Get(&draw->secondTextureId, 0);
                }
            }
            if (draw->usesDrawObject)
                ParticleEmitter_CreateDrawObject(emitter, emitter->manager->world, first, second, draw->displacementReach, draw->secondColour,
                                           draw->facesCamera);
            else
                ParticleEmitter_SetTextures(emitter, static_cast<TextureAsset*>(first), second, draw->frameSpeed,
                                           draw->frameSpeedVariation * kPercent, draw->depthMode, draw->frameMode, draw->startsAtRandomFrame,
                                           draw->facesCamera, draw->litByVelocity, draw->additive, draw->sortsParticles, draw->highlightColour,
                                           draw->highlightPower, draw->usesSpatialTexture, draw->spatialSize, draw->unk50, draw->isUnlit);
            break;
        }
        case 8016: // SetDrawPrimitive; the textures go whether or not they're its own
            advance(0xC);
            if (emitter->texture)
            {
                Asset_Release(emitter->texture);
                emitter->texture = nullptr;
            }
            if (emitter->secondTexture)
            {
                Asset_Release(emitter->secondTexture);
                emitter->secondTexture = nullptr;
            }
            emitter->state = static_cast<int32_t>(words->values[0]);
            break;
        case 8017: // Create
        {
            const auto* create = reinterpret_cast<const EmitterCreateRecord*>(record);
            advance(0x1C);
            if (emitter)
                break;
            const float* const at = OptionalVector3_GetOrZero(params);
            const Vec4 position{at[0], at[1], at[2], 0.0f};
            static const float kNoAngles[3] = {}; // kDefaultAngles
            const float* const angles = params && (params->flags & 4) ? params->angles : kNoAngles;
            emitter = ParticleEmitter_CreateInFreeSlot(emitters, record, scriptAsset, &position, angles);
            if (!emitter)
                return false;
            emitter->spawnInterval = kSpawnBurst;
            SetFlag(&emitter->flags, kEmitterFlagFaceCamera, create->facesCamera != 0);
            emitter->aspectRatio = create->heightScale;
            if (create->soundCue)
            {
                GameWorld* const world = emitter->manager->world;
                if (AudioEmitter_IsPlaying(&emitter->sound))
                    AudioEmitter_Release(&emitter->sound, true, 0);
                AudioEmitter_PlayCue(&world->audioWorkspace, &emitter->sound, &create->soundCue, nullptr, 0, &emitter->position,
                                     nullptr, 1.0f);
            }
            if (!params)
            {
                emitter->entity = nullptr;
                break;
            }
            if (params->flags & 0x40)
                emitter->scale = params->scale;
            if (!(params->flags & 8))
            {
                emitter->entity = nullptr;
                break;
            }
            const ParticleSpawnAttach* const attach = params->attach;
            if (!attach)
            {
                emitter->attachMode = 0;
                emitter->nodeKinds = 0xFFFFFFFF;
                break;
            }
            emitter->entity = attach->entity;
            if (attach->mode == 0)
            {
                emitter->attachMode = 0;
                emitter->nodeKinds = attach->attachPoint.kinds;
            }
            else if (attach->mode == 1)
            {
                emitter->attachMode = 1;
                emitter->nodeId = attach->attachPoint.id;
            }
            else if (attach->mode == 2)
            {
                const int32_t bone = attach->attachPoint.bone;
                emitter->bone = bone == -1 ? -1 : Entity_GetSkeletonBoneIndex(attach->entity, static_cast<int16_t>(bone));
                emitter->attachMode = 2;
            }
            break;
        }
        case 8018: // SetReleaseRate
            advance(0x10);
            if (words->values[1])
            {
                emitter->spawnInterval = kSpawnBurst;
            }
            else
            {
                const float interval = 1.0f / floats->values[0];
                emitter->spawnInterval = interval;
                emitter->nextSpawnTimer = RandomUnit() * interval;
            }
            break;
        case 8019: // SetLifeTime
            advance(0x10);
            emitter->timeLeft = words->values[1] ? kSpawnStopped : floats->values[0];
            break;
        case 8020: // SetParticle
            advance(0xC);
            ParticleEmitter_SetScript(emitter, nullptr, reinterpret_cast<const AssetId*>(&words->values[0]));
            break;
        case 8021: // SetHitSfx
            advance(0x10);
            emitter->hitSfx = words->values[0];
            emitter->secondHitSfx = words->values[1];
            break;
        case 8022: // SetHitFx
            advance(0xC);
            emitter->hitFx = words->values[0];
            break;
        case 8023: // SetVelocityFromCentre
        {
            const auto* velocity = reinterpret_cast<const EmitterVelocityRecord*>(record);
            advance(0x18);
            if (velocity->centreMode == 0)
                emitter->velocityMode = 1;
            else if (velocity->centreMode == 1)
                emitter->velocityMode = 2;
            emitter->highSpeed = velocity->speedMax;
            emitter->lowSpeed = velocity->speedMin;
            emitter->velocityScale = velocity->velocityScale;
            break;
        }
        case 8024: // SetVelocitySpray
        {
            const auto* spray = reinterpret_cast<const EmitterSprayRecord*>(record);
            advance(0x7C);
            uint32_t mode = 3;
            if (spray->sprayMode == 1)
                mode = 4;
            else if (spray->sprayMode == 2)
                mode = 5;
            emitter->lowSpeed = spray->speedMin;
            emitter->highSpeed = spray->speedMax;
            emitter->velocityScale = spray->velocityScale;
            if (spray->awayFromCentre)
                mode = 2;
            for (int32_t i = 0; i < 3; ++i)
            {
                emitter->velocityLowAngles[i] = spray->angles[i][0] * kDegreesToRadians;
                emitter->velocityHighAngles[i] = spray->angles[i][1] * kDegreesToRadians;
            }
            emitter->velocityMode = mode;
            emitter->spawnShape = spray->spawnShape;
            emitter->shapeSize.x = spray->shapeSize[0];
            emitter->shapeSize.y = spray->shapeSize[1];
            emitter->shapeSize.z = spray->shapeSize[2];
            for (int32_t i = 0; i < 3; ++i)
            {
                emitter->shapeLowAngles[i] = spray->shapeAnglesMin[i];
                emitter->shapeHighAngles[i] = spray->shapeAnglesMax[i];
            }
            SetFlag(&emitter->flags, kEmitterFlagShapeEdge, spray->spawnsOnEdge != 0);
            for (int32_t i = 0; i < 3; ++i)
                emitter->rotationAngles[i] = spray->addsTurn ? emitter->angles[i] + spray->turn[i] : spray->turn[i];
            for (int32_t i = 0; i < 3; ++i)
                emitter->rotationSpeeds[i] = spray->turnSpeed[i];
            emitter->rotationChanged = 1;
            SetSpinFlag(emitter);
            break;
        }
        case 8025: // SetJitter
        {
            advance(0x14);
            const Vec4 jitter = LoadFloat3(floats->values);
            if (jitter.x == 0.0f && jitter.y == 0.0f && jitter.z == 0.0f)
            {
                emitter->flags &= ~kEmitterFlagJitter;
            }
            else
            {
                emitter->flags |= kEmitterFlagJitter;
                emitter->spawnJitter[0] = jitter.x;
                emitter->spawnJitter[1] = jitter.y;
                emitter->spawnJitter[2] = jitter.z;
            }
            break;
        }
        case 8026: // SetDrawModel
            advance(0xC);
            if (words->values[0])
            {
                emitter->pendingModelId = words->values[0];
                emitter->depthMode = 1;
            }
            break;
        case 8027: // SetScaleVariation
            advance(0x10);
            emitter->particleRadiusScale = floats->values[0];
            emitter->radiusScaleVariation = floats->values[1];
            break;
        default:
            return type < 8000 || type > 8028;
        }
    }
}

// 0x8232BD18. Makes an emitter from the script asset; returns its index, or -1.
int32_t ParticleManager_SpawnFromAsset(ParticleManager* emitters, const AssetId* asset,
                                       ParticleSpawnParams* params)
{
    void* const data = Asset_Get(asset, 0);
    if (!data)
        return -1;
    const void* script = data;
    ParticleManager_RunEmitterScript(emitters, nullptr, &script, nullptr, nullptr, nullptr, params);
    Asset_Release(data);
    return emitters->lastEmitterIndex;
}

float g_lastHitSoundTime; // 0x82E198A0, when a particle hit sound last played; its frame on the Xbox

// 0x823265B0. Plays the emitter's hit sound (secondHitSfx when useSecondCue, else hitSfx) at most every 6 of the
// Xbox's frames, then spawns its hit effect at the particle.
void ParticleEmitter_PlayHitEffects(GameWorld* world, ParticleEmitter* emitter, Particle* particle, bool useSecondCue)
{
    const uint32_t* const cue = useSecondCue ? &emitter->secondHitSfx : &emitter->hitSfx;
    constexpr float kLeastWait = 5.5f / kXboxFrameRate;
    const float now = Time_SinceStartup();
    if (*cue && now - g_lastHitSoundTime > kLeastWait)
    {
        Audio_PlayCueHash(cue, world->audioWorkspace, 1.0f);
        LevelScript_RecordCue(nullptr, cue, nullptr, &particle->position, world->audioWorkspace, false, nullptr, 1.0f);
        g_lastHitSoundTime = now;
    }
    if (emitter->hitFx)
        World_SpawnParticleEffect(emitter->manager->world, &emitter->hitFx, &particle->position);
}

// 0x823A9218. Spawns the effect at the position, flagging the new emitter to end once it's done.
void World_SpawnParticleEffect(GameWorld* world, const AssetId* effect, const Vec4* position)
{
    static ParticleSpawnParams params; // 0x82E2B760
    ParticleManager* const emitters = &world->particles;
    params.flags = 0;
    params.position[0] = position->x;
    params.position[1] = position->y;
    params.position[2] = position->z;
    params.angles[0] = 0.0f;
    params.angles[1] = 0.0f;
    params.angles[2] = 0.0f;
    params.flags |= 1 | 4;
    ParticleManager_SpawnFromAsset(emitters, effect, &params);
    const int32_t index = emitters->lastEmitterIndex;
    emitters->lastEmitterIndex = -1;
    if (index != -1)
        EmitterAt(emitters, index)->flags |= kEmitterFlagEndWhenDone;
}

namespace
{
constexpr int32_t kGroupNoEmitterYet = -2;

// Whether the emitter is done, as ParticleEmitter_Update judges it, and parents no other.
bool EmitterSpent(const ParticleEmitter* emitter)
{
    if (emitter->holderCount)
        return false;
    return emitter->deadCount == emitter->capacity || (emitter->spawnInterval == kSpawnStopped && emitter->usedCount == emitter->deadCount);
}

// The pitch and yaw that turn an emitter along the effect's placedAxis, and no roll.
void AxisAngles(const Effect* effect, float* angles)
{
    const Vec4& axis = effect->placedAxis;
    angles[0] = Math_Acos(axis.y) - kHalfPi;
    const float yaw = Math_Acos(axis.z / std::sqrt(axis.x * axis.x + axis.z * axis.z));
    angles[1] = axis.x <= 0.0f ? -yaw : yaw;
    angles[2] = 0.0f;
}

// Makes the group's emitter at the effect's origin along its axis, flagged to end once done; false when it fails.
bool SpawnGroupEmitter(EffectGroupInstance* instance)
{
    static ParticleSpawnParams params; // 0x82E2B760
    const Effect* const effect = instance->ownerEffect;
    params.flags = 0;
    params.position[0] = effect->placedPosition.x;
    params.position[1] = effect->placedPosition.y;
    params.position[2] = effect->placedPosition.z;
    params.flags = 1;
    params.direction[0] = effect->placedAxis.x;
    params.direction[1] = effect->placedAxis.y;
    params.direction[2] = effect->placedAxis.z;
    params.flags = 1 | 0x20;
    AxisAngles(effect, params.angles);
    params.flags |= 4;
    instance->emitterIndex = ParticleManager_SpawnFromAsset(instance->particleManager, &instance->scriptId, &params);
    if (instance->emitterIndex <= -1)
        return false;
    ParticleEmitter* const emitter = EmitterAt(instance->particleManager, instance->emitterIndex);
    emitter->flags |= kEmitterFlagEndWhenDone;
    instance->emitter = emitter;
    return true;
}
} // namespace

EffectGroupInstance::EffectGroupInstance(Effect* effect, ParticleManager* emitters, AssetId id, float time)
    : creationTime(time), scriptId(id), emitterIndex(kGroupNoEmitterYet), particleManager(emitters), emitter(nullptr)
{
    ownerEffect = effect;
}

// 0x8232BFA0. Destroys the emitter unless it's spent.
EffectGroupInstance::~EffectGroupInstance()
{
    if (emitterIndex <= -1)
        return;
    if (!EmitterSpent(EmitterAt(particleManager, emitterIndex)))
        ParticleEmitterTable_DestroyAt(particleManager->tables[(emitterIndex >> 8) & 0xFF], emitterIndex & 0xFF);
    emitterIndex = -1;
    emitter = nullptr;
}

// 0x8232BF48, EffectGroupInstance's deleting destructor: the body above, then Mem_Free.

// 0x8232C368. Parameter 5 makes the emitter when there's none, turning the effect on, and records it.
int32_t EffectGroupInstance::SetParameter(int32_t param, uintptr_t value)
{
    if (param != 5)
        return EffectInstance::SetParameter(param, value);
    if (emitterIndex < 0)
    {
        if (SpawnGroupEmitter(this))
            ownerEffect->isActive = 1;
        EffectInstance_RecordParameter(this, 5, 0, 0);
    }
    return 1;
}

// 0x8232C078. While the effect is on it makes the emitter the first time, then moves it with the effect; once it's
// spent the effect goes off.
void EffectGroupInstance::Update()
{
    Effect* const effect = ownerEffect;
    if (!effect->isActive)
        return;
    if (emitterIndex == kGroupNoEmitterYet)
    {
        SpawnGroupEmitter(this);
        return;
    }
    if (emitterIndex <= -1)
        return;
    if (EmitterSpent(EmitterAt(particleManager, emitterIndex)))
    {
        emitter = nullptr;
    }
    else if (emitter)
    {
        emitter->position = effect->placedPosition;
        AxisAngles(effect, emitter->angles);
        return;
    }
    emitterIndex = -1;
    effect->isActive = 0;
}

// 0x8232BDD8. Deletes every instance and frees their nodes.
EffectGroupSystem::~EffectGroupSystem()
{
    for (Node* node = firstNode; node;)
    {
        if (node->instance)
        {
            delete node->instance;
            node->instance = nullptr;
        }
        Node* const next = node->next;
        Mem_Free(node);
        node = next;
    }
    firstNode = nullptr;
}

// 0x8232BD80, EffectGroupSystem's deleting destructor: the body above, then Mem_Free.

// 0x8232BF00. Updates each instance; the world and time aren't used.
void EffectGroupSystem::Update(GameWorld*, float)
{
    for (Node* node = firstNode; node; node = node->next)
    {
        if (node->instance)
            static_cast<EffectGroupInstance*>(node->instance)->Update();
    }
}

// 0x823A93D8. Flags the emitter made last to end once it's done, with the time left when one is given; false when
// there's none.
bool World_EndLastEmitterWhenDone(GameWorld* world, float time)
{
    ParticleManager* const emitters = &world->particles;
    const int32_t index = emitters->lastEmitterIndex;
    emitters->lastEmitterIndex = -1;
    if (index == -1)
        return false;
    ParticleEmitter* const emitter = EmitterAt(emitters, index);
    emitter->flags |= kEmitterFlagEndWhenDone;
    if (time > 0.0f)
        emitter->timeLeft = time;
    return true;
}

// 0x8232A7E8. Runs the particle's emitter's hit records (its script) for the particle's latest hit; returns the events
// they raised.
int32_t Particle_RunHitScript(GameWorld* world, Particle* particle)
{
    static ParticleSpawnParams params{}; // 0x82E2B760, a function-local static
    ParticleEmitter* const emitter = particle->emitter;
    const auto* record = static_cast<const uint8_t*>(emitter->script);
    int32_t events = 0;
    for (bool running = true; running;)
    {
        switch (reinterpret_cast<const ParticleScriptRecord*>(record)->type)
        {
        case 7028:
            record += 0x4C;
            break;
        case 7029:
        {
            const auto* r = reinterpret_cast<const ParticleHitSpawnRecord*>(record);
            record += sizeof(*r);
            if (!InHitWindow(&r->hit, particle))
                break;
            if (Roll(r->hit.chance))
            {
                params.flags = 0;
                Vec4 position;
                float angles[3];
                Particle_GetHitPlacement(particle, &position, angles);
                if (r->facesVelocity && !Vector3_ToYaw(&angles[1], particle->velocity))
                    angles[1] = RandomUnit() * kTwoPi;
                SetSpawnPlace(&params, position, angles);
                const int32_t index = ParticleManager_SpawnFromAsset(emitter->manager, &r->emitterScriptId, &params);
                if (index != -1)
                    EmitterAt(emitter->manager, index)->flags |= kEmitterFlagEndWhenDone;
            }
            events |= r->events;
            break;
        }
        case 7031:
        {
            const auto* r = reinterpret_cast<const ParticleHitEventRecord*>(record);
            record += sizeof(*r);
            if (Roll(r->hit.chance) && g_lastParticleHit.hitKind == 2 && InHitWindow(&r->hit, particle))
                events |= r->events;
            break;
        }
        case 7032:
        {
            const auto* r = reinterpret_cast<const ParticleHitBounceRecord*>(record);
            record += sizeof(*r);
            if (!InHitWindow(&r->hit, particle) || !Roll(r->hit.chance))
                break;
            if (r->randomizesSpin)
                particle->flags |= kParticleRandomSpinOnBounce;
            particle->bounceScale = r->velocityScale;
            particle->spinBounceScale = r->spinScale;
            Particle_Bounce(particle);
            for (AnimatedRange* range : {&particle->angleRangeX, &particle->angleRangeY, &particle->angleRangeZ})
            {
                range->lowerBound *= r->rockScale;
                range->upperBound *= r->rockScale;
                range->current *= r->rockScale;
            }
            break;
        }
        case 7033:
        {
            const auto* r = reinterpret_cast<const ParticleHitCueRecord*>(record);
            record += sizeof(*r);
            if (InHitWindow(&r->hit, particle) && Roll(r->hit.chance))
                World_PlayCue(world, &r->soundCue, &particle->position, nullptr, 1.0f);
            break;
        }
        case 7034:
        {
            const auto* r = reinterpret_cast<const ParticleHitEndRecord*>(record);
            record += sizeof(*r);
            if (r->firstHit && particle->hitCount < static_cast<int32_t>(r->firstHit))
                break;
            if (!(r->chance >= 1.0f) && !Roll(r->chance))
                break;
            events = 1;
            break;
        }
        case 7035:
        {
            const auto* r = reinterpret_cast<const ParticleHitRecord*>(record);
            record += 0x18;
            if (!InHitWindow(r, particle))
                break;
            const uint32_t bits = RandomBits();
            float roll;
            std::memcpy(&roll, &bits, sizeof(roll));
            if (roll - 1.0f >= r->chance)
                break;
            // The Xbox reads the cue from the roll's stack slot, so it is the roll's bits and names no real cue.
            uint32_t cue = bits;
            Audio_CueExists(cue);
            if (cue)
                World_PlayCue(world, &cue, &particle->position, nullptr, 1.0f);
            break;
        }
        case 7036:
        {
            const auto* r = reinterpret_cast<const ParticleHitSpawnRecord*>(record);
            record += sizeof(*r);
            if (!InHitWindow(&r->hit, particle))
                break;
            if (Roll(r->hit.chance))
            {
                Vec4 position;
                float angles[3];
                Particle_GetHitPlacement(particle, &position, angles);
                if (!emitter->definitionAssets[0])
                {
                    params.flags = 0;
                    if (r->facesVelocity)
                        Vector3_ToYaw(&angles[1], particle->velocity);
                    SetSpawnPlace(&params, position, angles);
                    const int32_t index = ParticleManager_SpawnFromAsset(emitter->manager, &r->emitterScriptId, &params);
                    if (index != -1)
                        EmitterAt(emitter->manager, index)->flags |= kEmitterFlagEndWhenDone;
                }
                else if (emitter->childIndex == -1)
                {
                    if (!emitter->childFailed)
                    {
                        params.flags = 0;
                        if (r->facesVelocity)
                            Vector3_ToYaw(&angles[1], particle->velocity);
                        SetSpawnPlace(&params, position, angles);
                        const void* script = emitter->definitionAssets[0];
                        ParticleManager_RunEmitterScript(emitter->manager, nullptr, &script, emitter->definitionAssets[1], emitter->definitionAssets[2],
                                            emitter->definitionAssets[2], &params);
                        const int32_t index = emitter->manager->lastEmitterIndex;
                        emitter->manager->lastEmitterIndex = -1;
                        emitter->childIndex = index;
                        if (index == -1)
                        {
                            emitter->childFailed = 1;
                        }
                        else
                        {
                            StartChild(world, EmitterAt(emitter->manager, index));
                            ++emitter->holderCount;
                            EmitterAt(emitter->manager, emitter->childIndex)->parent = emitter;
                        }
                    }
                }
                else
                {
                    ParticleEmitter* const child = EmitterAt(emitter->manager, emitter->childIndex);
                    child->position = position;
                    child->angles[0] = angles[0];
                    child->angles[1] = angles[1];
                    child->angles[2] = angles[2];
                    StartChild(world, child);
                }
            }
            events |= r->events;
            break;
        }
        case 7037:
        {
            const auto* r = reinterpret_cast<const ParticleHitRumbleRecord*>(record);
            record += sizeof(*r);
            if (!InHitWindow(&r->hit, particle))
                break;
            if (Roll(r->hit.chance))
            {
                // The Xbox passes a stack slot nothing in this function writes.
                const Vec4 position{};
                RumbleEffects_Play(&r->rumbleId, &position, 1.0f, 0xFFFFFFFF);
            }
            events |= r->events;
            break;
        }
        default: // 7030 ends them, as does any type outside 7028 to 7037
            running = false;
            break;
        }
    }
    return events;
}

// 0x8239F790. With stop set, lets the script know the sound is gone and stops it; then clears the handle.
void AudioEmitter_Release(AudioEmitterHandle* sound, bool stop, int32_t unk)
{
    if (stop)
    {
        LevelScript_ReleaseHandle(sound->emitter);
        if (sound->emitter)
        {
            if (sound->workspace == 0xFFFFFFFF)
                sound->workspace = Audio_GetSoundWorkspace(sound->emitter);
            if (sound->source == -1)
                sound->source = AudioEmitter_GetSourceId(sound->emitter);
        }
        else
        {
            sound->workspace = 0xFFFFFFFF;
            sound->source = -1;
        }
        if (sound->workspace != 0xFFFFFFFF && sound->source != -1)
            Audio_GetSoundSourceManager(sound->workspace)->StopSound(sound->source, sound->emitter, unk != 0);
    }
    sound->source = -1;
    sound->workspace = 0xFFFFFFFF;
    sound->emitter = nullptr;
}

// 0x82211450. Whether the sound still plays; its workspace and source are looked up once and kept.
bool AudioEmitter_IsPlaying(AudioEmitterHandle* sound)
{
    if (sound->emitter)
    {
        if (sound->workspace == 0xFFFFFFFF)
            sound->workspace = Audio_GetSoundWorkspace(sound->emitter);
        if (sound->source == -1)
            sound->source = AudioEmitter_GetSourceId(sound->emitter);
    }
    else
    {
        sound->workspace = 0xFFFFFFFF;
        sound->source = -1;
    }
    if (sound->workspace == 0xFFFFFFFF || sound->source == -1)
        return false;
    return Audio_GetSoundSourceManager(sound->workspace)->GetSoundState(sound->source, sound->emitter) != 0;
}

// 0x82261608. Stops the sound and plays the cue in its place: on the entity's sound point, at the position, or
// unplaced; the volume is held to 0..1. Mode 3 stops only a looping one, though it asks with the old handle.
void* AudioEmitter_PlayCue(const uint32_t* workspace, AudioEmitterHandle* sound, const uint32_t* cue,
                           Entity* entity, int32_t index, const Vec4* position, const Vec4* direction, float volume)
{
    const bool stop = index != 3 ||
                      Audio_IsCueLooping(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(sound->emitter)));
    AudioEmitter_Release(sound, stop, 0);
    const float floor = Fsel(volume, volume, 0.0f);
    volume = Fsel(floor - 1.0f, 1.0f, floor);
    void* handle;
    if (entity)
        handle = audioMainPlayHashAvatar(cue, entity, index, volume, *workspace);
    else if (position)
        handle = audioMainPlayHashPosDir(cue, &position->x, direction ? &direction->x : nullptr, *workspace, volume);
    else
        handle = Audio_PlayCueHash(cue, *workspace, volume);
    sound->emitter = handle;
    LevelScript_RecordCue(handle, cue, position, direction, *workspace, true, entity, volume);
    return sound->emitter;
}

// 0x82204B98. Moves the sound's source, and the position the level script keeps for the cue.
void AudioEmitter_SetPosition(AudioEmitterHandle* sound, const Vec4* position)
{
    Audio_SetSoundPosition(sound->emitter, &position->x);
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->keepsHandles || script->isReplay)
        return;
    if (ScriptHandle* const entry = ScriptHandles_Find(&script->handles, sound->emitter, kScriptHandleCue))
    {
        entry->cuePosition = *position;
        ScriptHandle_SetSendsOnce(entry->kindId, entry);
    }
}

// 0x82326AD8. Moves the emitter with what it's attached to, or to its position plus its turned offset, and sets
// its velocity from the move.
void ParticleEmitter_FollowAttachment(ParticleEmitter* emitter, float time)
{
    const Vec4 before = emitter->currentPosition;
    Entity* const entity = emitter->entity;
    if (!entity)
    {
        emitter->currentPosition = VecAdd(emitter->position, Vector3_RotateByEulerXYZ(emitter->offsetAngles, emitter->offset));
    }
    else if (emitter->attachMode < kAttachFixed)
    {
        emitter->position = entity->position;
        Entity_GetWorldAngles(entity, emitter->angles);
        if (emitter->attachMode == kAttachNode)
        {
            if (emitter->spawnShape == 0 || emitter->spawnShape == 5)
            {
                Entity_GetNextModelSphere(entity, &emitter->shapeSize.x, &emitter->currentPosition, emitter->nodeKinds, &emitter->kindNode);
                if (emitter->spawnShape == 5)
                {
                    emitter->shapeSize.y = emitter->shapeSize.x;
                    emitter->shapeSize.z = emitter->shapeSize.x;
                }
            }
        }
        else if (emitter->attachMode == kAttachModelNode)
        {
            Entity_GetNextModelNode(entity, &emitter->currentPosition, emitter->angles, emitter->nodeId, &emitter->attachedNode);
        }
        else if (emitter->bone != -1)
        {
            const uint16_t bone = static_cast<uint16_t>(emitter->bone);
            Entity_GetBonePosition(entity, bone, &emitter->currentPosition);
            Entity_GetBoneAngles(entity, bone, emitter->angles);
        }
        else
        {
            emitter->currentPosition = entity->position;
        }
        emitter->currentPosition = VecAdd(emitter->currentPosition, emitter->offset);
    }

    if (time != 0.0f && emitter->updateCount >= 2)
        emitter->velocity = VecScale(VecSub(emitter->currentPosition, before), emitter->velocityScale / time);
    else
        emitter->velocity = Vec4{kVecZero.x, kVecZero.y, kVecZero.z, kVecZero.w};
}

// 0x82327248. Takes a free particle, sets it up and runs it for the time; it's freed if that ends it.
void ParticleEmitter_SpawnParticle(GameWorld* world, ParticleEmitter* emitter, float time)
{
    if (emitter->firstFree == 0xFFFF)
        return;
    Particle* const particle = &emitter->Particles()[emitter->firstFree];
    emitter->firstFree = particle->nextFree;
    particle->nextFree = kParticleInUse;
    particle->emitter = emitter;
    particle->script = emitter->script;
    ++emitter->usedCount;
    Particle_Init(particle);
    if (static_cast<uint32_t>(emitter->state) < 4)
        ParticleEmitter_StartParticleFrames(emitter, particle);

    ParticleEmitter_PlaceParticle(emitter, particle, world);
    int32_t hit = 0;
    int32_t hits = 0;
    if (time > 0.0f && !ParticleEmitter_UpdateParticle(world, particle, time, &hit, &hits))
        ParticleEmitter_FreeParticle(emitter, particle);
}

// 0x823269C8. Moves the point by a random amount up to spawnJitter each way.
void ParticleEmitter_JitterPoint(const ParticleEmitter* emitter, Vec4* point)
{
    const float z = RandomBetween(-emitter->spawnJitter[2], emitter->spawnJitter[2]);
    const float y = RandomBetween(-emitter->spawnJitter[1], emitter->spawnJitter[1]);
    const float x = RandomBetween(-emitter->spawnJitter[0], emitter->spawnJitter[0]);
    *point = VecAdd(*point, Vec4{x, y, z, 0.0f});
}

// 0x82326CD8. A spawn point: a random point in the emitter's shape, maybe jittered, turned by its rotation (and its
// angles under flag 2) and moved to its position.
void ParticleEmitter_PickSpawnPoint(const ParticleEmitter* emitter, Vec4* out)
{
    const float scale = emitter->scale;
    const int32_t edge = static_cast<int32_t>(emitter->flags & kEmitterFlagShapeEdge);
    switch (emitter->spawnShape)
    {
    case 1:
    {
        const float length = emitter->shapeSize.x * scale;
        out->x = RandomBetween(length * -0.5f, length * 0.5f);
        out->y = 0.0f;
        out->z = 0.0f;
        break;
    }
    case 2:
    {
        const float size[2] = {emitter->shapeSize.x * scale, emitter->shapeSize.z * scale};
        Random_PointInEllipseXZ(out, edge, size);
        break;
    }
    case 3:
    {
        const float size[2] = {emitter->shapeSize.x * scale, emitter->shapeSize.z * scale};
        Random_PointInRectXZ(out, edge, size);
        break;
    }
    case 4:
    {
        const Vec4 size = VecScale(emitter->shapeSize, scale);
        Random_PointInBox(out, edge, &size);
        break;
    }
    case 5:
    {
        const Vec4 size = VecScale(emitter->shapeSize, scale);
        const float a = Random_AngleInRange(emitter->shapeLowAngles[0], emitter->shapeHighAngles[0]);
        const float b = Random_AngleInRange(emitter->shapeLowAngles[1], emitter->shapeHighAngles[1]);
        const float distance = edge ? 1.0f : RandomUnit();
        // The Xbox's base is v77, the zero vector.
        *out = VecMul(Vector3_MoveAlongAngles(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, a, b, distance), size);
        break;
    }
    case 6:
    {
        const Vec4 size = VecScale(emitter->shapeSize, scale);
        Random_PointInCylinderAlongX(out, edge, &size, emitter->shapeLowAngles[0], emitter->shapeHighAngles[0]);
        break;
    }
    default:
        *out = Vec4{kVecZero.x, kVecZero.y, kVecZero.z, kVecZero.w};
        break;
    }

    if (emitter->flags & kEmitterFlagJitter)
        ParticleEmitter_JitterPoint(emitter, out);
    *out = RotateByEmitter(emitter, *out);
    if (emitter->flags & kEmitterFlagTurnByAngles)
        *out = Vector3_RotateByEulerXYZ(emitter->angles, *out);
    *out = VecAdd(emitter->position, *out);
}

// 0x82326680. A spawn velocity: a random speed along a direction velocityMode picks, plus addedVelocity, all scaled by
// scale. Kinds past 5 leave out as it was before that.
void ParticleEmitter_PickSpawnVelocity(const ParticleEmitter* emitter, const Vec4* position, Vec4* out)
{
    float speed = RandomBetween(emitter->lowSpeed, emitter->highSpeed);
    switch (emitter->velocityMode)
    {
    case 0:
        *out = Vec4{kVecZero.x, kVecZero.y, kVecZero.z, kVecZero.w};
        break;
    case 1:
    case 2:
    {
        // Away from the emitter's position, or from where it is now.
        const Vec4& from = emitter->velocityMode == 1 ? emitter->position : emitter->currentPosition;
        float angles[3];
        Vector3_ToPitchYaw(&angles[0], &angles[1], VecSub(*position, from));
        angles[2] = 0.0f;
        speed = RandomBetween(emitter->lowSpeed, emitter->highSpeed);
        *out = Vector3_RotateByEulerXYZ(angles, Vec4{0.0f, 0.0f, speed, 0.0f});
        break;
    }
    case 5:
        speed = RandomBetween(emitter->lowSpeed, emitter->highSpeed);
        [[fallthrough]];
    case 3:
    case 4:
    {
        float angles[3];
        angles[0] = Random_AngleInRange(emitter->velocityLowAngles[0], emitter->velocityHighAngles[0]);
        angles[1] = Random_AngleInRange(emitter->velocityLowAngles[1], emitter->velocityHighAngles[1]);
        angles[2] = Random_AngleInRange(emitter->velocityLowAngles[2], emitter->velocityHighAngles[2]);
        *out = RotateByEmitter(emitter, Vector3_RotateByEuler(angles, Vec4{0.0f, 0.0f, speed, 0.0f}));
        if (emitter->velocityMode == 4)
            *out = Vector3_RotateByEuler(emitter->angles, *out);
        break;
    }
    default:
        break;
    }
    *out = VecScale(VecAdd(*out, emitter->addedVelocity), emitter->scale);
}

// 0x823248E8. Gives the particle a body of the asset's shape, mass 5, at its position and velocity.
void Particle_CreateDebrisRigidBody(Particle* particle, void* asset)
{
    constexpr float kDebrisMass = 5.0f; // flt_82104B08
    constexpr int32_t kBodySize = 0x200;
    constexpr int32_t kBodyMemoryClass = 45;
    auto* const havokAsset = static_cast<HavokAsset*>(asset);
    HavokMassProperties mass{};
    HavokShapesChunk_GetMassProperties(HavokAsset_FindShapesChunk(havokAsset), &mass, kDebrisMass);

    HavokRigidBodyCinfo info;
    hkpRigidBodyCinfo_ctor(&info);
    info.shape = Caff_Pointer(havokAsset->mainObject);
    info.position = particle->position;
    info.linearVelocity = particle->velocity;
    for (int i = 0; i < 3; ++i)
        info.inertiaTensor[i] = mass.inertiaTensor[i];
    info.centerOfMass = mass.centerOfMass;
    info.mass = mass.mass;
    info.motionType = 1;
    info.quality = 3;
    info.contactShapeKeyCount = 2;

    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kBodySize, kBodyMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kBodySize;
    particle->body = hkpRigidBody_ctorWithCinfo(memory, &info);
    HavokEntity_SetUserData(particle->body, nullptr);
    HavokEntity_SetName(particle->body, "Debris Particle");
    particle->isBodyRemoved = 0;
}

// 0x82326FC8. Places the new particle at a spawn point with its spawn velocity, plus the emitter's, and the
// emitter's angles; with the emitter's model made it also gets a debris body in the world.
void ParticleEmitter_PlaceParticle(ParticleEmitter* emitter, Particle* particle, GameWorld* world)
{
    Vec4 position;
    ParticleEmitter_PickSpawnPoint(emitter, &position);
    particle->position = position;
    particle->lastCheckPosition = position;
    Vec4 velocity{};
    ParticleEmitter_PickSpawnVelocity(emitter, &position, &velocity);
    particle->velocity = VecAdd(velocity, emitter->velocity);
    particle->angles[0] = emitter->angles[0];
    particle->angles[1] = emitter->angles[1];
    particle->angles[2] = emitter->angles[2];
    if (emitter->state == kEmitterModelMade)
    {
        Particle_CreateDebrisRigidBody(particle, emitter->debrisAsset);
        WorldPhysics_AddBody(&world->physics, particle->body, 0);
    }
}

// 0x82327A68. Puts the particle in its spawn state and picks its radiusScale from its emitter's.
void Particle_Init(Particle* particle)
{
    ParticleColorFade& fade = particle->colorFade;
    for (int32_t i = 0; i < 4; ++i)
    {
        fade.currentValues[i] = 255.0f;
        fade.targets[i] = 255.0f;
    }
    fade.currentValues[4] = 0.0f;
    fade.targets[4] = 0.0f;
    for (float& value : fade.speeds)
        value = 0.0f;
    particle->hitCount = 0;
    particle->runningFlags = 0;
    particle->radiusSpeed = 0.0f;
    particle->targetRadius = 1.0f;
    for (float& value : particle->waitRange)
        value = -1.0f;
    particle->scriptWait = 0.0f;
    particle->frameRange = AnimatedRange{};
    particle->oscillator = SineOscillator3{};
    particle->angleRangeX = AnimatedRange{};
    particle->angleRangeY = AnimatedRange{};
    particle->angleRangeZ = AnimatedRange{};
    std::memset(particle, 0, offsetof(Particle, runningFlags));

    particle->bounceScale = 1.0f;
    particle->spinBounceScale = 1.0f;
    particle->radius = 1.0f;
    particle->checksSinceHit = 1;
    particle->collisionCheckCountdown = 1;
    const float spread = particle->emitter->radiusScaleVariation;
    const float low = 1.0f - spread;
    particle->radiusScale = ((spread + 1.0f - low) * RandomUnit() + low) * particle->emitter->particleRadiusScale;
}

// 0x82327C18. Sets up the particle's frameRange from the emitter: its bounds, maybe a random start, and a random
// speed and direction.
void ParticleEmitter_StartParticleFrames(ParticleEmitter* emitter, Particle* particle)
{
    const bool hasSpeed = emitter->lowFrameSpeed != 0.0f || emitter->highFrameSpeed != 0.0f;
    if (emitter->lastFrame <= 1)
        return;
    AnimatedRange* const range = &particle->frameRange;
    AnimatedRange_SetBounds(range, 0.0f, static_cast<float>(emitter->lastFrame));
    if (emitter->frameFlags & 0x1)
    {
        const float start = RandomUnit() * static_cast<float>(emitter->lastFrame + 1);
        range->current = Fsel(start - range->upperBound, range->upperBound, Fsel(start - range->lowerBound, start, range->lowerBound));
    }
    if (!hasSpeed || (emitter->frameFlags & 0x10))
        return;

    particle->runningFlags |= 4;
    AnimatedRange_SetSpeed(range, (emitter->highFrameSpeed - emitter->lowFrameSpeed) * RandomUnit() + emitter->lowFrameSpeed);
    uint32_t flags;
    if (emitter->frameFlags & 0x8)
        flags = RandomUnit() > 0.5f ? kAnimatedRangeRising | kAnimatedRangeBounce
                                    : kAnimatedRangeFalling | kAnimatedRangeBounce;
    else
        flags = ((static_cast<uint32_t>(emitter->frameFlags) << 1) & kAnimatedRangeWrap) | kAnimatedRangeRising;
    if (range->lowerBound != range->upperBound)
        range->flags = flags & 0xFF;
}

// 0x82327330. Follows what the emitter is attached to, spawns the particles due over the time, spread along the
// move, and runs the rest; false once it's done.
bool ParticleEmitter_Update(GameWorld* world, ParticleEmitter* emitter, float time)
{
    if (emitter->awaitsDraw && ++emitter->skippedUpdates < 3)
        return true;
    if (emitter->skippedUpdates > 1)
        time *= static_cast<float>(emitter->skippedUpdates);
    emitter->skippedUpdates = 0;

    if (emitter->spawnInterval != kSpawnBurst && emitter->timeLeft != kSpawnStopped)
    {
        if (emitter->timeLeft > 0.0f)
            emitter->timeLeft -= time;
        else
            emitter->spawnInterval = kSpawnStopped;
    }

    if (emitter->flags & kEmitterFlagFaceCamera)
    {
        Vector3_ToPitchYaw(&emitter->angles[0], &emitter->angles[1], g_cameraForward);
        emitter->rotationChanged = 1;
        emitter->angles[2] = 0.0f;
        emitter->rotationAngles[2] = 0.0f;
        emitter->rotationAngles[0] = emitter->angles[0];
        emitter->rotationAngles[1] = emitter->angles[1];
    }
    if (emitter->rotationChanged)
    {
        BuildRotation(emitter);
        emitter->rotationChanged = 0;
    }
    AudioEmitter_SetPosition(&emitter->sound, &emitter->position);

    if (emitter->updateCount)
    {
        const float interval = emitter->spawnInterval;
        uint32_t count = 0;
        if (interval == kSpawnBurst)
        {
            if (emitter->hasPendingBurst)
            {
                count = 1;
                emitter->hasPendingBurst = 0;
            }
            else
            {
                count = static_cast<uint32_t>(emitter->capacity - emitter->usedCount);
            }
        }
        else if (interval != kSpawnStopped && interval != kSpawnNone)
        {
            while (emitter->nextSpawnTimer <= 0.0f)
            {
                emitter->nextSpawnTimer += interval;
                ++count;
            }
            emitter->nextSpawnTimer -= time;
        }
        const float spawns = static_cast<float>(count);
        if (interval == kSpawnBurst && emitter->timeLeft != kSpawnStopped)
            emitter->spawnInterval = kSpawnStopped;

        // Only a mode 0 attachment is moved again for each spawn.
        bool movePerSpawn = true;
        if (!emitter->entity || emitter->attachMode != kAttachNode)
        {
            ParticleEmitter_FollowAttachment(emitter, time);
            movePerSpawn = false;
        }

        if (spawns != 0.0f)
        {
            const Vec4 position = emitter->position;
            const float step = time / spawns;
            int32_t i = 0;
            for (float k = 0.0f; k < spawns; k = static_cast<float>(++i))
            {
                const float along = Math_Remap(k, 0.0f, spawns, 0.0f, 1.0f);
                if (movePerSpawn)
                    ParticleEmitter_FollowAttachment(emitter, time);
                emitter->position = VecAdd(VecScale(VecSub(emitter->currentPosition, emitter->lastPosition), along), emitter->lastPosition);
                AdvanceEmitterAngles(emitter, step);
                ParticleEmitter_SpawnParticle(world, emitter, k * step);
            }
            emitter->position = position;
        }
        else
        {
            AdvanceEmitterAngles(emitter, time);
        }
    }
    else
    {
        emitter->updateCount = 1;
        ParticleEmitter_FollowAttachment(emitter, time);
    }

    if (emitter->state != kEmitterModelMade)
        ParticleEmitter_UpdateParticles(world, emitter, time);

    if (emitter->deadCount == emitter->capacity || (emitter->spawnInterval == kSpawnStopped && emitter->usedCount == emitter->deadCount))
    {
        if (emitter->childIndex != -1)
        {
            ParticleEmitter* const child = EmitterAt(emitter->manager, emitter->childIndex);
            child->spawnInterval = kSpawnStopped;
            child->flags |= kEmitterFlagEndWhenDone;
            emitter->childIndex = -1;
        }
        if ((emitter->flags & kEmitterFlagEndWhenDone) && !emitter->holderCount)
            return false;
    }
    emitter->awaitsDraw = 1;
    emitter->lastPosition = emitter->currentPosition;
    return true;
}
