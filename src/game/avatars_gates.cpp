#include "game/avatars_gates.h"

#include <algorithm>
#include <cmath>
#include <new>

#include "core/caff.h"
#include "game/avatar_callouts.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_showdown_town.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/engine.h"
#include "game/lift_action.h"
#include "game/replay_recorder.h"
#include "game/vehicle_messages.h"
#include "game/world_effects_gate.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kMsgGateFadeOut = 231; // objMsgId_Banjo_Avatar_Gate_FadeOut
constexpr int32_t kEventGateState = 90;
constexpr float kTwoPi = 6.2831855f;

// The air gate's states: hidden, two orange and three green, the last with the picture.
constexpr int32_t kGateHidden = 0;
constexpr int32_t kGateOrange = 1;
constexpr int32_t kGateOrangeLast = 2;
constexpr int32_t kGateGreen = 3;
constexpr int32_t kGateGreenFirst = 4;
constexpr int32_t kGatePicture = 5;

constexpr uint32_t kDrawHidden = 0x400; // a draw entry's per-viewport flags
constexpr uint32_t kDrawTinted = 0x1000;
constexpr uint32_t kDrawLit = 4;

// The timed gate's.
constexpr int32_t kTagPlayer = 9;
constexpr int32_t kTagVehicle = 385;
constexpr int32_t kStateOpen = 2;
constexpr uint32_t kFlagOpen = 1;
constexpr int32_t kLiftAtTop = 2;
constexpr int32_t kLiftGoingUp = 1;
constexpr int32_t kActionMemoryClass = 41;
constexpr float kTellAgain = 10.0f;
constexpr int32_t kOpeningSound = 1; // of the entity's soundSlots
constexpr int32_t kCalloutOpened = 247;
constexpr int32_t kCalloutOpening = 248;
constexpr const char* kGateBody = "polySurface4";

struct EventGateState
{
    uint32_t id;
    int32_t state;
};

EntityAvatarAirGateState& AirGate(Entity* entity)
{
    return entity->airGate;
}

EntityAvatarTimedGateState& TimedGate(Entity* entity)
{
    return entity->timedGate;
}

// A point on the rectangle's edge, that far along it from the bottom left corner.
Vec4 AlongRectangle(const EntityAvatarAirGateState& own, float distance)
{
    const float height = own.halfHeight * 2.0f;
    const float width = own.radius * 2.0f;
    const float half = height + width;
    float across;
    float up;
    if (distance > half)
    {
        const float back = half * 2.0f - distance;
        across = back;
        up = back - width;
    }
    else
    {
        across = distance - height;
        up = distance;
    }
    return Vec4{std::min(std::max(across, 0.0f), width) - own.radius,
                std::min(std::max(up, 0.0f), height) - own.halfHeight, 0.0f, 0.0f};
}

// The player or the vehicle in the timed gate's phantom.
Entity* InPhantom(void* phantom)
{
    const int32_t count = HavokPhantom_OverlapCount(phantom);
    for (int32_t i = 0; i < count; ++i)
    {
        auto* const found = static_cast<Entity*>(HavokPhantom_OverlapUserData(phantom, i));
        if (found && (found->tag == kTagPlayer || found->tag == kTagVehicle))
            return found;
    }
    return nullptr;
}
} // namespace

// 0x823F1678
const ObjectClass* EntityAvatarAirGate_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarAirGate_GetSize;
        table.init = EntityAvatarAirGate_Init;
        table.destroy = EntityAvatarAirGate_Destroy;
        table.handleMessage = EntityAvatarAirGate_HandleMessage;
        table.step = EntityAvatarAirGate_Step;
        table.stepAfterPhysics = ObjectClass_DoNothing;
        table.addToDrawList = EntityAvatarAirGate_AddToDrawList;
        return table;
    }();
    return &objectClass;
}

// 0x823F1660. The Xbox's own entity is 2848 bytes.
void EntityAvatarAirGate_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarAirGateParams);
}

