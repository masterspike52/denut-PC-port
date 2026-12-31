#include "assets/types/misc.h"

// The world's, its characters' and its camera's misc assets: the game struct is named by each visitor.
namespace assets
{
namespace
{
constexpr uint32_t kWorldName = 0x40;
constexpr uint32_t kIndicatorHeader = 0x38;
constexpr uint32_t kIndicatorSize = 0x68;

constexpr uint32_t kActsEnd = 0;
constexpr uint32_t kActsAct = 1;
constexpr uint32_t kActsChallenge = 2;
constexpr uint32_t kActsExtra = 3;

constexpr uint32_t kCreditsEnd = 0;
constexpr uint32_t kCreditsTwoNames = 4;
constexpr uint32_t kCreditsThreeNames = 5;
constexpr uint32_t kCreditsDialog = 6;
constexpr uint32_t kCreditsGap = 8;
constexpr uint32_t kCreditsKey = 0x1E;

// ActsRecord of game/world_challenges.cpp, past its type and size
void VisitActsRecord(Codec& c, uint32_t type, uint32_t at)
{
    if (type == kActsAct)
        c.U32("id", at + 8);
    else if (type == kActsChallenge || type == kActsExtra)
    {
        c.Aid("id", at + 8);
        c.Aid("id2", at + 0xC);
    }
    else if (type != kActsEnd)
        c.Fail("an act record of no known type");
}

// EntitySceneControlBanjoXCredits::Record of game/scene_control_credits.h, past its kind and size
void VisitCreditsRecord(Codec& c, uint32_t kind, uint32_t at)
{
    if (kind == kCreditsDialog)
        c.Aid("dialog", at + 8);
    else if (kind > kCreditsDialog && kind <= kCreditsGap)
        c.F32("value", at + 8);
    else if (kind > kCreditsGap)
        c.Fail("a credits record of no known kind");
    else if (kind != kCreditsEnd)
    {
        c.Text("key", at + 8, kCreditsKey);
        if (kind == kCreditsTwoNames || kind == kCreditsThreeNames)
            c.Text("key2", at + 8 + kCreditsKey, kCreditsKey);
        if (kind == kCreditsThreeNames)
            c.Text("key3", at + 8 + 2 * kCreditsKey, kCreditsKey);
    }
}

// ChallengeAutobeginEntry of game/game_callback3.h
void VisitAutobeginEntry(Codec& c, uint32_t at)
{
    c.Aid("challenge", at);
    c.Aid("scene", at + 4);
    c.Aid("unk08", at + 8);
}

// GruntyComment of game/entity_strategy_grunty.cpp
void VisitGruntyComment(Codec& c, uint32_t at)
{
    c.U32("progressFlag", at);
    c.Aid("dialog", at + 4);
    c.I32("marksAsSaid", at + 8);
}

// CharacterInfoMapping of game/common_shop.cpp
void VisitCharacter(Codec& c, uint32_t at)
{
    c.Text("characterId", at, kWorldName);
    c.Text("objectTypeName", at + 0x40, kWorldName);
    c.Aid("dialogActor", at + 0x80);
}

// HudIndicatorDef of game/hud_indicators.h
void VisitIndicator(Codec& c, uint32_t at)
{
    c.Text("typeName", at, kWorldName);
    c.Aid("iconTexture", at + 0x40);
    c.Aid("arrowTexture", at + 0x44);
    c.Aid("mapIconTexture", at + 0x48);
    c.U32("unk4C", at + 0x4C);
    c.U32("needsSpecOSpy", at + 0x50);
    c.I32("hasHologram", at + 0x54);
    c.F32("arrowRange", at + 0x58);
    c.F32("iconRange", at + 0x5C);
    c.I32("hologramRangeIndex", at + 0x60);
    c.I32("showsHealth", at + 0x64);
}

// The Entry of TimeOfDaySettings_PickScene in game/garage_block_sets.cpp; nothing reads unk08 and unk0C.
void VisitTimeOfDay(Codec& c, uint32_t at)
{
    c.Aid("asset", at);
    c.F32("weight", at + 4);
    c.I32("unk08", at + 8);
    c.F32("unk0C", at + 0xC);
    c.Text("flagName", at + 0x10, kWorldName);
}

// MeshMaterialPhysics of game/vehicle_physics.h
void VisitFrictionRow(Codec& c, uint32_t at)
{
    c.F32("friction", at);
    c.F32("restitution", at + 4);
}

// SurfaceEffect of game/collision_effects.cpp
void VisitSurfaceEffect(Codec& c, uint32_t at)
{
    c.I32("priority", at);
    c.Aid("impactEffect", at + 4);
    c.Aid("strongImpactEffect", at + 8);
    c.Aid("scrapeEffect", at + 0xC);
    c.Aid("fastScrapeEffect", at + 0x10);
    c.Aid("unk14", at + 0x14);
}

// PlayerCameraModeEntry of game/player_camera.h
void VisitCameraMode(Codec& c, uint32_t at)
{
    c.Text("name", at, 0x20);
    c.Aid("paramsId", at + 0x20);
}

// PlayerCameraDistance of game/player_camera.h
void VisitCameraDistance(Codec& c, uint32_t at)
{
    c.I32("id", at);
    c.F32("distance", at + 4);
    c.F32("pitch", at + 8);
    c.F32("viewPitch", at + 0xC);
}

// A row of "stat_sheet": its name, then Entity_GetStat's stats from 1 on.
void VisitStatRow(Codec& c, uint32_t at)
{
    c.Text("name", at, kWorldName);
    c.F32s("stats", at + 0x40, 32);
}

// Remarks on scripts. No asset names these lists, no code asks for them, and they read as testers' notes.
void VisitScriptNote(Codec& c, uint32_t at)
{
    c.Aid("unk00", at);
    c.I32("unk04", at + 4);
    c.I32("unk08", at + 8);
    c.I32("unk0C", at + 0xC);
    c.Text("unk10", at + 0x10, 0x40);
    c.I32("unk50", at + 0x50);
    c.Text("unk54", at + 0x54, 0x44);
}
} // namespace

// Chained by size up to a type 0.
void VisitActs(Codec& c, uint32_t at)
{
    c.BeginList("records");
    uint32_t type = kActsAct;
    while (c.Ok() && type != kActsEnd)
    {
        c.BeginItem();
        type = c.U32("type", at);
        const uint32_t size = c.U32("size", at + 4);
        if (size < 8 || at + size > c.Size())
            c.Fail("an act record of a wrong size");
        VisitActsRecord(c, type, at);
        c.EndItem();
        at += size;
    }
    c.EndList();
}

// Chained by size up to a kind 0.
void VisitCredits(Codec& c, uint32_t at)
{
    c.BeginList("records");
    uint32_t kind = kCreditsDialog;
    while (c.Ok() && kind != kCreditsEnd)
    {
        c.BeginItem();
        kind = c.U32("kind", at);
        const uint32_t size = c.U32("size", at + 4);
        if (size < 8 || at + size > c.Size())
            c.Fail("a credits record of a wrong size");
        VisitCreditsRecord(c, kind, at);
        c.EndItem();
        at += size;
    }
    c.EndList();
}

void VisitAutobegin(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0xC, VisitAutobeginEntry);
}

