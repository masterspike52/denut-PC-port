#include "assets/types/objparams.h"

// The props classes: PropsParams in game/props.h, what follows it in game/props_*.h, and the buggies' in
// game/avatar_buggy.h.
namespace assets
{
namespace
{
void VisitProps(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.U8("preventsCarrying", at + 0x1C0);
    c.U8("liesDownInContainer", at + 0x1C1);
    c.U8("canBeSuckedUp", at + 0x1C2);
    c.U8("hasTargetBox", at + 0x1C7);
    c.I32("targetBoxFlags", at + 0x1C8);
    c.I32("allegiance", at + 0x1CC);
    c.U8("takesDamage", at + 0x1D0);
    c.U8("unk1D1", at + 0x1D1);
    c.U8("reddensWhenDamaged", at + 0x1D2);
    c.U8("unk1D3", at + 0x1D3);
    c.U8("startsAttached", at + 0x1D4);
    c.U8("impulseDetaches", at + 0x1D5);
    c.U8("damageDetaches", at + 0x1D6);
    c.U8("totalDamageDetaches", at + 0x1D7);
    c.F32("detachImpulse", at + 0x1D8);
    c.F32("detachDamage", at + 0x1DC);
    c.F32("detachTotalDamage", at + 0x1E0);
    c.F32("totalDamageDecay", at + 0x1E4);
    c.F32("minDamage", at + 0x1E8);
    c.F32("strength", at + 0x1EC);
    c.Text("damageColumnName", at + 0x1F0, 0x40);
    c.Text("destroyingRowName", at + 0x230, 0x40);
    c.F32("destroyedStayTime", at + 0x270);
    c.U8("leftObjectCount", at + 0x274);
    c.U8("leftObjectKind", at + 0x275);
    c.U8("leftBlockGroup", at + 0x276);
    c.U8("unk277", at + 0x277);
    c.Aid("leftObjectAsset", at + 0x278);
    c.Aid("leftObjectExtraAsset", at + 0x27C);
    c.F32s("drag", at + 0x280, 3);
    c.U32("ownPointTag", at + 0x28C);
    c.U32("attachTag", at + 0x290);
    c.F32("attachDistance", at + 0x294);
    c.F32("lifetime", at + 0x298);
    c.U8("setsModelValues", at + 0x2A0);
    c.U8("firstModelValueSlot", at + 0x2A1);
    c.U8("firstModelValue", at + 0x2A2);
    c.U8("secondModelValueSlot", at + 0x2A3);
    c.U8("secondModelValue", at + 0x2A4);
    c.U8("locatorChallengeKind", at + 0x2A5);
    c.U32("locatorChallengeBits", at + 0x2A8);
}

void VisitClankerEye(Codec& c, uint32_t at)
{
    VisitProps(c, at);
    c.Aid("defeatedDialog", at + 0x2AC);
    c.Aid("targetGoneDialog", at + 0x2B0);
    c.Aid("hitDialog", at + 0x2B4);
    c.Aid("targetSeenDialog", at + 0x2B8);
    c.Text("watchedTypeName", at + 0x2BC, 0x40);
    c.F32("minQuietTime", at + 0x2FC);
    c.F32("maxQuietTime", at + 0x300);
    c.F32("minHitDamage", at + 0x304);
}

void VisitSecurityCamera(Codec& c, uint32_t at)
{
    VisitProps(c, at);
    c.F32("unk2AC", at + 0x2AC);
    c.F32("unk2B0", at + 0x2B0);
    c.F32s("unk2B4", at + 0x2B4, 6);
    c.F32("unk2CC", at + 0x2CC);
    c.F32("turnOnBlinkTime", at + 0x2D0);
    c.F32("onBlinkTime", at + 0x2D4);
    c.Aid("buttonTexture", at + 0x2D8);
    c.F32("unk2DC", at + 0x2DC);
    c.F32("boltHeadWaitTime", at + 0x2E0);
    c.Aid("placedAsset", at + 0x2E4);
}

void VisitChristmasTreeLight(Codec& c, uint32_t at)
{
    VisitProps(c, at);
    c.F32("startOffset", at + 0x2AC);
    c.F32("runOnTime", at + 0x2B0);
    c.F32("minSpeed", at + 0x2B4);
    c.F32("maxSpeed", at + 0x2B8);
    c.F32("normalSpeed", at + 0x2BC);
}

void VisitPropsCollectable(Codec& c, uint32_t at)
{
    VisitProps(c, at);
    c.F32("collectDistance", at + 0x2AC);
    c.Text("collectorTypeName", at + 0x2B0, 0x40);
}

void VisitCPUChip(Codec& c, uint32_t at)
{
    VisitProps(c, at);
    c.F32("glitchImpulse", at + 0x2AC);
    c.I32("garblesSound", at + 0x2B0);
    c.I32("playsFirstEffect", at + 0x2B4);
    c.I32("playsSecondEffect", at + 0x2B8);
    c.F32("glitchTime", at + 0x2BC);
    c.Aid("secondEffectCue", at + 0x2C0);
    c.Aid("firstEffectCue", at + 0x2C4);
}

void VisitHover(Codec& c, uint32_t at)
{
    VisitProps(c, at);
    c.F32("fallImpulse", at + 0x2AC);
    c.F32("rockForce", at + 0x2B0);
    c.F32("rockOffset", at + 0x2B4);
    c.I32("hovers", at + 0x2BC);
}

// The game never reads unk2B4.
void VisitJiggy(Codec& c, uint32_t at)
{
    VisitProps(c, at);
    c.I32("timesOut", at + 0x2AC);
    c.U32("maker", at + 0x2B0);
    c.Aid("unk2B4", at + 0x2B4);
}

void VisitCookingEgg(Codec& c, uint32_t at)
{
    VisitProps(c, at);
    c.F32("waterCookTime", at + 0x2AC);
    c.F32("flamesCookTime", at + 0x2B0);
    c.F32("waterCoolTime", at + 0x2B4);
    c.F32("airCoolTime", at + 0x2B8);
    c.Text("unk2BC", at + 0x2BC, 0x40);
    c.U32("unk2FC", at + 0x2FC);
}

void VisitStatue(Codec& c, uint32_t at)
{
    VisitProps(c, at);
    c.F32("materialHeight", at + 0x2AC);
    c.Text("lowerMaterialName", at + 0x2B0, 0x40);
    c.Text("upperMaterialName", at + 0x2F0, 0x40);
}

// The game never reads unk2AC.
void VisitTarget(Codec& c, uint32_t at)
{
    VisitProps(c, at);
    c.I32("unk2AC", at + 0x2AC);
    c.F32s("spin", at + 0x2B0, 3);
    c.F32("showDistance", at + 0x2BC);
    c.F32("unk2C0", at + 0x2C0);
    c.U32("startsHidden", at + 0x2C4);
}

void VisitGerm(Codec& c, uint32_t at)
{
    VisitProps(c, at);
    c.I32("floats", at + 0x2AC);
    c.F32s("floatParams", at + 0x2B0, 4);
    c.F32("hitStrength", at + 0x2C0);
}

// The asset is 4 zero bytes longer than the class's params.
void VisitHoneyComb(Codec& c, uint32_t at)
{
    VisitProps(c, at);
    c.F32("spinSpeed", at + 0x2AC);
}

void VisitBuggy(Codec& c, uint32_t at)
{
    VisitProps(c, at);
    c.Aid("driverParams", at + 0x2AC);
    c.Aid("driverStrategy", at + 0x2B0);
    c.I32("killsThrownGruntbot", at + 0x2B4);
    c.F32("deathRoutineTime", at + 0x2B8);
    c.F32("throwDamageShare", at + 0x2BC);
    c.F32("throwImpulseScale", at + 0x2C0);
    c.F32("knockTime", at + 0x2C4);
    c.I32("canFire", at + 0x2C8);
    c.Aid("flightParams", at + 0x2CC);
    c.F32("centreOfMassDrop", at + 0x2D0);
    c.F32("flyingUprightStrength", at + 0x2D4);
    c.F32("uprightStrength", at + 0x2D8);
    c.Aid("projectileParams", at + 0x2DC);
    c.F32("fireRange", at + 0x2E0);
    c.I32("burstShotCount", at + 0x2E4);
    c.F32("shotInterval", at + 0x2E8);
    c.F32("burstInterval", at + 0x2EC);
    c.F32("aimAngle", at + 0x2F0);
    c.F32("unk2F4", at + 0x2F4);
    c.I32("breaksUpWhenStuck", at + 0x2F8);
    c.F32("stuckRadius", at + 0x2FC);
    c.F32("stuckTime", at + 0x300);
    c.Aid("groundEffectAssets", at + 0x304);
}

// Also the plane's.
void VisitBuggyBoat(Codec& c, uint32_t at)
{
    VisitBuggy(c, at);
    c.Record("engineSoundRecord", at + 0x308, VisitParamsSound);
    c.Record("engineStopSoundRecord", at + 0x348, VisitParamsSound);
}

void VisitBuggyCar(Codec& c, uint32_t at)
{
    VisitBuggy(c, at);
    c.F32s("hoverSettings", at + 0x308, 4);
    c.Record("engineSoundRecord", at + 0x318, VisitParamsSound);
    c.Record("engineStopSoundRecord", at + 0x358, VisitParamsSound);
}

void VisitBuggyPolice(Codec& c, uint32_t at)
{
    VisitBuggy(c, at);
    c.F32s("hoverAndCrimeSettings", at + 0x308, 5);
    c.Record("engineSoundRecord", at + 0x31C, VisitParamsSound);
}

// The info point's parent is avatar, but its init step reads its params with the props' (0x8236FC30).
constexpr ObjParamsClass kPropsClasses[] = {
    {"objDefId_entityAvatarBanjolandChristmasTreeLight", 0x2C0, VisitChristmasTreeLight},
    {"objDefId_entityAvatarBanjolandInfoPoint", 0x2AC, VisitProps},
    {"objDefId_entityAvatarBuggyBoat", 0x388, VisitBuggyBoat},
    {"objDefId_entityAvatarBuggyCar", 0x398, VisitBuggyCar},
    {"objDefId_entityAvatarBuggyPlane", 0x388, VisitBuggyBoat},
    {"objDefId_entityAvatarBuggyPolice", 0x35C, VisitBuggyPolice},
    {"objDefId_entityAvatarSpiralMountainHoneyComb", 0x2B0, VisitHoneyComb},
    {"objDefId_entityPropsBanjolandClankerEye", 0x308, VisitClankerEye},
    {"objDefId_entityPropsBanjolandSecurityCamera", 0x2E8, VisitSecurityCamera},
    {"objDefId_entityPropsCPUChip", 0x2C8, VisitCPUChip},
    {"objDefId_entityPropsCollectable", 0x2F0, VisitPropsCollectable},
    {"objDefId_entityPropsHover", 0x2C0, VisitHover},
    {"objDefId_entityPropsJiggy", 0x2B8, VisitJiggy},
    {"objDefId_entityPropsNuttyAcresCookingEgg", 0x300, VisitCookingEgg},
    {"objDefId_entityPropsNuttyAcresStatue", 0x330, VisitStatue},
    {"objDefId_entityPropsRespawner", 0x2AC, VisitProps},
    {"objDefId_entityPropsTarget", 0x2C8, VisitTarget},
    {"objDefId_entityPropsTerroriumGerm", 0x2C4, VisitGerm},
    {"objDefId_entityPropsTestTrackHurdle", 0x1C0, VisitAvatarParams}, // an avatar, for all its name
    {"objDefId_props", 0x2AC, VisitProps},
};
} // namespace

std::span<const ObjParamsClass> PropsParamsClasses()
{
    return kPropsClasses;
}
} // namespace assets