// 0x823F1718
int32_t EntityAvatarAirGate_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarAirGateState& own = AirGate(entity);
    const auto& gate = *static_cast<const EntityAvatarAirGateParams*>(params);
    const int32_t count = gate.trailCount;
    InlineArray_Init(&own.trails, sizeof(AirGateTrail), static_cast<uint32_t>(count), 0);
    own.isRectangle = gate.isRectangle;
    own.radius = gate.radius;
    own.halfHeight = gate.halfHeight;
    own.trailSize = gate.trailSize * gate.radius * 0.033333335f;
    own.trailSpeed = gate.trailSpeed;
    own.gateEffect = nullptr;
    for (int32_t slot = 0; slot < 2; ++slot)
    {
        own.playerLooks[slot].trailAngle = 0.0f;
        own.playerLooks[slot].state = kGateHidden;
        EntityAvatarAirGate_SetState(entity, kGateHidden, slot);
    }

    const float spacing =
        (own.isRectangle ? (own.halfHeight + own.radius) * 4.0f : kTwoPi) / static_cast<float>(count);
    for (int32_t i = 0; i < count; ++i)
        static_cast<AirGateTrail*>(InlineArray_Push(&own.trails))->startOffset = static_cast<float>(i) * spacing;

    const float inverseScale = 1.0f / (entity->scaleZ * entity->modelScale);
    own.gateEffect = new AirGateEffect(reinterpret_cast<GameWorld*>(Caff_Pointer(params->worldAddress)), count, own.radius,
                                  own.trailSize, entity, &gate.middlePicture, &gate.middleTexture, &gate.firstTrailTexture, &gate.secondTrailTexture, own.isRectangle,
                                  entity->position, Vec4_Scaled(entity->transform.r[2], inverseScale));
    if (own.isRectangle)
    {
        own.gateEffect->gateHalfWidth = own.radius;
        own.gateEffect->gateHalfHeight = own.halfHeight;
    }
    EntityAvatarAirGate_MoveTrails(entity, 0, 0.0f);
    EntityAvatarAirGate_MoveTrails(entity, 1, 0.0f);
    entity->sphereRadius = (std::max(own.radius, own.halfHeight) * 1.41f + own.trailSize) / (entity->scaleZ * entity->modelScale);
    own.time = 0.0f;
    return 1;
}

// 0x823F19A8
void EntityAvatarAirGate_Destroy(Object* object)
{
    InlineArray_Free(&AirGate(AsEntity(object)).trails);
}

// 0x823F19B0
void EntityAvatarAirGate_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarAirGateState& own = AirGate(entity);
    const float step = entity->frameTime;
    own.time += step;
    for (int32_t slot = 0; slot < 2; ++slot)
    {
        EntityAvatarAirGatePlayerLook& state = own.playerLooks[slot];
        const int32_t active = state.state != kGateHidden;
        if (own.gateEffect)
        {
            own.gateEffect->drawsInSlot[slot] = entity->isShownInSlot[slot];
            own.gateEffect->drawsTrails[slot] = active;
        }
        if (active)
            EntityAvatarAirGate_MoveTrails(entity, slot, step);
        if (state.isFadingOut && state.opacity != 0.0f)
            state.opacity = std::max(state.opacity - step, 0.0f);
    }
    avatar_Step(entity, world);
}

// 0x823F1A98. Draws the model at every trail, each player slot's only in its own viewport.
WorldDrawEntry* EntityAvatarAirGate_AddToDrawList(Entity* entity, void* const* localPlayers,
                                                        WorldDrawList* list)
{
    EntityAvatarAirGateState& own = AirGate(entity);
    WorldDrawEntry* entry = nullptr;
    const Matrix44 rotation = Matrix44_RotationQuaternion(entity->rotation);
    for (int32_t slot = 0; slot < 2; ++slot)
    {
        if (!g_viewportCameras[slot])
            continue;
        const EntityAvatarAirGatePlayerLook& state = own.playerLooks[slot];
        const float opacity = state.isFadingOut ? state.opacity : 1.0f;
        if (!(opacity > 0.0f))
            continue;
        for (const auto* trail = InlineArray_Begin<AirGateTrail>(own.trails);
             trail < InlineArray_End<AirGateTrail>(own.trails); ++trail)
        {
            entry = Entity_AddToDrawList(entity, localPlayers, list);
            const float scale = own.trailSize * opacity;
            Matrix44 frame = Matrix44_Multiply(Matrix44_Scaling(scale, scale, scale), rotation);
            const Vec4& position = trail->positions[slot];
            frame.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
            *entry->frames = frame;
            entry->flags[slot ^ 1] |= kDrawHidden;

            float colour[4]; // the Xbox puts the alpha in the entry too, past the tint
            Color_UnpackArgb(state.colour, colour);
            std::copy(colour, colour + 3, entry->tint);
            entry->flags[slot] |= kDrawTinted;
            if (state.isShown)
                entry->flags[slot] |= kDrawLit;
        }
    }
    return entry;
}

