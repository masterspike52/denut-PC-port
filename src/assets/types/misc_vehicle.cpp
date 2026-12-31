#include "assets/types/misc.h"

// The vehicles' misc assets, which LevelTubes of game/worlds.h holds or their objparams name.
namespace assets
{
namespace
{
constexpr uint32_t kVehicleName = 0x40;
constexpr uint32_t kDamageHeader = 0x14;

// VehicleBoatRow of game/vehicle_boat.h
void VisitBoatRow(Codec& c, uint32_t at)
{
    c.F32("topSpeed", at);
    c.F32("turnPushScale", at + 4);
    c.F32("lowTurnSpeed", at + 8);
    c.F32("lowSpeedTurn", at + 0xC);
    c.F32("highTurnSpeed", at + 0x10);
    c.F32("highSpeedTurn", at + 0x14);
    c.F32("riseDamping", at + 0x18);
    c.F32("downforce", at + 0x1C);
}

// VehicleDamageStage of game/worlds.h
void VisitDamageStage(Codec& c, uint32_t at)
{
    c.Text("unk00", at, kVehicleName);
    c.F32("healthPercent", at + 0x40);
    c.U32("pulseColor", at + 0x44);
    c.F32("pulseStrength", at + 0x48);
    c.F32("pulseSpeed", at + 0x4C);
}

void VisitDamageName(Codec& c, uint32_t at)
{
    c.Text("name", at, kVehicleName);
}

// The Entry of ReadMaterialDensities in game/vehicle_block_class.cpp
void VisitMaterialDensity(Codec& c, uint32_t at)
{
    c.I32("material", at);
    c.F32("density", at + 4);
}

// WheelMarks of game/vehicle_block_wheel.cpp
void VisitWheelMark(Codec& c, uint32_t at)
{
    c.I32("makesSkid", at);
    c.I32("makesTrack", at + 4);
}

// SpecospyParams of game/specospy_action.h
void VisitSpecospy(Codec& c, uint32_t at)
{
    c.F32("forwardForce", at);
    c.F32("sideForce", at + 4);
    c.F32("upForce", at + 8);
    c.F32("worldUpForce", at + 0xC);
    c.I32("liftsAlongWorldUp", at + 0x10);
    c.I32("strafesAlongWorldUp", at + 0x14);
    c.I32("yawsAroundWorldUp", at + 0x18);
    c.I32("pitchesAroundWorldX", at + 0x1C);
    c.I32("levelsOnlyUnsteered", at + 0x20);
    c.F32("yawTorque", at + 0x24);
    c.F32("pitchTorque", at + 0x28);
    c.F32("bankTorque", at + 0x2C);
    c.F32("levelTorque", at + 0x30);
    c.F32("rollTorque", at + 0x34);
    c.F32("worldYawTorque", at + 0x38);
    c.F32("linearDrag", at + 0x3C);
    c.F32("quadraticDrag", at + 0x40);
    c.F32("keptSideSpeed", at + 0x44);
    c.F32("coastBraking", at + 0x48);
    c.F32("fastSpin", at + 0x4C);
    c.F32("keptSpin", at + 0x50);
    c.F32("keptFastSpin", at + 0x54);
    c.F32("inertia", at + 0x58);
    c.F32("weightsHeld", at + 0x5C);
    c.F32("keptVerticalSpeed", at + 0x60);
    c.I32("scalesByMass", at + 0x64);
    c.I32("pitchesByVelocity", at + 0x68);
    c.I32("yawsByVelocity", at + 0x6C);
    c.I32("banksByVelocity", at + 0x70);
    c.F32("keptPitchSpeed", at + 0x74);
    c.F32("keptYawSpeed", at + 0x78);
    c.F32("keptBankSpeed", at + 0x7C);
    c.I32("dragsQuadraticallyInY", at + 0x80);
    c.F32("stillSpeed", at + 0x84);
    c.F32("stillSpin", at + 0x88);
    c.F32("bobRate", at + 0x8C);
    c.F32("stillnessRiseRate", at + 0x90);
    c.F32("stillnessFallRate", at + 0x94);
    c.F32("bobSize", at + 0x98);
    c.I32("hoversOnlyOutOfWater", at + 0x9C);
    c.I32("ignoresWater", at + 0xA0);
    c.F32("floatRadius", at + 0xA4);
    c.F32("floatMass", at + 0xA8);
    c.I32("floatsByCentre", at + 0xAC);
}

// StatusDialType of game/status_dial.cpp
void VisitStatusDial(Codec& c, uint32_t at)
{
    c.Text("name", at, 0x10);
    c.F32s("thresholds", at + 0x10, 6);
    c.Aid("dialTexture", at + 0x28);
    c.Aid("needleTexture", at + 0x2C);
    c.I32("easesNeedle", at + 0x30);
    c.I32("hasLowLevel", at + 0x34);
    c.F32("lowLevel", at + 0x38);
    c.I32("showsEmpty", at + 0x3C);
}
} // namespace

// VehicleFixedParams of game/vehicle_physics.h
void VisitVehicleFixed(Codec& c, uint32_t at)
{
    c.F32s("inertiaDivisors", at, 3);
    c.F32("centreShareZ", at + 0xC);
    c.F32("centreShareY", at + 0x10);
    c.F32("centreShareX", at + 0x14);
    c.F32("frictionSharing", at + 0x18);
    c.F32("frictionEqualizer", at + 0x1C);
    c.F32("maxPositionalFrictionSpeed", at + 0x20);
    c.F32("normalClipAngle", at + 0x24);
    c.F32s("unk28", at + 0x28, 11);
    c.F32("maxSpinSpeed", at + 0x54);
    c.Aids("wheelQuadAssets", at + 0x58, 4);
}

// VehicleFlightParams of game/vehicle_flight.h
void VisitVehicleFlight(Codec& c, uint32_t at)
{
    c.F32s("tuning", at, 0x18);
    c.U32("windCue", at + 0x60);
    c.F32("climbSpeed", at + 0x64);
    c.F32("unk68", at + 0x68);
}

// The floats game/vehicle_flight.h keeps of the plane's, the helicopter's and the gliding params.
void VisitVehicleValues(Codec& c, uint32_t at)
{
    c.F32s("params", at, c.Size() / 4);
}

void VisitVehicleBoat(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x20, VisitBoatRow);
}

