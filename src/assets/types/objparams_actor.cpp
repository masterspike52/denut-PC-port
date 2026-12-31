#include "assets/types/objparams.h"

// An actor and its parts: the params of game/actor.h, banjoactor.h, actor_body*.h, actor_mind.h, entity_mind_*.h
// and actor_parts.h.
namespace assets
{
namespace
{
void VisitBanjoactor(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.I32("actorKind", at + 0x1C0);
    c.I32("navigationPlace", at + 0x1C4);
    c.I32("unk1C8", at + 0x1C8);
    c.I32("unk1CC", at + 0x1CC);
    c.Aid("strategyAsset", at + 0x1D0);
    c.Aid("mindAsset", at + 0x1D4);
    c.Aid("bodyAsset", at + 0x1D8);
    c.U32("unk1DC", at + 0x1DC);
    c.U16("droneIdleKind", at + 0x1E0);
    c.U16("actorFlags", at + 0x1E2);
    c.U8s("modelValues", at + 0x1E4, 6);
    c.I32("navigationBoundsKind", at + 0x1EC);
    c.I32("navigationBoundsMargin", at + 0x1F0);
    c.Text("indicatorName", at + 0x1F4, 0x40);
    c.I32("seatKind", at + 0x234);
    c.I32("isLivePlayer", at + 0x238);
    c.Text("statsTypeName", at + 0x23C, 0x40);
}

void VisitActorBodyLimit(Codec& c, uint32_t at)
{
    c.I16("unk00", at);
    c.F32("unk04", at + 0x04);
    c.F32("unk08", at + 0x08);
}

// The game never reads unk240.
void VisitActorBody(Codec& c, uint32_t at)
{
    c.Aid("statesAsset", at + 0x98);
    c.Aid("hitReactionsAsset", at + 0x9C);
    c.Text("startStateName", at + 0xA0, 0x40);
    c.Text("airStartStateName", at + 0xE0, 0x40);
    c.Text("waterStartStateName", at + 0x120, 0x40);
    c.F32("scaleVariation", at + 0x160);
    c.F32("height", at + 0x164);
    c.F32("radius", at + 0x168);
    c.F32("reachPastRadius", at + 0x16C);
    c.F32("effectRadiusScale", at + 0x170);
    c.F32("unk174", at + 0x174);
    c.F32("unk178", at + 0x178);
    c.I32("targetFlags", at + 0x17C);
    c.U8("hasTargetBox", at + 0x180);
    c.U8("sizeKind", at + 0x181);
    c.U8("physicsKind", at + 0x182);
    c.U8("unk183", at + 0x183);
    c.Text("fxObjectType", at + 0x184, 0x40);
    c.U32("entity", at + 0x1C4);
    c.I32("unk1C8", at + 0x1C8);
    c.I32("unk1CC", at + 0x1CC);
    c.F32("counterHoldTime", at + 0x1D4);
    c.I32("checksDeepWater", at + 0x1D8);
    c.F32("deepWaterDepth", at + 0x1DC);
    c.F32("floatDepth", at + 0x1E0);
    c.Aid("eventParticles", at + 0x1E4);
    c.Aid("underwaterEventParticles", at + 0x1E8);
    c.Aid("dizzyEffectTexture", at + 0x1EC);
    c.F32("springStrength", at + 0x1F0);
    c.F32("turnStrength", at + 0x1F4);
    c.F32("turnDamping", at + 0x1F8);
    c.F32s("avoidanceSettings", at + 0x1FC, 11);
    c.I32("hasSphere", at + 0x228);
    c.F32s("sphereCentre", at + 0x22C, 3);
    c.F32("sphereRadius", at + 0x238);
    c.List("unk240", at + 0x240, 6, 0x0C, VisitActorBodyLimit);
    c.I32("spinAxis", at + 0x290);
    c.I16("spinBone", at + 0x294);
    c.F32("spinsPerSecond", at + 0x298);
}

void VisitBanjoactorBody(Codec& c, uint32_t at)
{
    VisitActorBody(c, at);
    c.I32("hidingModelValue", at + 0x29C);
    c.I32("secondHidingModelValue", at + 0x2A0);
    c.Text("startAnimName", at + 0x2A4, 0x40);
    c.Text("waterStartAnimName", at + 0x2E4, 0x40);
    c.Text("holdAnimName", at + 0x324, 0x40);
    c.Text("endAnimName", at + 0x364, 0x40);
    c.Text("waterEndAnimName", at + 0x3A4, 0x40);
    c.I32("leapsWithoutTurning", at + 0x3E4);
    c.I32("canBeSuckedUp", at + 0x3E8);
    c.Aid("rideAsset", at + 0x3EC);
}

void VisitBodyHuman(Codec& c, uint32_t at)
{
    VisitBanjoactorBody(c, at);
    c.F32("stepHeight", at + 0x3F0);
    c.F32("mass", at + 0x3F4);
    c.F32("maxPushForce", at + 0x3F8);
    c.F32("maxSlopeDegrees", at + 0x3FC);
    c.F32("pushDecay", at + 0x400);
    c.I32("forcesStepAssist", at + 0x404);
}

void VisitActorMind(Codec& c, uint32_t at)
{
    c.Aid("actionsAsset", at + 0x98);
    c.F32("unk9C", at + 0x9C);
    c.F32("unkA0", at + 0xA0);
    c.U32("entity", at + 0xA4);
}

void VisitMindHuman(Codec& c, uint32_t at)
{
    VisitActorMind(c, at);
    c.F32("unkA8", at + 0xA8);
    c.F32("unkAC", at + 0xAC);
}

// The game never reads unkB0.
void VisitMindPlayer(Codec& c, uint32_t at)
{
    VisitActorMind(c, at);
    c.I32("cameraMode", at + 0xA8);
    c.Aid("cameraSettings", at + 0xAC);
    c.F32("unkB0", at + 0xB0);
    c.Text("enterIndicatorName", at + 0xB4, 0x40);
    c.Text("editIndicatorName", at + 0xF4, 0x40);
    c.Text("attachIndicatorName", at + 0x134, 0x40);
    c.Text("climbPoleIndicatorName", at + 0x174, 0x40);
    c.Record("editorParams", at + 0x1B4, VisitParamsEditor);
    c.Aid("firstEditDialog", at + 0x1E4);
    c.Aid("firstRepairDialog", at + 0x1E8);
    c.Aid("changeRefusedDialog", at + 0x1EC);
}

void VisitActorMove(Codec& c, uint32_t at)
{
    c.U32("body", at + 0x98);
}

void VisitMoveSpecOSpy(Codec& c, uint32_t at)
{
    VisitActorMove(c, at);
    c.Aid("settingsAsset", at + 0x9C);
    c.U32("unkA0", at + 0xA0);
    c.F32("fullThrottleAngle", at + 0xA4);
    c.F32("noThrottleAngle", at + 0xA8);
    c.F32("fullBrakeAngle", at + 0xAC);
    c.F32("noBrakeAngle", at + 0xB0);
}

void VisitMoveXZGravityEx(Codec& c, uint32_t at)
{
    VisitActorMove(c, at);
    c.I32("noGravityOnGround", at + 0xA4);
    c.I32("controlsVertical", at + 0xA8);
}

constexpr ObjParamsClass kActorClasses[] = {
    {"objDefId_banjoactor", 0x27C, VisitBanjoactor},
    {"objDefId_banjoactorBody", 0x3F0, VisitBanjoactorBody},
    {"objDefId_entityBodyHuman", 0x408, VisitBodyHuman},
    {"objDefId_entityMindHuman", 0xB4, VisitMindHuman},
    {"objDefId_entityMindPlayer", 0x1F0, VisitMindPlayer},
    {"objDefId_entityMoveActuatorXYZnoG", 0x9C, VisitActorMove},
    {"objDefId_entityMoveKnockDown", 0x9C, VisitActorMove},
    {"objDefId_entityMoveSpecOSpy", 0xB4, VisitMoveSpecOSpy},
    {"objDefId_entityMoveXYZnoG", 0x9C, VisitActorMove},
    {"objDefId_entityMoveXZGravityEx", 0xAC, VisitMoveXZGravityEx},
};
} // namespace

std::span<const ObjParamsClass> ActorParamsClasses()
{
    return kActorClasses;
}
} // namespace assets