// 0x823F1D60
void EntityAvatarAirGate_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgGeneralActivate:
        EntityAvatarAirGate_SetState(entity, kGateGreen, 0);
        EntityAvatarAirGate_SetState(entity, kGateGreen, 1);
        break;
    case kObjMsgGeneralDeactivate:
        EntityAvatarAirGate_SetState(entity, kGateHidden, 0);
        EntityAvatarAirGate_SetState(entity, kGateHidden, 1);
        break;
    case kVehicleMsgSceneReplayCreateFunctional:
        static_cast<VehicleMessageInt*>(message)->value = 11;
        return;
    case kObjMsgBanjoAvatarGateChangeState:
    {
        const auto& change = *static_cast<const WorldMessageGateState*>(message);
        EntityAvatarAirGate_SetState(entity, change.state, static_cast<int32_t>(change.playerSlot));
        break;
    }
    case kMsgGateFadeOut:
    {
        EntityAvatarAirGatePlayerLook& state =
            AirGate(entity).playerLooks[static_cast<const WorldMessageGateFadeOut*>(message)->playerSlot];
        state.isFadingOut = 1;
        state.opacity = 1.0f;
        break;
    }
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x823F1E48
void EntityAvatarAirGate_MoveTrails(Entity* entity, int32_t slot, float time)
{
    EntityAvatarAirGateState& own = AirGate(entity);
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    const float turn = own.trailSpeed * time;
    const float perimeter = (own.halfHeight + own.radius) * 4.0f;
    float step = 0.0f;
    if (own.isRectangle)
        step = Math_Tan(turn) * own.radius;
    else
        own.playerLooks[slot].trailAngle += turn;

    auto* const trails = InlineArray_Begin<AirGateTrail>(own.trails);
    const auto* const end = InlineArray_End<AirGateTrail>(own.trails);
    for (AirGateTrail* trail = trails; trail < end; ++trail)
    {
        Vec4 local;
        if (own.isRectangle)
        {
            trail->startOffset += step;
            if (trail->startOffset > perimeter)
                trail->startOffset -= perimeter;
            local = AlongRectangle(own, trail->startOffset);
        }
        else
        {
            const float angle = own.playerLooks[slot].trailAngle + trail->startOffset;
            local = Vec4{std::sin(angle) * own.radius, std::cos(angle) * own.radius, 0.0f, 0.0f};
        }
        const Vec4 position = Vec4_Add(Vector3_RotateByEuler(angles, local), entity->position);
        trail->positions[slot] = position;
        if (own.gateEffect)
        {
            AirGateEffect::Trail& head = own.gateEffect->trailHeads[trail - trails][slot];
            head.lastPosition = head.hasLastPosition ? head.position : position;
            head.hasLastPosition = 1;
            head.position = position;
        }
    }
    if (own.gateEffect)
        std::copy(angles, angles + 3, own.gateEffect->gateAngles);
}