// "vehicleBlockGlobals", the badge's assets between floats; the words from 0x54 on are zero and nothing reads them.
void VisitVehicleBlocks(Codec& c, uint32_t at)
{
    c.F32("spawnInvulnerableTime", at);
    c.F32("blockDamageScale", at + 4);
    c.F32("blockHealDelay", at + 8);
    c.F32("blockHealRate", at + 0xC);
    c.F32("mergedBlockHealthPercent", at + 0x10);
    c.F32("maxHealthInBlocks", at + 0x14);
    c.F32("mendDelay", at + 0x18);
    c.F32s("mendRates", at + 0x1C, 4);
    c.F32("wreckTime", at + 0x2C);
    c.F32("invulnerableTime", at + 0x30);
    c.F32("invulnerableHealPercent", at + 0x34);
    c.F32("healthBadgeTime", at + 0x38);
    c.Aids("livesBadgeAssets", at + 0x3C, 5);
    c.F32("livesBadgeSize", at + 0x50);
}

// "vehicledefaultsettings", by the words game/vehicle_audio.cpp, vehicle_status.cpp and vehicle_class_step.cpp read.
void VisitVehicleDefaults(Codec& c, uint32_t at)
{
    c.U32s("cues", at, 8);
    c.F32("breakUpSoundDelay", at + 0x20);
    c.Aid("breakUpRumble", at + 0x24);
    c.Aid("unk28", at + 0x28);
    c.F32("lessGripTime", at + 0x2C);
    c.F32("gripScale", at + 0x30);
    c.F32("refuelBelow", at + 0x34);
    c.F32("refuelTime", at + 0x38);
    c.F32("leastRefuelSpeed", at + 0x3C);
    c.F32("mostRefuelSpeed", at + 0x40);
    c.F32("refuelTurnGain", at + 0x44);
    c.F32("refuelSlowdown", at + 0x48);
    c.F32("refuelShare", at + 0x4C);
    c.F32("refuelStickLow", at + 0x50);
    c.F32("refuelStickHigh", at + 0x54);
    c.U32s("refuelCues", at + 0x58, 2);
    c.F32s("reloadSettings", at + 0x60, 3);
    c.U32s("reloadCues", at + 0x6C, 2);
}

