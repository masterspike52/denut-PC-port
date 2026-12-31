#include "assets/types/objparams.h"

// Scene controls and cameras: SceneControlObjParams and CameraObjParams in game/scene_control.h, and what follows them
// in game/scene_control_*.h and camera_mode_*.cpp.
namespace assets
{
namespace
{
void VisitSceneControl(Codec& c, uint32_t at)
{
    c.U32("blocksPause", at + 0x98);
    c.U32("unk9C", at + 0x9C);
    c.U32("unkA0", at + 0xA0);
}

void VisitBaddieAttack(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.List("baddieTypeNames", at + 0xA4, 5, 0x40, VisitParamsName);
    c.I32("waitsForGroupIdle", at + 0x1E4);
    c.I32("firstWaveCount", at + 0x1E8);
    c.I32("waveCountStep", at + 0x1EC);
    c.I32("maxWaveCount", at + 0x1F0);
    c.F32("firstWaveDelay", at + 0x1F4);
    c.F32("waveInterval", at + 0x1F8);
    c.F32("minWaveInterval", at + 0x1FC);
    c.F32("waveIntervalStep", at + 0x200);
    c.F32("unk204", at + 0x204);
    c.F32("releaseThreshold", at + 0x208);
}

void VisitPropGenerator(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.Text("sourceTypeName", at + 0xA4, 0x40);
    c.Aid("propAssetList", at + 0xE4);
    c.U32("challengeGroups", at + 0xE8);
    c.I32("waitsForGroupIdle", at + 0xEC);
    c.I32("propCount", at + 0xF0);
    c.U32("maxPropsOut", at + 0xF4);
    c.F32("throwInterval", at + 0xF8);
    c.F32("minThrowSpeed", at + 0xFC);
    c.F32("maxThrowSpeed", at + 0x100);
    c.F32("minSpread", at + 0x104);
    c.F32("maxSpread", at + 0x108);
    c.I32("throwsNearPlayer", at + 0x10C);
    c.I32("removesOldProps", at + 0x110);
    c.F32("propLifetime", at + 0x114);
    c.I32("showsAppearing", at + 0x118);
    c.I32("usesElements", at + 0x11C);
    c.F32("unk120", at + 0x120);
    c.Aid("throwScript", at + 0x124);
    c.F32("minScriptInterval", at + 0x128);
    c.F32("maxScriptInterval", at + 0x12C);
    c.Text("throwCalloutName", at + 0x130, 0x40);
}

void VisitPropRespawner(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.U32("firstElementId", at + 0xA4);
    c.U32("secondElementId", at + 0xA8);
    c.Text("propTypeName", at + 0xAC, 0x40);
    c.Aid("propAsset", at + 0xEC);
    c.I32("challengeBits", at + 0xF0);
    c.Text("calloutName", at + 0xF4, 0x40);
    c.I32("waitsForGroupIdle", at + 0x134);
    c.F32("respawnInterval", at + 0x138);
}

void VisitRegionalLightsAnims(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.I32("firstRegionId", at + 0xA4);
    c.I32("lastRegionId", at + 0xA8);
    c.Aid("clockModelAsset", at + 0xAC);
}

void VisitSceneControlUI(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.Aid("uiListAsset", at + 0xA4);
    c.I32("hasCamera", at + 0xA8);
    c.I32("opensForPlayer", at + 0xAC);
}

void VisitCourseController(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.F32("spawnDialogChance", at + 0xA4);
    c.Aid("spawnDialog", at + 0xA8);
}

void VisitCredits(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.Aid("textAsset", at + 0xA4);
    c.Aid("recordsAsset", at + 0xA8);
    c.Aid("unkAC", at + 0xAC);
    c.Aid("cutsceneAsset", at + 0xB0);
}

void VisitGateController(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.F32("moveTime", at + 0xA4);
    c.F32s("moveOffset", at + 0xA8, 3);
    c.F32s("moveAngles", at + 0xB4, 3);
    c.U32("challengeGroups", at + 0xC0);
    c.I32("unkC4", at + 0xC4);
    c.I32("findsBodiesById", at + 0xC8);
    c.Aid("bodyId", at + 0xCC);
    c.Text("bodyName", at + 0xD0, 0x40);
}

void VisitHouseInteriorEntry(Codec& c, uint32_t at)
{
    c.Aid("leaveAnim", at);
    c.Aid("pickAnim", at + 0x04);
    c.Aid("animEvents", at + 0x08);
}

void VisitHouseInteriorName(Codec& c, uint32_t at)
{
    c.Text("name", at, 0x20);
}

void VisitHouseInterior(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.Aid("houseAsset", at + 0xA4);
    c.Aids("pageCutscenes", at + 0xA8, 7);
    c.Aids("unkC4", at + 0xC4, 7);
    c.List("pages", at + 0xE0, 7, 0x0C, VisitHouseInteriorEntry);
    c.List("attachmentNames", at + 0x134, 7, 0x20, VisitHouseInteriorName);
}

void VisitKlungosArcade(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.Aid("spriteSheet", at + 0xA4);
    c.Aid("levelWonDialog", at + 0xA8);
    c.Aid("crashDialog", at + 0xAC);
    c.I32("crashOdds", at + 0xB0);
    c.F32("crashOddsScale", at + 0xB4);
    c.F32("crashDialogDelay", at + 0xB8);
    c.I32s("levelNotes", at + 0xBC, 5);
    c.F32("minThrowSeconds", at + 0xD0);
    c.F32("maxThrowSeconds", at + 0xD4);
    c.F32("projectileSpeed", at + 0xD8);
    c.Aids("cues", at + 0xDC, 13);
}

void VisitKlungosDLC(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.Aid("spriteSheet", at + 0xA4);
    c.Aids("levels", at + 0xA8, 8);
    c.Aids("dialogs", at + 0xC8, 4);
    c.Aids("cues", at + 0xD8, 21);
}

void VisitJinjoController(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.Aid("emptyHidingPlace", at + 0xA4);
    c.I32s("minjoNotes", at + 0xA8, 6);
    c.Aid("allJinjosScript", at + 0xC0);
    c.Aid("allMinjosScript", at + 0xC4);
}

void VisitScenePolice(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.F32("speedLimit", at + 0xA4);
    c.Aids("crimeDialogs", at + 0xA8, 8);
    c.Aid("mostPoliceDialog", at + 0xC8);
    c.Aid("alarmModel", at + 0xCC);
    c.Aid("alarmPartModel", at + 0xD0);
    c.F32("alarmStopTime", at + 0xD4);
    c.F32("minAlarmPartSpeed", at + 0xD8);
    c.F32("maxAlarmPartSpeed", at + 0xDC);
    c.F32("alarmRestSpeed", at + 0xE0);
    c.F32("alarmRunSpeed", at + 0xE4);
    c.F32s("bribeTimes", at + 0xE8, 6);
}

void VisitScriptLauncher(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.Aid("startScript", at + 0xA4);
    c.Aid("finishScript", at + 0xA8);
}

void VisitShowDownTown(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.Aid("rewardsAsset", at + 0xA4);
    c.Aid("blockSetDialog", at + 0xA8);
    c.Aid("blockSetsDialog", at + 0xAC);
    c.Aid("blueprintDialog", at + 0xB0);
    c.Aid("blueprintsDialog", at + 0xB4);
    c.Aid("flagDialog", at + 0xB8);
    c.Aid("otherFlagDialog", at + 0xBC);
}

// The game never reads unkA4.
void VisitStartScreen(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.Aid("unkA4", at + 0xA4);
    c.Aid("unkA8", at + 0xA8);
    c.Aids("levels", at + 0xAC, 3);
    c.F32("leaveTime", at + 0xB8);
    c.F32("lastPartTime", at + 0xBC);
    c.F32("firstPartTime", at + 0xC0);
    c.Aid("cutscene", at + 0xC4);
}

void VisitStartScreenButtonHandler(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.Aid("nextScene", at + 0xA4);
}

void VisitWater(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.I32("waterEntry", at + 0xA4);
    c.I32("movesSecondLayer", at + 0xA8);
    c.F32("restLevel", at + 0xAC);
    c.F32("challengeLevel", at + 0xB0);
    c.F32("changeRate", at + 0xB4);
    c.U32("challengeGroups", at + 0xB8);
}

// The game never reads unkAC.
void VisitFatBanjo(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.Aid("firstScript", at + 0xA4);
    c.Aid("secondScript", at + 0xA8);
    c.F32s("unkAC", at + 0xAC, 2);
    c.F32("minScriptDelay", at + 0xB4);
    c.F32("maxScriptDelay", at + 0xB8);
}

// Not one of the game's classes, so its one asset is never made: the kinds go by its values.
void VisitTestChallengeLoader(Codec& c, uint32_t at)
{
    VisitSceneControl(c, at);
    c.F32("unkA4", at + 0xA4);
    c.F32("unkA8", at + 0xA8);
    c.F32("unkAC", at + 0xAC);
    c.I32("unkB0", at + 0xB0);
    c.I32("unkB4", at + 0xB4);
    c.I32("unkB8", at + 0xB8);
}

void VisitCamera(Codec& c, uint32_t at)
{
    c.U32("camera", at + 0x98);
}

// CameraModeGameSettings in game/camera_mode_game.cpp.
void VisitCameraGameSettings(Codec& c, uint32_t at)
{
    c.I32s("distanceIds", at, 3);
    c.U8("keepsBoxInView", at + 0x0C);
    c.U8("allowsFrontView", at + 0x0D);
    c.U8("allowsFreeView", at + 0x0E);
    c.U8("unk0F", at + 0x0F);
    c.F32("lookHeightShare", at + 0x10);
    c.I32("looksAtBody", at + 0x14);
    c.U8("followMode", at + 0x18);
    c.F32("maxSpeed", at + 0x1C);
    c.F32("fullSpeedDistance", at + 0x20);
    c.F32("followRate", at + 0x24);
    c.F32("maxAcceleration", at + 0x28);
    c.F32("verticalDamping", at + 0x2C);
    c.F32("turnRate", at + 0x30);
    c.F32("wideGapTurnShare", at + 0x34);
    c.F32("wideGap", at + 0x38);
    c.F32("followYawRate", at + 0x3C);
    c.F32("viewYawRate", at + 0x40);
    c.F32("viewYawTargetRate", at + 0x44);
    c.F32("stickYawSpeed", at + 0x48);
    c.F32("maxTurnRate", at + 0x4C);
    c.F32("faceTargetRate", at + 0x50);
    c.F32("turnSpeedLow", at + 0x54);
    c.F32("turnSpeedHigh", at + 0x58);
    c.F32("turnShareLow", at + 0x5C);
    c.F32("turnShareHigh", at + 0x60);
    c.F32("minBehindGap", at + 0x64);
    c.U8("followsEitherEnd", at + 0x68);
    c.U8("alwaysFollowsYaw", at + 0x69);
    c.U8("unk6A", at + 0x6A);
    c.U8("turnsToStickAngle", at + 0x6B);
    c.F32("movePitchSpeedLow", at + 0x6C);
    c.F32("movePitchSpeedHigh", at + 0x70);
    c.F32("movePitchShareLow", at + 0x74);
    c.F32("movePitchShareHigh", at + 0x78);
    c.F32("pitchShareSpeedLow", at + 0x7C);
    c.F32("pitchShareSpeedHigh", at + 0x80);
    c.F32("pitchShareLow", at + 0x84);
    c.F32("pitchShareHigh", at + 0x88);
    c.F32("pitchRateSpeedLow", at + 0x8C);
    c.F32("pitchRateSpeedHigh", at + 0x90);
    c.F32("pitchRateLow", at + 0x94);
    c.F32("pitchRateHigh", at + 0x98);
    c.F32("targetPitchShare", at + 0x9C);
    c.F32("pitchHoldRate", at + 0xA0);
    c.F32("upPitchShare", at + 0xA4);
    c.F32("minViewPitchRate", at + 0xA8);
    c.F32("groundSlopeShare", at + 0xAC);
    c.I32("addsStickPitch", at + 0xB0);
    c.F32("heldViewAhead", at + 0xB4);
    c.F32("oncomingViewShare", at + 0xB8);
    c.F32("oncomingPitch", at + 0xBC);
    c.F32("unkC0", at + 0xC0);
    c.F32("oncomingDistance", at + 0xC4);
    c.F32("turnDuration", at + 0xC8);
    c.I32("startsTurn", at + 0xCC);
    c.F32("turnYaw", at + 0xD0);
}

void VisitCameraGame(Codec& c, uint32_t at)
{
    VisitCamera(c, at);
    c.Record("settings", at + 0x9C, VisitCameraGameSettings);
}

void VisitCameraDistance(Codec& c, uint32_t at)
{
    c.F32("height", at);
    c.F32("distance", at + 0x04);
}

void VisitCameraSpecialised(Codec& c, uint32_t at)
{
    VisitCamera(c, at);
    c.F32("movingTurnShare", at + 0x9C);
    c.F32("standingTurnShare", at + 0xA0);
    c.F32("unkA4", at + 0xA4);
    c.I32("tiltsWithTarget", at + 0xA8);
    c.I32("staysBehind", at + 0xAC);
    c.F32("lookHeightShare", at + 0xB0);
    c.List("distances", at + 0xB4, 3, 0x08, VisitCameraDistance);
    c.I32("usesHeldView", at + 0xCC);
    c.F32s("heldViewOffset", at + 0xD0, 3);
    c.F32("restPitch", at + 0xDC);
    c.F32s("seatViewOffset", at + 0xE0, 3);
    c.F32("seatPitch", at + 0xEC);
    c.F32("pitchCloseShare", at + 0xF0);
    c.F32("yawCloseShare", at + 0xF4);
    c.F32("stickTurnSpeed", at + 0xF8);
}

// EditCutCam isn't one of the game's classes either: its one asset is only a scene control's size.
constexpr ObjParamsClass kSceneClasses[] = {
    {"objDefId_cameraModeEditor", 0x9C, VisitCamera},
    {"objDefId_cameraModeGame", 0x170, VisitCameraGame},
    {"objDefId_cameraModeSpecialised", 0xFC, VisitCameraSpecialised},
    {"objDefId_entitySceneControlBaddieAttack", 0x20C, VisitBaddieAttack},
    {"objDefId_entitySceneControlBanjoXCourseController", 0xAC, VisitCourseController},
    {"objDefId_entitySceneControlBanjoXCredits", 0xB4, VisitCredits},
    {"objDefId_entitySceneControlBanjoXGateController", 0x110, VisitGateController},
    {"objDefId_entitySceneControlBanjoXHouseInterior", 0x214, VisitHouseInterior},
    {"objDefId_entitySceneControlBanjoXJinjoController", 0xC8, VisitJinjoController},
    {"objDefId_entitySceneControlBanjoXKlungosArcade", 0x110, VisitKlungosArcade},
    {"objDefId_entitySceneControlBanjoXKlungosDLC", 0x12C, VisitKlungosDLC},
    {"objDefId_entitySceneControlBanjoXPolice", 0x100, VisitScenePolice},
    {"objDefId_entitySceneControlBanjoXScriptLauncher", 0xAC, VisitScriptLauncher},
    {"objDefId_entitySceneControlBanjoXShowDownTown", 0xC0, VisitShowDownTown},
    {"objDefId_entitySceneControlBanjoXStartScreen", 0xC8, VisitStartScreen},
    {"objDefId_entitySceneControlBanjoXStartScreenButtonHandler", 0xA8, VisitStartScreenButtonHandler},
    {"objDefId_entitySceneControlBanjoXWater", 0xBC, VisitWater},
    {"objDefId_entitySceneControlEditCutCam", 0xA4, VisitSceneControl},
    {"objDefId_entitySceneControlPropGenerator", 0x170, VisitPropGenerator},
    {"objDefId_entitySceneControlPropRespawner", 0x13C, VisitPropRespawner},
    {"objDefId_entitySceneControlRegionalLightsAnims", 0xB0, VisitRegionalLightsAnims},
    {"objDefId_entitySceneControlSpiralMountFatBanjo", 0xBC, VisitFatBanjo},
    {"objDefId_entitySceneControlTestChallengeLoader", 0xBC, VisitTestChallengeLoader},
    {"objDefId_entitySceneControlUI", 0xB0, VisitSceneControlUI},
    {"objDefId_entitySceneControlViewReplay", 0xA4, VisitSceneControl},
};
} // namespace

std::span<const ObjParamsClass> SceneParamsClasses()
{
    return kSceneClasses;
}
} // namespace assets