// 0x823F20F0. Sets the player slot's state and the look that goes with it, recording it for the slot's own player.
void EntityAvatarAirGate_SetState(Entity* entity, int32_t state, int32_t slot)
{
    EntityAvatarAirGateState& own = AirGate(entity);
    LevelScript* const script = RecordingScript(entity);
    if (script && g_session.hasFirstPlayer &&
        Player_SlotFromController(g_session.players[0]) == static_cast<uint32_t>(slot))
    {
        if (ScriptHandle* const handle = ScriptHandles_Find(&script->handles, entity, 0))
        {
            handle->word10.gateState = static_cast<uint32_t>(state);
            if (script->isRecording)
            {
                const EventGateState event{handle->id, state};
                script->recorder->RecordEvent(script, kEventGateState, &event);
            }
        }
    }

    EntityAvatarAirGatePlayerLook& look = own.playerLooks[slot];
    const bool wasGreen = look.state == kGateGreen || look.state == kGateGreenFirst;
    look.state = state;
    look.isFadingOut = 0;
    look.opacity = 1.0f;
    if (state == kGateHidden)
    {
        look.isShown = 0;
        look.colour = 0xFF0000FF;
        if (own.gateEffect)
        {
            own.gateEffect->slotColours[slot] = look.colour >> 8;
            own.gateEffect->drawsMiddle[slot] = !wasGreen;
        }
        return;
    }

    switch (state)
    {
    case kGateOrange:
    case kGateOrangeLast:
        look.colour = 0xFF8000FF;
        break;
    case kGateGreen:
    case kGateGreenFirst:
    case kGatePicture:
        look.colour = 0x00FF00FF;
        break;
    default:
        look.colour = 0xFF0000FF;
        break;
    }
    look.isShown = 1;
    if (own.gateEffect)
    {
        own.gateEffect->slotColours[slot] = look.colour >> 8;
        own.gateEffect->showsPicture[slot] = state == kGatePicture;
        own.gateEffect->drawsMiddle[slot] = 1;
    }
}

// 0x82232978
const ObjectClass* EntityAvatarTimedGate_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarTimedGate_GetSize;
        table.init = EntityAvatarTimedGate_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarTimedGate_HandleMessage;
        table.step = EntityAvatarTimedGate_Step;
        table.stepAfterPhysics = EntityAvatarTimedGate_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8242E758. The Xbox's own entity is 2848 bytes.
void EntityAvatarTimedGate_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarTimedGateParams);
}

// 0x8242E770. The Xbox leaves the phantom, the action and the water's body to the handler.
int32_t EntityAvatarTimedGate_Init(Object* object, const ObjCreateParams* params)
{
    EntityAvatarTimedGateState& own = TimedGate(AsEntity(object));
    const auto& gate = *static_cast<const EntityAvatarTimedGateParams*>(params);
    own.requests = 0;
    own.visitor = nullptr;
    own.levelShape = gate.levelShape;
    own.unk08 = gate.cutscene;
    own.openScript = gate.openScript;
    own.waterDropScript = gate.waterDropScript;
    own.waterBackScript = gate.waterBackScript;
    own.shutDialog = gate.shutDialog;
    own.gateRise = gate.gateRise;
    own.openFlag = GameFlagByName(gate.openFlagName);
    own.startOpenFlag = GameFlagByName(gate.startOpenFlagName);
    own.waterId = gate.waterId;
    own.waterDrop = gate.waterDrop;
    own.waterDropTime = gate.waterDropTime;
    own.state = 0;
    own.isWaterDown = 0;
    own.waterDownTime = gate.waterDownTime;
    own.dialogDelay = kTellAgain;
    return 1;
}

// 0x8242E878. Lets the water back in once its time is up.
void EntityAvatarTimedGate_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarTimedGateState& own = TimedGate(entity);
    if (own.dialogDelay != 0.0f)
        own.dialogDelay = std::max(own.dialogDelay - entity->frameTime, 0.0f);
    if (own.isWaterDown)
    {
        own.waterDownTimeLeft -= entity->frameTime;
        if (own.waterDownTimeLeft <= 0.0f)
        {
            if (own.waterBody > -1)
            {
                LevelWater_SetLayerLevel(entity->world->water, own.waterBody, 1, 0.0f, own.waterDropTime, 0);
                if (own.waterBackScript)
                    WorldScriptRequests_RequestScript(&entity->world->scriptRequests, &own.waterBackScript, 1);
                own.isWaterDown = 0;
            }
            own.waterDownTimeLeft = 0.0f;
        }
    }
    avatar_Step(entity, world);
}