void VisitGruntyComments(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0xC, VisitGruntyComment);
}

void VisitCharacters(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x84, VisitCharacter);
}

// IndicatorsAsset of game/hud_indicators.cpp and its list, which the empty name after it ends.
void VisitIndicators(Codec& c, uint32_t at)
{
    if (c.Size() < kIndicatorHeader + kWorldName || (c.Size() - kIndicatorHeader - kWorldName) % kIndicatorSize != 0)
    {
        c.Fail("not a header, whole indicators and an empty name");
        return;
    }
    c.Aid("arrowShader", at);
    c.Aids("unk04", at + 4, 2);
    c.Aid("defaultArrowTexture", at + 0xC);
    c.Aid("unk10", at + 0x10);
    c.F32s("sizesAndRanges", at + 0x14, 9);
    c.List("records", at + kIndicatorHeader, (c.Size() - kIndicatorHeader - kWorldName) / kIndicatorSize,
           kIndicatorSize, VisitIndicator);
}

void VisitTimesOfDay(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x50, VisitTimeOfDay);
}

// HavokParamsAsset of game/physics_world.cpp
void VisitHavokParams(Codec& c, uint32_t at)
{
    c.I32("solverType", at);
    c.F32("gravityY", at + 4);
    c.F32("collisionTolerance", at + 8);
    c.F32("maxLinearVelocity", at + 0xC);
    c.F32("minStepTime", at + 0x10);
    c.F32("toiCollisionResponseRotateNormal", at + 0x14);
    c.F32("castTolerance", at + 0x18);
    c.I32("castMaxIterations", at + 0x1C);
    c.I32("enableSimulationIslands", at + 0x20);
    c.I32("enableDeactivation", at + 0x24);
    c.I32("processActionsInSingleThread", at + 0x28);
    c.I32("shouldActivateOnTransformChange", at + 0x2C);
    c.I32("unk30", at + 0x30);
    c.I32("minDesiredIslandSize", at + 0x34);
}

