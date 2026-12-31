#include "assets/types/objparams.h"

// Vehicle blocks: VehicleBlockParams in game/vehicle_block_class.h, and what follows it in game/vehicle_block_*.h.
namespace assets
{
namespace
{
void VisitBlockState(Codec& c, uint32_t at)
{
    c.Aid("animation", at);
    c.Aid("heldAsset", at + 0x04);
}

// The garage reads the same assets, as GarageBlockAsset. The game never reads unkE0 and unk128.
void VisitBlock(Codec& c, uint32_t at)
{
    c.U32("kind", at + 0x98);
    c.I32("placeKind", at + 0x9C);
    c.Text("textKey", at + 0xA0, 0x40);
    c.Text("unkE0", at + 0xE0, 0x40);
    c.Aid("hintDialog", at + 0x120);
    c.Aid("modelAsset", at + 0x124);
    c.Aid("unk128", at + 0x128);
    c.Aid("cellsAsset", at + 0x12C);
    c.Text("paintColourName", at + 0x130, 0x20);
    c.Text("seenFlagName", at + 0x150, 0x40);
    c.F32("mass", at + 0x190);
    c.F32("health", at + 0x194);
    c.F32("fuel", at + 0x198);
    c.I32s("propertyLevels", at + 0x19C, 9);
    c.List("stateAnimations", at + 0x1C0, 10, 0x08, VisitBlockState);
    c.I32("mirrorTurnX", at + 0x210);
    c.I32("mirrorTurnY", at + 0x214);
    c.I32("mirrorTurnZ", at + 0x218);
    c.I32("ignoresTurn", at + 0x21C);
    c.I32("hasFixedUnderwaterWeight", at + 0x220);
    c.I32("leavesCellFree", at + 0x224);
    c.Text("className", at + 0x228, 0x40);
    c.Text("sub1Name", at + 0x268, 0x40);
    c.Text("sub2Name", at + 0x2A8, 0x40);
    c.Text("collisionSoundName", at + 0x2E8, 0x40);
    c.Text("damageTypeName", at + 0x328, 0x40);
    c.Text("damageColumnName", at + 0x368, 0x40);
    c.U32("firstButton", at + 0x3AC);
    c.U32("secondButton", at + 0x3B0);
    c.I32("noButtonsOnline", at + 0x3B4);
    c.Aid("icon", at + 0x3B8);
    c.U32("blockBits", at + 0x3BC);
}

// The first 0x48 bytes of VehicleThrusterEntry in game/worlds.h, which the block copies whole.
void VisitWingEntry(Codec& c, uint32_t at)
{
    c.I32("canSteer", at);
    c.F32s("surfaceValues", at + 0x04, 5);
    c.F32("topSpeed", at + 0x18);
    c.F32s("forceShares", at + 0x1C, 3);
    c.F32("thrustShare", at + 0x28);
    c.F32("strength", at + 0x2C);
    c.F32s("position", at + 0x30, 3);
    c.F32s("direction", at + 0x3C, 3);
}

// The first 0x40 bytes of VehicleSurfaceEntry in game/worlds.h, likewise.
void VisitSurfaceEntry(Codec& c, uint32_t at)
{
    c.U32("flags", at);
    c.F32s("surfaceValues", at + 0x04, 5);
    c.F32("liftArea", at + 0x18);
    c.F32s("position", at + 0x1C, 3);
    c.F32s("along", at + 0x28, 3);
    c.F32s("across", at + 0x34, 3);
}

// VehicleEngineEntry in game/worlds.h.
void VisitEngineEntry(Codec& c, uint32_t at)
{
    c.F32s("engineValues", at, 10);
    c.F32("downshiftRpm", at + 0x28);
    c.F32("upshiftRpm", at + 0x2C);
    c.F32("clutchDelay", at + 0x30);
    c.F32("reverseGearRatio", at + 0x34);
    c.F32("topSpeed", at + 0x38);
    c.I32("gearCount", at + 0x3C);
}

// VehicleWheelEntry in game/worlds.h from its flags to its steerRates, by those names.
void VisitWheelEntry(Codec& c, uint32_t at)
{
    c.U32("flags", at);
    c.U32("automaticFlags", at + 0x04);
    c.F32("radius", at + 0x08);
    c.F32("width", at + 0x0C);
    c.F32("maxFriction", at + 0x10);
    c.F32("maxContactAcceleration", at + 0x14);
    c.F32("forceFeedbackScale", at + 0x18);
    c.U32("unk7C", at + 0x1C);
    c.I32("quadKind", at + 0x20);
    c.Aids("quadAssetIds", at + 0x24, 5);
    c.F32("baseFriction", at + 0x38);
    c.F32("viscosityFriction", at + 0x3C);
    c.F32("suspensionLength", at + 0x40);
    c.F32("springStrength", at + 0x44);
    c.F32("compressionDamping", at + 0x48);
    c.F32("relaxationDamping", at + 0x4C);
    c.F32s("steerAngles", at + 0x50, 5);
    c.F32s("steerSpeeds", at + 0x64, 5);
    c.F32s("steerRates", at + 0x78, 5);
}

void VisitBlockAccessory(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.I32("spins", at + 0x3C0);
    c.I32("swings", at + 0x3C4);
    c.I32("bothSwing", at + 0x3C8);
    c.I32("animatesBySpeed", at + 0x3CC);
    c.Record("sound", at + 0x3D0, VisitParamsSound);
    c.I32("drivenModelValue", at + 0x410);
    c.I32("secondDrivenModelValue", at + 0x414);
}

// The game never reads unk3C0.
void VisitBlockAerial(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.Aid("unk3C0", at + 0x3C0);
    c.Record("sound", at + 0x3C4, VisitParamsSound);
}

void VisitBlockAircushion(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("fullLength", at + 0x3C0);
    c.F32("springStrength", at + 0x3C4);
    c.F32("unk3C8", at + 0x3C8);
    c.F32("springFriction", at + 0x3CC);
    c.F32("goDownTime", at + 0x3D0);
    c.F32("fillTime", at + 0x3D4);
    c.I32("onCompression", at + 0x3D8);
    c.I32("onExtension", at + 0x3DC);
    c.I32("unk3E0", at + 0x3E0);
}

// Also the fuel tank's.
void VisitBlockAmmo(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("startAmount", at + 0x3C0);
    c.F32("capacity", at + 0x3C4);
    c.F32("unk3C8", at + 0x3C8);
}

// The game never reads unk3C0.
void VisitBlockArmour(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("unk3C0", at + 0x3C0);
}

void VisitBlockBalloon(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("lift", at + 0x3C0);
    c.Record("wingEntry", at + 0x3C4, VisitWingEntry);
    c.List("sounds", at + 0x410, 4, 0x40, VisitParamsSound);
    c.F32("fillTime", at + 0x510);
    c.F32("emptyTime", at + 0x514);
}

void VisitBlockBlower(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("funnelStartRadius", at + 0x3C0);
    c.F32("pushStartRadius", at + 0x3C4);
    c.F32("endRadius", at + 0x3C8);
    c.F32("reach", at + 0x3CC);
    c.F32("suckPush", at + 0x3D0);
    c.F32("suckFadeTime", at + 0x3D4);
    c.F32("suckKindTime", at + 0x3D8);
    c.Record("suckSound", at + 0x3DC, VisitParamsSound);
    c.Record("suckEndSound", at + 0x41C, VisitParamsSound);
    c.I32("suckPushKind", at + 0x45C);
    c.F32("suckDirectShare", at + 0x460);
    c.F32("blowPush", at + 0x464);
    c.F32("blowFadeTime", at + 0x468);
    c.F32("blowKindTime", at + 0x46C);
    c.Record("blowSound", at + 0x470, VisitParamsSound);
    c.Record("blowEndSound", at + 0x4B0, VisitParamsSound);
    c.I32("blowPushKind", at + 0x4F0);
    c.F32("recoil", at + 0x4F4);
    c.F32("fanRpm", at + 0x4F8);
    c.F32("fanSpinUpTime", at + 0x4FC);
    c.F32("fanSpinDownTime", at + 0x500);
}

// The game never reads unk5C0.
void VisitBlockBootInABox(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("fullLength", at + 0x3C0);
    c.F32("strength", at + 0x3C4);
    c.F32("damping", at + 0x3C8);
    c.F32("goInTime", at + 0x3CC);
    c.F32("goOutTime", at + 0x3D0);
    c.F32("outTime", at + 0x3D4);
    c.F32("inTime", at + 0x3D8);
    c.I32("onCompression", at + 0x3DC);
    c.I32("onExtension", at + 0x3E0);
    c.Record("outSound", at + 0x3E4, VisitParamsSound);
    c.Record("hitSound", at + 0x424, VisitParamsSound);
    c.Record("backSound", at + 0x464, VisitParamsSound);
    c.Record("retractSound", at + 0x4A4, VisitParamsSound);
    c.Record("worldSwingSound", at + 0x4E4, VisitParamsSound);
    c.Record("objectSwingSound", at + 0x524, VisitParamsSound);
    c.I32("hasDamageType", at + 0x564);
    c.Text("hitDamageTypeName", at + 0x568, 0x40);
    c.I32("swings", at + 0x5A8);
    c.F32("objectSwingTime", at + 0x5AC);
    c.F32("worldSwingTime", at + 0x5B0);
    c.F32("missedSwingTime", at + 0x5B4);
    c.F32("swingFrequency", at + 0x5B8);
    c.F32("swingDistance", at + 0x5BC);
    c.F32s("unk5C0", at + 0x5C0, 3);
    c.F32s("direction", at + 0x5CC, 3);
    c.F32("startDelay", at + 0x5D8);
    c.F32("returnDelay", at + 0x5DC);
    c.F32("unk5E0", at + 0x5E0);
    c.F32("boneLead", at + 0x5E4);
    c.F32("radius", at + 0x5E8);
    c.F32("forceShare", at + 0x5EC);
    c.Aid("hitEffect", at + 0x5F0);
    c.Aid("hitRumble", at + 0x5F4);
}

// The game never reads unk3C0 and unk3DC.
void VisitBlockBuffer(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32s("unk3C0", at + 0x3C0, 3);
    c.F32("goInTime", at + 0x3CC);
    c.F32("goOutTime", at + 0x3D0);
    c.F32("outTime", at + 0x3D4);
    c.F32("inTime", at + 0x3D8);
    c.I32s("unk3DC", at + 0x3DC, 2);
    c.Record("outSound", at + 0x3E4, VisitParamsSound);
    c.Record("hitSound", at + 0x424, VisitParamsSound);
    c.Record("backSound", at + 0x464, VisitParamsSound);
    c.I32("hasDamageType", at + 0x4A4);
    c.Text("hitDamageTypeName", at + 0x4A8, 0x40);
    c.I32("swings", at + 0x4E8);
    c.F32("unk4EC", at + 0x4EC);
    c.F32("unk4F0", at + 0x4F0);
    c.F32("swingFrequency", at + 0x4F4);
    c.F32("swingDistance", at + 0x4F8);
    c.F32s("direction", at + 0x4FC, 3);
    c.I32("hasHatch", at + 0x508);
    c.F32("hatchOpenTime", at + 0x50C);
    c.F32("hatchCloseTime", at + 0x510);
    c.F32("hatchAngle", at + 0x514);
    c.I32("startsOut", at + 0x518);
    c.F32("unk51C", at + 0x51C);
    c.Aid("hitEffect", at + 0x520);
}

void VisitBlockChameleon(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("chargeTime", at + 0x3C0);
    c.Record("onSound", at + 0x3C4, VisitParamsSound);
    c.Record("offSound", at + 0x404, VisitParamsSound);
    c.Record("rechargeSound", at + 0x444, VisitParamsSound);
    c.List("lightOnSounds", at + 0x484, 5, 0x40, VisitParamsSound);
    c.List("lightOffSounds", at + 0x5C4, 5, 0x40, VisitParamsSound);
    c.F32("rechargeTime", at + 0x704);
}

// The game never reads unk3CC.
void VisitBlockContainer(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("innerWidth", at + 0x3C0);
    c.F32("innerHeight", at + 0x3C4);
    c.F32("innerDepth", at + 0x3C8);
    c.F32s("unk3CC", at + 0x3CC, 3);
    c.I32("keepsOneObject", at + 0x3D8);
    c.F32("leastKeptMass", at + 0x3DC);
    c.Aid("emptyEffectAsset", at + 0x3E0);
    c.F32("centrePush", at + 0x3E4);
    c.F32("floorPush", at + 0x3E8);
    c.F32("unk3EC", at + 0x3EC);
    c.F32("unk3F0", at + 0x3F0);
    c.F32("unk3F4", at + 0x3F4);
}

void VisitBlockDetacher(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.I32("pointModelValue", at + 0x3C0);
    c.F32("pushStrength", at + 0x3C4);
    c.Record("detachSound", at + 0x3C8, VisitParamsSound);
    c.Record("emptySound", at + 0x408, VisitParamsSound);
}

void VisitBlockEjectorSeat(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("minWait", at + 0x3C0);
    c.F32("maxWait", at + 0x3C4);
    c.F32("rechargeTime", at + 0x3C8);
    c.Record("waitSound", at + 0x3CC, VisitParamsSound);
    c.Record("ejectSound", at + 0x40C, VisitParamsSound);
    c.List("rechargeSounds", at + 0x44C, 3, 0x40, VisitParamsSound);
}

void VisitBlockEnergyShield(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("fullCharge", at + 0x3C0);
    c.Record("hitSound", at + 0x3C4, VisitParamsSound);
    c.F32("spinRate", at + 0x404);
    c.F32("spinUpTime", at + 0x408);
    c.F32("spinDownTime", at + 0x40C);
    c.I32("passesFlaggedDamage", at + 0x410);
}

void VisitBlockEngine(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("consumption", at + 0x3C0);
    c.Record("engineEntry", at + 0x3C4, VisitEngineEntry);
    c.List("sounds", at + 0x404, 2, 0x40, VisitParamsSound);
    c.I32("drivenModelValue", at + 0x484);
}

void VisitBlockGyroscope(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("rollStrength", at + 0x3C0);
    c.F32("pitchStrength", at + 0x3C4);
    c.I32("usesButton", at + 0x3C8);
    c.I32("worksWhileHeld", at + 0x3CC);
    c.Record("sound", at + 0x3D0, VisitParamsSound);
}

void VisitBlockHorn(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.Record("sound", at + 0x3C0, VisitParamsSound);
    c.F32("hearingRange", at + 0x400);
}

void VisitBlockJetEngine(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("consumption", at + 0x3C0);
    c.F32("fullThrust", at + 0x3C4);
    c.F32("waterThrustScale", at + 0x3C8);
    c.I32("runsWhere", at + 0x3CC);
    c.I32("pushesWithoutFlying", at + 0x3D0);
    c.I32("hasAdvancedSettings", at + 0x3D4);
    c.F32("unk3D8", at + 0x3D8);
    c.I32("hasSwitch", at + 0x3DC);
    c.Text("unk3E0", at + 0x3E0, 0x40);
    c.F32("slowestTurnTime", at + 0x420);
    c.F32("fastestTurnTime", at + 0x424);
    c.F32("throttleDownTime", at + 0x428);
    c.F32("throttleUpTime", at + 0x42C);
    c.F32("pitchUpSlowTime", at + 0x430);
    c.F32("pitchDownSpeedTime", at + 0x434);
    c.F32("bladeStopTime", at + 0x438);
    c.F32("unk43C", at + 0x43C);
    c.I32("unk440", at + 0x440);
    c.F32("propellerBlur", at + 0x444);
    c.Record("wingEntry", at + 0x448, VisitWingEntry);
    c.Record("startSound", at + 0x494, VisitParamsSound);
    c.Record("stopSound", at + 0x4D4, VisitParamsSound);
    c.Record("runningSound", at + 0x514, VisitParamsSound);
    c.Record("switchOnSound", at + 0x554, VisitParamsSound);
    c.Record("switchOffSound", at + 0x594, VisitParamsSound);
    c.I32("showsPushDirection", at + 0x5D4);
    c.F32("unfoldedModelValue", at + 0x5D8);
    c.Aid("groundEffects", at + 0x5DC);
    c.Aid("lowGroundEffects", at + 0x5E0);
    c.F32("unk5E4", at + 0x5E4);
    c.F32("unk5E8", at + 0x5E8);
}

void VisitBlockLiquidSquirter(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("minSquirtTime", at + 0x3C0);
    c.F32("tankTime", at + 0x3C4);
    c.F32("tankShowTime", at + 0x3C8);
    c.Aid("unk3CC", at + 0x3CC);
    c.Record("squirtSound", at + 0x3D0, VisitParamsSound);
    c.Record("fillSound", at + 0x410, VisitParamsSound);
    c.Record("landSound", at + 0x450, VisitParamsSound);
    c.Record("emptySound", at + 0x490, VisitParamsSound);
    c.F32("reach", at + 0x4D0);
    c.F32("hitRadius", at + 0x4D4);
}

void VisitBlockLogOlympicTorch(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.I32("startsLit", at + 0x3C0);
    c.F32("underWaterTime", at + 0x3C4);
    c.F32("liquidHitTime", at + 0x3C8);
    c.F32("hotContactTime", at + 0x3CC);
    c.F32("flameHitTime", at + 0x3D0);
    c.F32("selfChangeTime", at + 0x3D4);
    c.F32("selfRestoreTime", at + 0x3D8);
    c.F32("probeRadius", at + 0x3DC);
    c.Aid("flameCue", at + 0x3E0);
    c.Aid("steamCue", at + 0x3E4);
}

void VisitBlockRam(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.Text("onDamageTypeName", at + 0x3C0, 0x40);
    c.I32("usesSpeed", at + 0x400);
    c.F32("onSpeed", at + 0x404);
    c.F32("mostFastTime", at + 0x408);
    c.F32("unk40C", at + 0x40C);
    c.Record("offSound", at + 0x410, VisitParamsSound);
    c.Record("onSound", at + 0x450, VisitParamsSound);
    c.Aids("effects", at + 0x490, 6);
    c.F32("effectInterval", at + 0x4A8);
    c.I32("pushesAway", at + 0x4AC);
    c.F32("pushStrength", at + 0x4B0);
    c.F32("pushTilt", at + 0x4B4);
    c.F32("pushInterval", at + 0x4B8);
}

void VisitBlockReplenisher(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("refillShare", at + 0x3C0);
    c.F32("startBelowShare", at + 0x3C4);
    c.F32("unk3C8", at + 0x3C8);
    c.Record("sound", at + 0x3CC, VisitParamsSound);
}

void VisitBlockRobofix(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("mendInterval", at + 0x3C0);
    c.F32("mendShare", at + 0x3C4);
    c.F32("mendsBelow", at + 0x3C8);
    c.Aid("effect", at + 0x3CC);
    c.Record("sound", at + 0x3D0, VisitParamsSound);
}

void VisitBlockSail(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("fullPush", at + 0x3C0);
    c.Record("wingEntry", at + 0x3C4, VisitWingEntry);
    c.List("sounds", at + 0x410, 3, 0x40, VisitParamsSound);
}

void VisitBlockSeat(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.Aid("ejectCue", at + 0x3C0);
    c.F32("unk3C4", at + 0x3C4);
    c.F32("ejectSoundTime", at + 0x3C8);
    c.F32("unk3CC", at + 0x3CC);
    c.I32("keepsRiderFromDrowning", at + 0x3D0);
    c.I32("isPassengerSeat", at + 0x3D4);
    c.I32s("modelValues", at + 0x3D8, 8);
    c.I32("takenModelValue", at + 0x3F8);
    c.I32("secondTakenModelValue", at + 0x3FC);
    c.I32("emptyModelValue", at + 0x400);
    c.I32("secondEmptyModelValue", at + 0x404);
    c.Aid("leaveCue", at + 0x408);
    c.Aid("enterCue", at + 0x40C);
}

void VisitBlockSelfDestruct(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("countdownTime", at + 0x3C0);
    c.I32("pieceCount", at + 0x3C4);
    c.F32("endRadius", at + 0x3C8);
    c.F32("startRadius", at + 0x3CC);
    c.F32("explosionTime", at + 0x3D0);
    c.F32("startStrength", at + 0x3D4);
    c.F32("endStrength", at + 0x3D8);
    c.Text("explosionDamageTypeName", at + 0x3DC, 0x40);
    c.F32("startLightRate", at + 0x41C);
    c.F32("endLightRate", at + 0x420);
    c.List("sounds", at + 0x424, 5, 0x40, VisitParamsSound);
}

void VisitBlockSmokeSphere(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.Aid("effectAsset", at + 0x3C0);
    c.F32("effectTime", at + 0x3C4);
    c.F32("rechargeTime", at + 0x3C8);
    c.F32s("effectOffset", at + 0x3CC, 3);
    c.Record("smokeSound", at + 0x3D8, VisitParamsSound);
    c.Record("rechargeSound", at + 0x418, VisitParamsSound);
    c.Record("rechargedSound", at + 0x458, VisitParamsSound);
    c.F32("spinAcceleration", at + 0x498);
    c.F32("topSpinSpeed", at + 0x49C);
    c.F32("spinDeceleration", at + 0x4A0);
}

void VisitBlockSpecospy(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.Aid("flyerAsset", at + 0x3C0);
    c.Aid("cue", at + 0x3C4);
}

void VisitBlockSpoiler(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("unk3C0", at + 0x3C0);
}

void VisitBlockSpotlight(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.Record("onSound", at + 0x3C0, VisitParamsSound);
    c.Record("offSound", at + 0x400, VisitParamsSound);
    c.I32("isAlwaysOn", at + 0x440);
}

void VisitBlockSpring(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("fullLength", at + 0x3C0);
    c.F32("strength", at + 0x3C4);
    c.F32("damping", at + 0x3C8);
    c.F32("goInTime", at + 0x3CC);
    c.F32("goOutTime", at + 0x3D0);
    c.F32("outTime", at + 0x3D4);
    c.F32("inTime", at + 0x3D8);
    c.F32("centreForceShare", at + 0x3DC);
    c.I32("onCompression", at + 0x3E0);
    c.I32("onExtension", at + 0x3E4);
    c.F32s("direction", at + 0x3E8, 3);
    c.Record("outSound", at + 0x3F4, VisitParamsSound);
    c.Record("hitSound", at + 0x434, VisitParamsSound);
    c.Record("backSound", at + 0x474, VisitParamsSound);
    c.Aid("hitEffect", at + 0x4B4);
    c.F32("startPush", at + 0x4B8);
    c.F32("endPush", at + 0x4BC);
    c.F32("pushTime", at + 0x4C0);
    c.F32s("pushScales", at + 0x4C4, 4);
    c.Aid("hitRumble", at + 0x4D4);
}

void VisitBlockStereo(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("messageInterval", at + 0x3C0);
    c.F32("unk3C4", at + 0x3C4);
    c.Aid("trackList", at + 0x3C8);
}

void VisitBlockStickyBall(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.F32("ropeLength", at + 0x3C0);
    c.F32("maxFrictionForce", at + 0x3C4);
    c.F32("motorForce", at + 0x3C8);
    c.F32("unk3CC", at + 0x3CC);
    c.Aid("ropeAsset", at + 0x3D0);
    c.Record("windInSound", at + 0x3D4, VisitParamsSound);
    c.Record("allInSound", at + 0x414, VisitParamsSound);
    c.Record("runOutSound", at + 0x454, VisitParamsSound);
    c.Record("allOutSound", at + 0x494, VisitParamsSound);
    c.Record("unk4D4", at + 0x4D4, VisitParamsSound);
    c.Record("fireSound", at + 0x514, VisitParamsSound);
    c.F32("onlineHoldTime", at + 0x554);
    c.F32("pulseStartTime", at + 0x558);
    c.F32("pulseSpeed", at + 0x55C);
    c.Aid("fireRumble", at + 0x560);
}

void VisitBlockTowbar(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.I32("magnetTurn", at + 0x3C0);
    c.F32("magnetReach", at + 0x3C4);
    c.F32("magnetRadius", at + 0x3C8);
    c.Record("joinedSound", at + 0x3CC, VisitParamsSound);
    c.Record("partSound", at + 0x40C, VisitParamsSound);
    c.Record("joinSound", at + 0x44C, VisitParamsSound);
}

void VisitBlockVacomatic(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.Text("takeInCallout", at + 0x3C0, 0x40);
    c.Text("blowOutCallout", at + 0x400, 0x40);
    c.Record("onSound", at + 0x440, VisitParamsSound);
    c.Record("secondOnSound", at + 0x480, VisitParamsSound);
    c.Record("blockedSound", at + 0x4C0, VisitParamsSound);
    c.Record("offSound", at + 0x500, VisitParamsSound);
    c.F32("blowOutSpeed", at + 0x540);
    c.F32("unk544", at + 0x544);
    c.F32s("pullBoxSize", at + 0x548, 3);
    c.F32s("takeInBoxSize", at + 0x554, 3);
    c.F32s("freeBoxSize", at + 0x560, 3);
    c.F32("freeBoxDistance", at + 0x56C);
    c.F32("holdTime", at + 0x570);
}

void VisitBlockWeapon(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.Aid("projectileAsset", at + 0x3C0);
    c.F32("recoil", at + 0x3C4);
    c.F32("minShotDelay", at + 0x3C8);
    c.F32("maxShotDelay", at + 0x3CC);
    c.F32("ammoPerShot", at + 0x3D0);
    c.I32("skipsPartList", at + 0x3D4);
    c.I32("disabledByEmp", at + 0x3D8);
    c.I32("findsTargets", at + 0x3DC);
    c.F32("targetRange", at + 0x3E0);
    c.I32("firesWhileHeld", at + 0x3E4);
    c.F32("maxBurstTime", at + 0x3E8);
    c.F32s("pitchOrigin", at + 0x3EC, 3);
    c.F32("minPitch", at + 0x3F8);
    c.F32("maxPitch", at + 0x3FC);
    c.F32("yawSpeed", at + 0x400);
    c.F32("pitchSpeed", at + 0x404);
    c.List("sounds", at + 0x408, 5, 0x40, VisitParamsSound);
    c.I32("weaponKind", at + 0x548);
    c.I32("spinsWhileFiring", at + 0x54C);
    c.F32("spinAcceleration", at + 0x550);
    c.F32("topSpinSpeed", at + 0x554);
    c.F32("spinDeceleration", at + 0x558);
    c.I32("spinsWithDriver", at + 0x55C);
    c.F32("drivenSpinAcceleration", at + 0x560);
    c.F32("drivenTopSpinSpeed", at + 0x564);
    c.F32("drivenSpinDeceleration", at + 0x568);
    c.F32("fireAnimationHoldTime", at + 0x56C);
    c.I32("bonesAim", at + 0x570);
    c.F32("shotHoldTime", at + 0x574);
    c.F32("aiAngle", at + 0x578);
    c.F32("aiRange", at + 0x57C);
    c.I32("firesAlongY", at + 0x580);
    c.I32("firesWhileFrozen", at + 0x584);
    c.I32("firesUnderWater", at + 0x588);
    c.I32("fitsFireAnimation", at + 0x58C);
    c.I32("aimsByCrosshair", at + 0x590);
    c.I32("keepsOwnState", at + 0x594);
    c.I32("opensToFire", at + 0x598);
    c.Aid("shotRumble", at + 0x59C);
}

void VisitBlockWeight(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.I32("weightKind", at + 0x3C0);
    c.F32("heldUpWeight", at + 0x3C4);
    c.List("sounds", at + 0x3C8, 2, 0x40, VisitParamsSound);
    c.I32("usesButton", at + 0x448);
}

void VisitBlockWheel(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.Record("wheelEntry", at + 0x3C0, VisitWheelEntry);
    c.Aid("landingCue", at + 0x44C);
    c.Aid("suspensionCue", at + 0x450);
    c.F32("suspensionVolumeScale", at + 0x454);
    c.F32("skidStartSlip", at + 0x458);
    c.F32("fullSkidSlip", at + 0x45C);
    c.F32("trackQuadCount", at + 0x460);
    c.U32s("modelValues", at + 0x464, 4);
    c.Aids("surfaceEffects", at + 0x474, 5);
    c.Aid("landingRumble", at + 0x488);
}

// WingHingeParams in game/wing_hinges.h.
void VisitWingHinge(Codec& c, uint32_t at)
{
    c.F32("bodyRadius", at);
    c.F32("bodyLength", at + 0x04);
    c.F32("foldedAngle", at + 0x08);
    c.F32("unfoldedAngle", at + 0x0C);
    c.F32("bodyMass", at + 0x10);
    c.F32("motorForce", at + 0x14);
    c.F32("maxBlockedTime", at + 0x18);
    c.F32s("hingeTimes", at + 0x1C, 3);
}

void VisitBlockWing(Codec& c, uint32_t at)
{
    VisitBlock(c, at);
    c.Record("surfaceEntry", at + 0x3C0, VisitSurfaceEntry);
    c.I32("folds", at + 0x404);
    c.Record("unfoldSound", at + 0x408, VisitParamsSound);
    c.Record("foldSound", at + 0x448, VisitParamsSound);
    c.Record("hingeParams", at + 0x488, VisitWingHinge);
    c.F32s("hingeRoot", at + 0x4B0, 3);
    c.I32("hingeTurn", at + 0x4BC);
    c.F32("unk4C0", at + 0x4C0);
}

constexpr ObjParamsClass kBlockClasses[] = {
    {"objDefId_vehicleBlock", 0x3C0, VisitBlock},
    {"objDefId_vehicleBlockAccessory", 0x418, VisitBlockAccessory},
    {"objDefId_vehicleBlockAerial", 0x404, VisitBlockAerial},
    {"objDefId_vehicleBlockAircushion", 0x3E4, VisitBlockAircushion},
    {"objDefId_vehicleBlockAmmo", 0x3CC, VisitBlockAmmo},
    {"objDefId_vehicleBlockArmour", 0x3C4, VisitBlockArmour},
    {"objDefId_vehicleBlockAutopilot", 0x3C0, VisitBlock},
    {"objDefId_vehicleBlockBalloon", 0x518, VisitBlockBalloon},
    {"objDefId_vehicleBlockBlower", 0x504, VisitBlockBlower},
    {"objDefId_vehicleBlockBootInABox", 0x5F8, VisitBlockBootInABox},
    {"objDefId_vehicleBlockBuffer", 0x524, VisitBlockBuffer},
    {"objDefId_vehicleBlockChameleon", 0x708, VisitBlockChameleon},
    {"objDefId_vehicleBlockConnector", 0x3C0, VisitBlock},
    {"objDefId_vehicleBlockContainer", 0x3F8, VisitBlockContainer},
    {"objDefId_vehicleBlockDetacher", 0x448, VisitBlockDetacher},
    {"objDefId_vehicleBlockEjectorSeat", 0x50C, VisitBlockEjectorSeat},
    {"objDefId_vehicleBlockEnergyShield", 0x414, VisitBlockEnergyShield},
    {"objDefId_vehicleBlockEngine", 0x488, VisitBlockEngine},
    {"objDefId_vehicleBlockFuel", 0x3CC, VisitBlockAmmo},
    {"objDefId_vehicleBlockGyroscope", 0x410, VisitBlockGyroscope},
    {"objDefId_vehicleBlockHorn", 0x404, VisitBlockHorn},
    {"objDefId_vehicleBlockJetEngine", 0x5EC, VisitBlockJetEngine},
    {"objDefId_vehicleBlockLiquidSquirter", 0x4D8, VisitBlockLiquidSquirter},
    {"objDefId_vehicleBlockLogOlympicTorch", 0x3E8, VisitBlockLogOlympicTorch},
    {"objDefId_vehicleBlockRam", 0x4BC, VisitBlockRam},
    {"objDefId_vehicleBlockRemoteControl", 0x3C0, VisitBlock},
    {"objDefId_vehicleBlockReplenisher", 0x40C, VisitBlockReplenisher},
    {"objDefId_vehicleBlockRobofix", 0x410, VisitBlockRobofix},
    {"objDefId_vehicleBlockSail", 0x4D0, VisitBlockSail},
    {"objDefId_vehicleBlockSeat", 0x410, VisitBlockSeat},
    {"objDefId_vehicleBlockSelfDestruct", 0x564, VisitBlockSelfDestruct},
    {"objDefId_vehicleBlockSmokeSphere", 0x4A4, VisitBlockSmokeSphere},
    {"objDefId_vehicleBlockSpecospy", 0x3C8, VisitBlockSpecospy},
    {"objDefId_vehicleBlockSpoiler", 0x3C4, VisitBlockSpoiler},
    {"objDefId_vehicleBlockSpotlight", 0x444, VisitBlockSpotlight},
    {"objDefId_vehicleBlockSpring", 0x4D8, VisitBlockSpring},
    {"objDefId_vehicleBlockStereo", 0x3CC, VisitBlockStereo},
    {"objDefId_vehicleBlockStickyBall", 0x564, VisitBlockStickyBall},
    {"objDefId_vehicleBlockTowbar", 0x48C, VisitBlockTowbar},
    {"objDefId_vehicleBlockVacomatic", 0x574, VisitBlockVacomatic},
    {"objDefId_vehicleBlockWeapon", 0x5A0, VisitBlockWeapon},
    {"objDefId_vehicleBlockWeight", 0x44C, VisitBlockWeight},
    {"objDefId_vehicleBlockWheel", 0x48C, VisitBlockWheel},
    {"objDefId_vehicleBlockWing", 0x4C4, VisitBlockWing},
};
} // namespace

std::span<const ObjParamsClass> BlockParamsClasses()
{
    return kBlockClasses;
}
} // namespace assets