// 0x8242E960
void EntityAvatarTimedGate_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarTimedGateState& own = TimedGate(entity);
    if (own.requests & kFlagOpen)
    {
        if (own.liftAction)
        {
            own.liftAction->isRunning = 1;
            hkpEntity_Activate(avatar_FindPhysicsPartsByName(entity, kGateBody, nullptr)->body);
        }
        own.requests &= ~kFlagOpen;
    }
    if (own.isRising && own.liftAction && own.liftAction->phase == kLiftAtTop)
    {
        own.isRising = 0;
        StopSound(entity, kOpeningSound);
        Entity_RunCallouts(entity, kCalloutOpened, nullptr);
    }
    if (!own.state && own.phantom)
    {
        Entity* const found = InPhantom(own.phantom);
        if (!own.visitor && found)
        {
            if (own.openFlag && PlayerHasFlag(own.openFlag))
            {
                own.isRising = 1;
                own.state = kStateOpen;
                own.requests |= kFlagOpen;
                WorldScriptRequests_RequestScript(&world->scriptRequests, &own.openScript, 1);
                Entity_RunCallouts(entity, kCalloutOpening, nullptr);
            }
            else if (own.dialogDelay <= 0.0f && found->tag == kTagVehicle)
            {
                own.dialogDelay = kTellAgain;
                WorldScriptRequests_RequestDialog(&world->scriptRequests, &own.shutDialog, 1);
            }
        }
        own.visitor = found;
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x8242EB90
void EntityAvatarTimedGate_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarTimedGateState& own = TimedGate(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
    {
        avatar_HandleMessage(object, message);
        GameWorld* const world = static_cast<const WorldMessageWorld*>(message)->world;
        own.waterBody = LevelWater_FindBodyForSheet(world->water, own.waterId);
        if (own.levelShape)
        {
            if (const LevelShape* const shape = ShapeById(world->levelShapes, own.levelShape))
            {
                Vec4 min{};
                Vec4 max{};
                LevelShape_GetAabb(shape, &min, &max);
                own.phantom = NewPhantom(min, max);
                WorldPhysics_AddPhantom(&world->physics, own.phantom, 0);
            }
        }

        const float speed = own.startOpenFlag && PlayerHasFlag(own.startOpenFlag) ? 1.0f : 2.0f;
        void* const body = avatar_FindPhysicsPartsByName(entity, kGateBody, nullptr)->body;
        void* const data = HavokConstraint_Data(hkpEntity_GetConstraint(body, 0));
        void* const memory =
            hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokActionLift), kActionMemoryClass);
        own.liftAction = new (memory)
            HavokActionLift(data, own.gateRise, 0.0f, speed, speed, 1.0f, 100.0f, 100.0f, 1, kLiftGoingUp);
        own.liftAction->memSizeAndFlags = sizeof(HavokActionLift);
        own.liftAction->isRunning = 0;
        hkpArrayAction_AddEntity(own.liftAction, body);
        hkpRigidBody_SetDeactivatorType(body, 1);
        hkpEntity_Activate(body);
        AddAction(&entity->world->physics, own.liftAction);
        ++entity->noCarryCount;
        return;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const auto& removed = *static_cast<const WorldMessageAvatarInserted*>(message);
        if (removed.object != entity)
            break;
        if (own.phantom)
        {
            FreePhantom(removed.world, own.phantom);
            own.phantom = nullptr;
        }
        if (own.liftAction)
        {
            if (void* const world = HavokAction_World(own.liftAction))
                hkpWorld_RemoveAction(world, own.liftAction);
            HavokReferencedObject_RemoveReference(own.liftAction);
            own.liftAction = nullptr;
        }
        break;
    }
    case kObjMsgSceneBegin:
        Entity_RegisterBoltHead(entity, 1, 1, 0, 0.0f, 0.0f, 0);
        if (own.startOpenFlag && PlayerHasFlag(own.startOpenFlag))
        {
            own.state = kStateOpen;
            own.requests |= kFlagOpen;
            WorldScriptRequests_RequestScript(&entity->world->scriptRequests, &own.openScript, 1);
        }
        break;
    case kObjMsgBanjoBoltHeadActivated:
        if (own.waterBody > -1)
        {
            if (own.isWaterDown != 1)
            {
                LevelWater_SetLayerLevel(entity->world->water, own.waterBody, 1, -own.waterDrop, own.waterDropTime, 0);
                own.waterDownTimeLeft = own.waterDownTime;
                if (own.waterDropScript)
                    WorldScriptRequests_RequestScript(&entity->world->scriptRequests, &own.waterDropScript, 1);
                own.isWaterDown = 1;
            }
        }
        else if (!own.state)
        {
            own.state = kStateOpen;
            own.requests |= kFlagOpen;
            Entity_RunCallouts(entity, kCalloutOpening, nullptr);
            own.isRising = 1;
            WorldScriptRequests_RequestScript(&entity->world->scriptRequests, &own.openScript, 1);
        }
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}