// ImpactEffectSettings of game/worlds.h
void VisitPhysicsEffects(Codec& c, uint32_t at)
{
    c.F32("minImpactImpulse", at);
    c.F32("strongImpactImpulse", at + 4);
    c.F32("longestImpactImpulse", at + 8);
    c.F32("minImpactTime", at + 0xC);
    c.F32("maxImpactTime", at + 0x10);
    c.F32("minScrapeSpeed", at + 0x14);
    c.F32("fastScrapeSpeed", at + 0x18);
    c.F32("scrapeDelay", at + 0x1C);
    c.F32("sameScrapeDistance", at + 0x20);
    c.F32("impactSpacing", at + 0x24);
    c.Aid("waterSplashId", at + 0x28);
    c.Aid("strongSplashId", at + 0x2C);
    c.Aid("weakSplashId", at + 0x30);
    c.Aid("secondStrongSplashId", at + 0x34);
    c.Aid("secondWeakSplashId", at + 0x38);
}

void VisitFriction(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 8, VisitFrictionRow);
}

void VisitSurfaceEffects(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x18, VisitSurfaceEffect);
}

// PlayerCameraSettings of game/player_camera.h
void VisitCameraSettings(Codec& c, uint32_t at)
{
    c.Aid("modeTableId", at);
    c.Aid("distanceTableId", at + 4);
    c.F32("probeRadius", at + 8);
    c.U8("controlKind", at + 0xC);
    c.F32("splitScreenScale", at + 0x10);
    c.F32("smallTargetSize", at + 0x14);
    c.F32("largeTargetSize", at + 0x18);
    c.F32("smallTargetScale", at + 0x1C);
    c.F32("largeTargetScale", at + 0x20);
    c.U32s("cues", at + 0x24, 6);
}

void VisitCameraModes(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x24, VisitCameraMode);
}

void VisitCameraDistances(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x10, VisitCameraDistance);
}

// MindFlock of game/entity_mind_flight.h
void VisitFlock(Codec& c, uint32_t at)
{
    c.I32("groupKind", at);
    c.F32("lookAngle", at + 4);
    c.F32("viewAngle", at + 8);
    c.F32("avoidDistance", at + 0xC);
    c.F32("avoidStrength", at + 0x10);
    c.F32("cohesionWeight", at + 0x14);
    c.F32("leaderCentreStrength", at + 0x18);
    c.F32("alignmentWeight", at + 0x1C);
    c.F32("followStrength", at + 0x20);
    c.F32("containmentWeight", at + 0x24);
    c.F32("speedWhenFaster", at + 0x28);
    c.F32("speedWhenSlower", at + 0x2C);
}

// StickSteering of game/state_common.h
void VisitSteering(Codec& c, uint32_t at)
{
    c.F32("turnAngle", at);
    c.F32("leanAngle", at + 4);
    c.F32s("turnRecord", at + 8, 3);
    c.F32("unk14", at + 0x14);
    c.F32("pitchAngle", at + 0x18);
    c.F32("pitchMinStep", at + 0x1C);
    c.F32("slowPitchStep", at + 0x20);
    c.F32("fastPitchStep", at + 0x24);
    c.F32("slowSpeed", at + 0x28);
    c.F32("fastSpeed", at + 0x2C);
    c.F32("pitchGain", at + 0x30);
    c.U32("boostButtons", at + 0x34);
}

void VisitStatSheet(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0xC0, VisitStatRow);
}

void VisitScriptNotes(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x98, VisitScriptNote);
}
} // namespace assets
