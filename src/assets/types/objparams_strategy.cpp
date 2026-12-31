#include "assets/types/objparams.h"

// Actor strategies: BanjoActorStrategyParams in game/entity_strategy.h, and the params of game/entity_strategy_*.
namespace assets
{
namespace
{
void VisitStrategy(Codec& c, uint32_t at)
{
    c.U32("entity", at + 0x98);
    c.Text("startStrategyName", at + 0x9C, 0x40);
    c.Text("celebratedStrategyName", at + 0xDC, 0x40);
    c.Text("stalledStrategyName", at + 0x11C, 0x40);
    c.Text("targetLostStrategyName", at + 0x15C, 0x40);
    c.Text("targetHiddenStrategyName", at + 0x19C, 0x40);
    c.Text("enabledStrategyName", at + 0x1DC, 0x40);
    c.U32("searchFlags", at + 0x21C);
    c.U32("targetKinds", at + 0x220);
    c.I32("team", at + 0x224);
    c.Text("targetTypeName", at + 0x228, 0x40);
    c.U32("maxTargetPursuers", at + 0x268);
    c.F32("searchRadius", at + 0x26C);
    c.F32("engageRange", at + 0x270);
    c.F32("startHealth", at + 0x274);
}

void VisitBroomstick(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.Aid("actionParamsAsset", at + 0x278);
    c.F32("courseSpeed", at + 0x27C);
    c.F32s("unk280", at + 0x280, 6);
    c.I32("takesControls", at + 0x298);
}

void VisitCoaster(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.F32("targetRange", at + 0x278);
    c.I32("canFly", at + 0x27C);
    c.F32("minFlyTime", at + 0x280);
    c.F32("maxFlyTime", at + 0x284);
    c.F32("minGroundTime", at + 0x288);
    c.F32("maxGroundTime", at + 0x28C);
}

void VisitCollector(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.Aid("waitingGoals", at + 0x278);
    c.Aid("collectedGoals", at + 0x27C);
    c.Aid("finishedGoals", at + 0x280);
    c.Text("collectedTypeName", at + 0x284, 0x40);
    c.F32("collectRange", at + 0x2C4);
    c.Aid("collectedDialog", at + 0x2C8);
}

void VisitFatOaf(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.Aid("actionParamsAsset", at + 0x278);
    c.F32("driveSpeed", at + 0x27C);
    c.F32("blockStartDelay", at + 0x280);
    c.F32("chameleonSpeedShare", at + 0x284);
    c.F32("minWaitTime", at + 0x288);
    c.F32("maxWaitTime", at + 0x28C);
    c.F32("minSuckTime", at + 0x290);
    c.F32("maxSuckTime", at + 0x294);
    c.F32("minEndTime", at + 0x298);
    c.F32("maxEndTime", at + 0x29C);
    c.F32("pullStrength", at + 0x2A0);
    c.F32("pullLength", at + 0x2A4);
    c.Aid("suckCue", at + 0x2A8);
    c.F32s("weaponTimes", at + 0x2AC, 6);
    c.I32("takesControls", at + 0x2C4);
}

void VisitFortress(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.Aid("actionParamsAsset", at + 0x278);
    c.F32("springTime", at + 0x27C);
    c.F32("springInterval", at + 0x280);
    c.F32s("weaponTimes", at + 0x284, 6);
    c.I32("isTarget", at + 0x29C);
}

void VisitGruntbot(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.F32("attackRange", at + 0x278);
    c.I32("attackLimit", at + 0x27C);
    c.F32("attackDuration", at + 0x280);
    c.F32("targetDelay", at + 0x284);
    c.F32("retreatRange", at + 0x288);
    c.F32("knockOutTime", at + 0x28C);
    c.F32("phaseInterval", at + 0x290);
    c.F32("takeOffDelay", at + 0x294);
    c.F32("lookBelowDistance", at + 0x298);
    c.I32("keepsAttacking", at + 0x29C);
    c.I32("fixedPhase", at + 0x2A0);
    c.I32("guardsSetup", at + 0x2A4);
    c.F32("maxDistance", at + 0x2A8);
    c.I32("returnLimit", at + 0x2AC);
    c.F32s("pushSettings", at + 0x2B0, 15);
    c.F32("minAlertDelay", at + 0x2EC);
    c.F32("maxAlertDelay", at + 0x2F0);
    c.F32("alertRange", at + 0x2F4);
    c.Text("alertStrategyName", at + 0x2F8, 0x40);
    c.Text("attackStrategyName", at + 0x338, 0x40);
    c.Aid("pulseCue", at + 0x378);
    c.Aid("healthBadge", at + 0x37C);
    c.F32("flyRange", at + 0x380);
    c.F32("flyHeight", at + 0x384);
    c.I32("fliesAfterFliers", at + 0x388);
}

void VisitGruntbotExploder(Codec& c, uint32_t at)
{
    VisitGruntbot(c, at);
    c.F32("emergeTime", at + 0x38C);
    c.Aid("armedCue", at + 0x390);
    c.I32("explodesOutsideShape", at + 0x394);
    c.I32("skipsCountOutsideShape", at + 0x398);
}

void VisitGruntbotGoalkeeper(Codec& c, uint32_t at)
{
    VisitGruntbot(c, at);
    c.F32("retargetDelay", at + 0x38C);
}

void VisitGruntbotRuster(Codec& c, uint32_t at)
{
    VisitGruntbot(c, at);
    c.F32("explodeDelay", at + 0x38C);
}

void VisitGruntbotJinjoCombat(Codec& c, uint32_t at)
{
    VisitGruntbot(c, at);
    c.F32("firstEdgePercent", at + 0x38C);
    c.F32("secondEdgePercent", at + 0x390);
    c.F32("backOffAngle", at + 0x394);
}

void VisitGruntbotNudger(Codec& c, uint32_t at)
{
    VisitGruntbot(c, at);
    c.F32("buggyRange", at + 0x38C);
    c.F32("fireAngle", at + 0x390);
    c.Aid("ownBuggyAsset", at + 0x394);
    c.I32("takesBuggyAlong", at + 0x398);
    c.Text("leaveWheelStrategyName", at + 0x39C, 0x40);
}

void VisitGruntbotSaveOurStatue(Codec& c, uint32_t at)
{
    VisitGruntbotNudger(c, at);
    c.Aid("approachSound", at + 0x3DC);
}

// The game never reads unk38C.
void VisitGruntbotMine(Codec& c, uint32_t at)
{
    VisitGruntbot(c, at);
    c.F32("unk38C", at + 0x38C);
    c.I32("tickTotal", at + 0x390);
    c.Aid("tickCue", at + 0x394);
    c.F32("heldFuseTime", at + 0x398);
    c.F32("detachedFuseTime", at + 0x39C);
}

void VisitGruntbotScoffer(Codec& c, uint32_t at)
{
    VisitGruntbot(c, at);
    c.F32("pullTime", at + 0x38C);
    c.F32("pullImpulse", at + 0x390);
    c.F32("funnelLength", at + 0x394);
    c.F32("funnelRadius", at + 0x398);
    c.F32("mouthHeight", at + 0x39C);
    c.F32("mouthForward", at + 0x3A0);
}

// The game never reads unk390.
void VisitGruntbotStealer(Codec& c, uint32_t at)
{
    VisitGruntbot(c, at);
    c.F32("tearTime", at + 0x38C);
    c.F32s("unk390", at + 0x390, 4);
    c.F32("stayTime", at + 0x3A0);
    c.F32("partingSpeed", at + 0x3A4);
    c.Aid("holdCue", at + 0x3A8);
    c.Aid("tearSound", at + 0x3AC);
}

void VisitGruntbotWeight(Codec& c, uint32_t at)
{
    c.F32("startWeightScale", at);
    c.F32("middleWeightScale", at + 0x04);
    c.F32("swingTime", at + 0x08);
    c.F32("holdTime", at + 0x0C);
    c.F32("airborneHoldTime", at + 0x10);
    c.F32("liftHeight", at + 0x14);
}

void VisitGruntbotWeightModifier(Codec& c, uint32_t at)
{
    VisitGruntbot(c, at);
    c.List("kinds", at + 0x38C, 5, 0x18, VisitGruntbotWeight);
    c.Aid("holdCue", at + 0x404);
}

void VisitGrunty(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.F32("maxCommentDelay", at + 0x278);
    c.F32("minCommentDelay", at + 0x27C);
    c.F32("playerRange", at + 0x280);
    c.Aid("commentsAsset", at + 0x284);
}

void VisitGunner(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.F32("unk278", at + 0x278);
    c.F32s("weaponTimes", at + 0x27C, 6);
}

// The game never reads unk318.
void VisitJinjo(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.Text("freeingTypeName", at + 0x278, 0x40);
    c.Text("lockupTypeName", at + 0x2B8, 0x40);
    c.F32("freeRange", at + 0x2F8);
    c.F32("unk2FC", at + 0x2FC);
    c.Aid("looseDialog", at + 0x300);
    c.Aid("lockedUpDialog", at + 0x304);
    c.Aid("freedDialog", at + 0x308);
    c.Aid("waitingDialog", at + 0x30C);
    c.F32("waitingDialogInterval", at + 0x310);
    c.F32("waitingDialogRange", at + 0x314);
    c.Aid("unk318", at + 0x318);
    c.Text("jinjoIndicatorName", at + 0x31C, 0x40);
    c.Text("goalIndicatorName", at + 0x35C, 0x40);
}

void VisitJogger(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.I32("isTarget", at + 0x278);
    c.I32("joggerHealth", at + 0x27C);
    c.Aid("shapeGoals", at + 0x280);
    c.Aid("targetGoals", at + 0x284);
    c.I32("chasesFacedTarget", at + 0x288);
    c.F32("chaseAngle", at + 0x28C);
    c.F32("unk290", at + 0x290);
    c.F32s("weaponTimes", at + 0x294, 6);
    c.F32("courseSpeed", at + 0x2AC);
    c.F32("offPathLimit", at + 0x2B0);
    c.I32("isMovedAlongPath", at + 0x2B4);
    c.I32("setsUpVehicle", at + 0x2B8);
    c.I32("showsIndicator", at + 0x2BC);
    c.I32("avoidsVehicles", at + 0x2C0);
    c.I32("answersTalk", at + 0x2C4);
    c.Aid("talkDialog", at + 0x2C8);
    c.Aid("talkScript", at + 0x2CC);
    c.I32("defaultWaitTime", at + 0x2D0);
}

// The game never reads unk288.
void VisitMinjo(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.F32("lockupRange", at + 0x278);
    c.F32("alertSightRange", at + 0x27C);
    c.F32("sightRange", at + 0x280);
    c.F32("vehicleSightRange", at + 0x284);
    c.F32("unk288", at + 0x288);
    c.F32("alertDuration", at + 0x28C);
    c.I32("wandersLockedUp", at + 0x290);
    c.Text("lockupIndicatorName", at + 0x294, 0x40);
}

void VisitNineBall(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.Aid("actionParamsAsset", at + 0x278);
    c.F32s("weaponTimes", at + 0x27C, 6);
    c.F32s("speedRows", at + 0x294, 9);
    c.I32("middleSpeedChallenge", at + 0x2B8);
    c.I32("lastSpeedChallenge", at + 0x2BC);
    c.F32("turnRange", at + 0x2C0);
    c.I32("isTarget", at + 0x2C4);
}

void VisitNPC(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.Aid("challengeSprite", at + 0x278);
    c.Aid("doneSprite", at + 0x27C);
    c.Aid("droneDialog", at + 0x280);
    c.Aid("talkSprite", at + 0x284);
    c.Aid("idleSprite", at + 0x288);
    c.F32("spriteHeight", at + 0x28C);
    c.F32("boxHeight", at + 0x290);
    c.F32("spriteHalfSize", at + 0x294);
    c.Text("undoneIndicatorName", at + 0x298, 0x40);
    c.Text("doneIndicatorName", at + 0x2D8, 0x40);
    c.Text("flagIndicatorName", at + 0x318, 0x40);
    c.I32("leavesAsBingoCard", at + 0x358);
    c.F32("setupReturnRadius", at + 0x35C);
    c.I32("destinationId", at + 0x360);
}

void VisitPassenger(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.I32("onlyTalks", at + 0x278);
    c.Text("collectedAnimName", at + 0x27C, 0x40);
    c.Aid("collectedDialog", at + 0x2BC);
    c.Aid("waitingGoals", at + 0x2C0);
    c.Aid("homeGoals", at + 0x2C4);
    c.Aid("vehicleRulesAsset", at + 0x2C8);
}

void VisitPlayer(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.Aid("summonHintDialog", at + 0x278);
}

void VisitPolice(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.Aid("buggyAsset", at + 0x278);
    c.F32("minPatrolTime", at + 0x27C);
    c.F32("maxPatrolTime", at + 0x280);
    c.F32("watchBoxSize", at + 0x284);
    c.F32("ramStrength", at + 0x288);
    c.F32s("chaseTimes", at + 0x28C, 8);
    c.F32("unk2AC", at + 0x2AC);
    c.Aid("buggyBadge", at + 0x2B0);
    c.Aid("sirenCue", at + 0x2B4);
}

// The game never reads unk288.
void VisitRacer(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.F32("raceSpeed", at + 0x278);
    c.F32("offPathLimit", at + 0x27C);
    c.I32("isMovedAlongPath", at + 0x280);
    c.I32("setsUpVehicle", at + 0x284);
    c.I32("unk288", at + 0x288);
    c.I32("keepsLevelWithPlayers", at + 0x28C);
    c.F32("levelBlend", at + 0x290);
    c.F32("behindRange", at + 0x294);
    c.F32("aheadRange", at + 0x298);
    c.F32("levelRange", at + 0x29C);
    c.F32s("weaponTimes", at + 0x2A0, 6);
}

void VisitSidekick(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.F32("targetRange", at + 0x278);
    c.F32("greetRange", at + 0x27C);
    c.F32("greetInterval", at + 0x280);
    c.U32("returnsToSetup", at + 0x284);
}

void VisitSpringBreak(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.Aid("actionParamsAsset", at + 0x278);
    c.Aid("outsideDialog", at + 0x27C);
    c.F32("chaseRange", at + 0x280);
    c.F32("finalSpringTime", at + 0x284);
    c.F32("springTime", at + 0x288);
    c.F32("springInterval", at + 0x28C);
    c.I32("cycleSpringCount", at + 0x290);
    c.I32("isTarget", at + 0x294);
}

void VisitTapOn(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.Aid("actionParamsAsset", at + 0x278);
    c.I32("startShapeId", at + 0x27C);
    c.I32("circleShapeId", at + 0x280);
    c.F32("minCircleTime", at + 0x284);
    c.F32("maxCircleTime", at + 0x288);
    c.F32("minKnockBackTime", at + 0x28C);
    c.F32("maxKnockBackTime", at + 0x290);
    c.F32("knockBackWeight", at + 0x294);
    c.F32("gunnerWeight", at + 0x298);
    c.F32("knockDownWeight", at + 0x29C);
    c.I32("isTarget", at + 0x2A0);
    c.Aid("splashCue", at + 0x2A4);
}

void VisitTownsfolk(Codec& c, uint32_t at)
{
    VisitStrategy(c, at);
    c.F32("spotSearchRadius", at + 0x278);
    c.F32("firstKindSearchRadius", at + 0x27C);
    c.F32("spotSearchHeight", at + 0x280);
    c.F32("spotSearchForward", at + 0x284);
    c.F32("minSpotWeight", at + 0x288);
    c.I32("goesToFullSpots", at + 0x28C);
    c.F32("stopDistance", at + 0x290);
    c.F32("slowDistance", at + 0x294);
    c.F32("idleChance", at + 0x298);
    c.F32("thinksPerSecond", at + 0x29C);
    c.F32("startChangeChance", at + 0x2A0);
    c.F32("changeChanceStep", at + 0x2A4);
    c.F32("talkChance", at + 0x2A8);
    c.F32("talkRange", at + 0x2AC);
    c.I32("meetingCapacity", at + 0x2B0);
    c.F32("attractRange", at + 0x2B4);
    c.F32("attractedChance", at + 0x2B8);
    c.F32("meetingEndChance", at + 0x2BC);
    c.F32("meetingWaitTime", at + 0x2C0);
    c.F32("maxListenDelay", at + 0x2C4);
    c.F32("listenTurnTime", at + 0x2C8);
    c.F32("meetingDistance", at + 0x2CC);
    c.F32("meetingRadius", at + 0x2D0);
    c.Aids("dialogs", at + 0x2D4, 6);
}

constexpr ObjParamsClass kStrategyClasses[] = {
    {"objDefId_entityStrategyBroomstick", 0x29C, VisitBroomstick},
    {"objDefId_entityStrategyCoaster", 0x294, VisitCoaster},
    {"objDefId_entityStrategyCollector", 0x2CC, VisitCollector},
    {"objDefId_entityStrategyFatOaf", 0x2C8, VisitFatOaf},
    {"objDefId_entityStrategyFortress", 0x2A0, VisitFortress},
    {"objDefId_entityStrategyGruntbot", 0x38C, VisitGruntbot},
    {"objDefId_entityStrategyGruntbotCharger", 0x38C, VisitGruntbot},
    {"objDefId_entityStrategyGruntbotExploder", 0x39C, VisitGruntbotExploder},
    {"objDefId_entityStrategyGruntbotGoalkeeper", 0x390, VisitGruntbotGoalkeeper},
    {"objDefId_entityStrategyGruntbotJinjoCombat", 0x398, VisitGruntbotJinjoCombat},
    {"objDefId_entityStrategyGruntbotMine", 0x3A0, VisitGruntbotMine},
    {"objDefId_entityStrategyGruntbotMrPatch", 0x3DC, VisitGruntbotNudger},
    {"objDefId_entityStrategyGruntbotNudger", 0x3DC, VisitGruntbotNudger},
    {"objDefId_entityStrategyGruntbotRuster", 0x390, VisitGruntbotRuster},
    {"objDefId_entityStrategyGruntbotSaveOurStatue", 0x3E0, VisitGruntbotSaveOurStatue},
    {"objDefId_entityStrategyGruntbotScoffer", 0x3A4, VisitGruntbotScoffer},
    {"objDefId_entityStrategyGruntbotStealer", 0x3B0, VisitGruntbotStealer},
    {"objDefId_entityStrategyGruntbotSwallower", 0x38C, VisitGruntbot},
    {"objDefId_entityStrategyGruntbotWeightModifier", 0x408, VisitGruntbotWeightModifier},
    {"objDefId_entityStrategyGrunty", 0x288, VisitGrunty},
    {"objDefId_entityStrategyGunner", 0x294, VisitGunner},
    {"objDefId_entityStrategyJinjo", 0x39C, VisitJinjo},
    {"objDefId_entityStrategyJogger", 0x2D8, VisitJogger},
    {"objDefId_entityStrategyMinjo", 0x2D4, VisitMinjo},
    {"objDefId_entityStrategyNPC", 0x364, VisitNPC},
    {"objDefId_entityStrategyNineBall", 0x2C8, VisitNineBall},
    {"objDefId_entityStrategyPassenger", 0x2CC, VisitPassenger},
    {"objDefId_entityStrategyPlayer", 0x27C, VisitPlayer},
    {"objDefId_entityStrategyPolice", 0x2B8, VisitPolice},
    {"objDefId_entityStrategyRacer", 0x2B8, VisitRacer},
    {"objDefId_entityStrategySidekick", 0x288, VisitSidekick},
    {"objDefId_entityStrategySpringBreak", 0x298, VisitSpringBreak},
    {"objDefId_entityStrategySumo", 0x278, VisitStrategy},
    {"objDefId_entityStrategyTapOn", 0x2A8, VisitTapOn},
    {"objDefId_entityStrategyTownsfolk", 0x2EC, VisitTownsfolk},
};
} // namespace

std::span<const ObjParamsClass> StrategyParamsClasses()
{
    return kStrategyClasses;
}
} // namespace assets