void VisitDamageStages(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x50, VisitDamageStage);
}

// CollisionDamageTable of game/vehicle_damage.cpp: rows of two floats a column, then the names of both.
void VisitDamageTable(Codec& c, uint32_t at)
{
    const uint32_t columns = c.U32("columnCount", at);
    const uint32_t rows = c.U32("rowCount", at + 4);
    c.I32("speedScaledRowCount", at + 8);
    c.F32("minSpeed", at + 0xC);
    c.F32("maxSpeed", at + 0x10);
    if (!c.Ok() || columns > 0x1000 || rows > 0x1000)
    {
        c.Fail("too many damages");
        return;
    }
    const uint32_t names = kDamageHeader + columns * rows * 8;
    if (names + (columns + rows) * kVehicleName != c.Size())
    {
        c.Fail("not the size its counts give");
        return;
    }
    c.F32s("damages", at + kDamageHeader, columns * rows * 2);
    c.List("columns", at + names, columns, kVehicleName, VisitDamageName);
    c.List("rows", at + names + columns * kVehicleName, rows, kVehicleName, VisitDamageName);
}

void VisitMaterialDensities(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 8, VisitMaterialDensity);
}

// WheelFxSettings of game/vehicle_block_wheel.cpp; nothing reads the two floats after it, and zeros end it.
void VisitWheelEffects(Codec& c, uint32_t at)
{
    c.F32("leastHit", at);
    c.F32("hardHit", at + 4);
    c.F32("longestHit", at + 8);
    c.F32("leastHitTime", at + 0xC);
    c.F32("longestHitTime", at + 0x10);
    c.F32("rollingSpeed", at + 0x14);
    c.F32("fastRollingSpeed", at + 0x18);
    c.F32("rollingDelay", at + 0x1C);
    c.F32("unk20", at + 0x20);
    c.F32("unk24", at + 0x24);
}

void VisitWheelMarks(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 8, VisitWheelMark);
}

// An effect per surface, for the wheels, jets and buggies whose params name the asset.
void VisitSurfaceEffectIds(Codec& c, uint32_t at)
{
    c.Aids("ids", at, 25);
}

void VisitActionParams(Codec& c, uint32_t at)
{
    VisitSpecospy(c, at);
}

// What entityAvatarBuggy_Init 0x823FAAE0 reads: four angles and six values, then its action's params.
void VisitBuggyParams(Codec& c, uint32_t at)
{
    c.F32s("flightValues", at, 10);
    c.Record("actionParams", at + 0x28, VisitSpecospy);
}

// DriveVehicleRules of game/state_drive_vehicle.cpp
void VisitDriveRules(Codec& c, uint32_t at)
{
    c.I32("outcome", at);
    c.F32("singleBlockTime", at + 4);
    c.F32("lostDriveTime", at + 8);
    c.U8("impactsHurt", at + 0xC);
    c.F32("underWaterTime", at + 0x10);
    c.F32("tippedTime", at + 0x14);
    c.F32("tippedLimit", at + 0x18);
    c.I32("tipsAtAnySpeed", at + 0x1C);
    c.F32("stillTime", at + 0x20);
    c.F32("knockOutImpact", at + 0x24);
    c.F32("missingBlocksTime", at + 0x28);
    c.U8s("minBlockCounts", at + 0x2C, 48);
}

void VisitStatusDials(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x40, VisitStatusDial);
}
} // namespace assets
