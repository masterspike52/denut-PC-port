#include "assets/types/objparams.h"

// Actor states: ActorStateParams in game/actor_parts.h, and the params each class has in game/state_*.cpp.
namespace assets
{
namespace
{
void VisitState(Codec& c, uint32_t at)
{
    c.U32("body", at + 0x98);
    c.U32("noGravity", at + 0x9C);
    c.U32("unkA0", at + 0xA0);
    c.U8("cameraMode", at + 0xA4);
    c.U8("bodyMode", at + 0xA5);
    c.U8("isTilted", at + 0xA6);
    c.U8("unkA7", at + 0xA7);
}

// StateCalloutParams, StateFlagButtonsParams and StateInteractionsParams in game/state_common.h.
void VisitStateCallout(Codec& c, uint32_t at)
{
    c.Text("state", at, 0x40);
    c.Text("callout", at + 0x40, 0x40);
    c.F32("height", at + 0x80);
}

void VisitStateFlagButtons(Codec& c, uint32_t at)
{
    c.Text("state", at, 0x40);
    c.Text("blockingFlag", at + 0x40, 0x40);
    c.U32("buttons", at + 0x80);
}

void VisitStateInteractions(Codec& c, uint32_t at)
{
    c.Text("seatState", at, 0x40);
    c.Text("gunnerState", at + 0x40, 0x40);
    c.Text("seatHoldState", at + 0x80, 0x40);
    c.U32("seatButtons", at + 0xC0);
    c.U32("carryButtons", at + 0xC4);
    c.Text("flipState", at + 0xC8, 0x40);
    c.U32("flipButton", at + 0x108);
}

// The game never reads unk39C.
void VisitStateAnim2Stand(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.U32("stickPicksState", at + 0xE8);
    c.Text("deadState", at + 0xEC, 0x40);
    c.Text("activeFlag", at + 0x12C, 0x40);
    c.F32("breakOutTime", at + 0x16C);
    c.F32("accelerationScale", at + 0x170);
    c.U8("tiltsWithGround", at + 0x174);
    c.U8("keepsVelocity", at + 0x175);
    c.U8("facesTarget", at + 0x176);
    c.U8("stickMoves", at + 0x177);
    c.U8("ignoresRootMotion", at + 0x178);
    c.U8("grabsLedges", at + 0x179);
    c.U8("resumesCarried", at + 0x17A);
    c.U8("resumesCarriedAtEnd", at + 0x17B);
    c.U8("stopsCarried", at + 0x17C);
    c.U8("endsOnOthersCarry", at + 0x17D);
    c.U8("hasNoGravity", at + 0x17E);
    c.U8("endsOnStickRelease", at + 0x17F);
    c.U8("holdsRotation", at + 0x180);
    c.F32("loopTime", at + 0x184);
    c.Aid("soundCue", at + 0x188);
    c.Record("flagPressState", at + 0x18C, VisitStateFlagButtons);
    c.Text("boltHeadState", at + 0x210, 0x40);
    c.U32("boltHeadButtons", at + 0x250);
    c.Text("pressState", at + 0x254, 0x40);
    c.U32("pressButtons", at + 0x294);
    c.Text("slideState", at + 0x298, 0x40);
    c.Text("fallState", at + 0x2D8, 0x40);
    c.Record("waterState", at + 0x318, VisitStateCallout);
    c.Text("unk39C", at + 0x39C, 0x40);
    c.Record("interactions", at + 0x3E4, VisitStateInteractions);
    c.Text("touchedState", at + 0x4F4, 0x40);
}

void VisitStateAnim2TreadWater(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.Text("breakOutState", at + 0xE8, 0x40);
    c.Text("turnState", at + 0x128, 0x40);
    c.Text("boostState", at + 0x168, 0x40);
    c.Text("activeFlag", at + 0x1A8, 0x40);
    c.F32("gravityScale", at + 0x1E8);
    c.F32("bodyHeight", at + 0x1EC);
    c.F32("turnScale", at + 0x1F0);
    c.F32("breakOutTime", at + 0x1F4);
    c.F32("turnTime", at + 0x1F8);
    c.I32("stepsUp", at + 0x1FC);
    c.I32("holdsCarried", at + 0x200);
    c.I32("stopsCarried", at + 0x204);
    c.I32("endsOnOthersCarry", at + 0x208);
    c.I32("liesDown", at + 0x20C);
    c.Aid("steering", at + 0x210);
    c.Record("flagPressState", at + 0x214, VisitStateFlagButtons);
    c.Text("offFloorState", at + 0x298, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x2D8);
    c.I32("offFloorIgnoresTarget", at + 0x2DC);
    c.Text("leaveWaterState", at + 0x2E0, 0x40);
    c.U32("leaveWaterButtons", at + 0x320);
    c.Text("pressState", at + 0x324, 0x40);
    c.U32("pressButtons", at + 0x364);
    c.Record("interactions", at + 0x368, VisitStateInteractions);
}

// The attack is one record of 0x60 bytes from attackName: the actor's body reads the first byte of unk568, and unk584.
void VisitStateAttack(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("hitCallout", at + 0xA8, 0x40);
    c.Text("hitCalloutNoReact", at + 0xE8, 0x40);
    c.Text("ownCallout", at + 0x128, 0x40);
    c.Text("ownCalloutNoReact", at + 0x168, 0x40);
    c.F32("hitHoldTime", at + 0x1A8);
    c.F32("hitSpeedScale", at + 0x1AC);
    c.I32("hitSpeedChanges", at + 0x1B0);
    c.F32("horizontalSpeedScale", at + 0x1B4);
    c.F32("gravityReturnTime", at + 0x1B8);
    c.F32("accelerationScale", at + 0x1BC);
    c.F32("moveOnTime", at + 0x1C0);
    c.F32("noStickSpeed", at + 0x1C4);
    c.F32("turnScale", at + 0x1C8);
    c.F32("noAttackTime", at + 0x1CC);
    c.U8("tiltsWithGround", at + 0x1D0);
    c.U8("velocityFollowsFacing", at + 0x1D1);
    c.U8("stopsAtEnd", at + 0x1D2);
    c.U8("resumesCarried", at + 0x1D3);
    c.U8("endsOnOthersCarry", at + 0x1D4);
    c.U8("unk1D5", at + 0x1D5);
    c.U8("canRehit", at + 0x1D6);
    c.U8("usesGymLevel", at + 0x1D7);
    c.I32("gymStat", at + 0x1D8);
    c.I32("repeatsPerLevel", at + 0x1DC);
    c.I32("repeatCount", at + 0x1E0);
    c.U32("repeatButtons", at + 0x1E4);
    c.F32("maxTopSpeed", at + 0x1E8);
    c.F32("speedScalePerStep", at + 0x1EC);
    c.Text("afterState", at + 0x1F4, 0x40);
    c.Text("movingAfterState", at + 0x234, 0x40);
    c.Text("pressState", at + 0x274, 0x40);
    c.U32("pressButtons", at + 0x2B4);
    c.F32("pressTime", at + 0x2B8);
    c.I32("pressNeedsFloor", at + 0x2BC);
    c.Text("fallState", at + 0x2C0, 0x40);
    c.Record("waterState", at + 0x300, VisitStateCallout);
    c.Aid("steering", at + 0x384);
    c.Record("interactions", at + 0x388, VisitStateInteractions);
    c.Text("timedFlag", at + 0x498, 0x40);
    c.F32("flagTime", at + 0x4D8);
    c.Text("callout", at + 0x4DC, 0x40);
    c.I32("usesHitPoints", at + 0x51C);
    c.U16("hitPointKind", at + 0x520);
    c.U16("unk522", at + 0x522);
    c.F32("hitPointScale", at + 0x524);
    c.Text("attackName", at + 0x528, 0x40);
    c.U8s("unk568", at + 0x568, 4);
    c.F32("unk574", at + 0x574);
    c.U32("unk584", at + 0x584);
    c.F32("lowMass", at + 0x588);
    c.F32("highMass", at + 0x58C);
    c.F32("lowMassPush", at + 0x590);
    c.F32("highMassPush", at + 0x594);
}

void VisitStateAttackVehicleKind(Codec& c, uint32_t at)
{
    c.F32("breakRampTime", at);
    c.F32("startBreakStrength", at + 0x04);
    c.F32("breakStrength", at + 0x08);
    c.I32("sendsRustBall", at + 0x0C);
    c.F32("damageInterval", at + 0x10);
    c.Text("damageRow", at + 0x14, 0x40);
}

void VisitStateAttackVehicle(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.I32("isBreakable", at + 0xE8);
    c.I32("turnsWhileHolding", at + 0xEC);
    c.List("kinds", at + 0xF0, 5, 0x54, VisitStateAttackVehicleKind);
    c.Aid("loopCue", at + 0x294);
    c.Aid("startCue", at + 0x298);
    c.Aid("endCue", at + 0x29C);
}

void VisitStateClimbPole(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.F32("climbSpeed", at + 0xA8);
    c.F32("roundSpeed", at + 0xAC);
    c.F32("fastAnimationSpeed", at + 0xB0);
    c.F32("slowAnimationSpeed", at + 0xB4);
    c.F32("bodyBack", at + 0xB8);
    c.F32("bodyUp", at + 0xBC);
    c.List("roundAnimations", at + 0xC0, 4, 0x40, VisitParamsName);
    c.List("sideAnimations", at + 0x1C0, 2, 0x40, VisitParamsName);
    c.Text("pressState", at + 0x240, 0x40);
    c.U32("pressButtons", at + 0x280);
    c.Record("waterState", at + 0x284, VisitStateCallout);
    c.Text("topState", at + 0x308, 0x40);
    c.Text("poleGoneState", at + 0x348, 0x40);
    c.Record("interactions", at + 0x388, VisitStateInteractions);
}

void VisitStateCoast(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.F32("drag", at + 0xA8);
    c.F32("easeTime", at + 0xAC);
    c.F32("downForce", at + 0xB0);
    c.F32("airForceScale", at + 0xB4);
    c.F32("restSpeed", at + 0xB8);
    c.F32("restTime", at + 0xBC);
    c.F32("unkC0", at + 0xC0);
    c.Text("unkC4", at + 0xC4, 0x40);
    c.Text("moveState", at + 0x104, 0x40);
}

void VisitStateDialog(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("activeFlag", at + 0xA8, 0x40);
    c.I32("tiltsWithGround", at + 0xE8);
}

// The game never reads unkB0.
void VisitStateDie(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.I32("removesGridBox", at + 0xA8);
    c.F32("stayTime", at + 0xAC);
    c.I32("unkB0", at + 0xB0);
}

void VisitStateDisableGadgetsKind(Codec& c, uint32_t at)
{
    c.F32("waitTime", at);
    c.Aid("projectile", at + 0x04);
}

void VisitStateDisableGadgets(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.List("kinds", at + 0xE8, 5, 0x08, VisitStateDisableGadgetsKind);
    c.Aid("trailTexture", at + 0x110);
}

void VisitStateDive(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("loopAnimation", at + 0xA8, 0x40);
    c.Text("afterState", at + 0xE8, 0x40);
    c.Text("activeFlag", at + 0x128, 0x40);
    c.F32("maxStickAmount", at + 0x168);
    c.F32("accelerationScale", at + 0x16C);
    c.F32("sinkSpeed", at + 0x170);
    c.I32("holdsCarried", at + 0x174);
    c.I32("resumesCarried", at + 0x178);
    c.Text("callout", at + 0x17C, 0x40);
    c.I32("endsOnPress", at + 0x1BC);
    c.U32("diveButtons", at + 0x1C0);
    c.Text("offFloorState", at + 0x1C4, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x204);
    c.I32("offFloorIgnoresTarget", at + 0x208);
    c.Record("interactions", at + 0x20C, VisitStateInteractions);
}

void VisitStateDizzy(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.Text("unkE8", at + 0xE8, 0x40);
    c.I32("tiltsWithGround", at + 0x128);
    c.Aid("sound", at + 0x12C);
    c.Aid("unk130", at + 0x130);
    c.Text("buddyAnimation", at + 0x134, 0x40);
    c.F32("fastTime", at + 0x174);
    c.F32("fastScale", at + 0x178);
    c.Text("activeFlag", at + 0x17C, 0x40);
    c.I32("dampsMoving", at + 0x1BC);
    c.F32("moveDamping", at + 0x1C0);
    c.I32("dampsTurning", at + 0x1C4);
    c.F32("turnDamping", at + 0x1C8);
    c.I32("pullsDown", at + 0x1CC);
    c.F32("downForce", at + 0x1D0);
}

void VisitStateDriveBuggy(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Aid("carMove", at + 0xA8);
    c.Aid("planeMove", at + 0xAC);
    c.Aid("boatMove", at + 0xB0);
    c.Text("hopOnAnimation", at + 0xB4, 0x40);
    c.Text("steerAnimation", at + 0xF4, 0x40);
    c.Text("hopOffAnimation", at + 0x134, 0x40);
    c.F32("hopOffTime", at + 0x174);
    c.F32("hopOnTime", at + 0x178);
    c.F32("hopHeight", at + 0x17C);
    c.F32("driveScale", at + 0x180);
    c.Text("hitAnimationPrefix", at + 0x184, 0x40);
    c.List("moodAnimations", at + 0x1C4, 3, 0x40, VisitParamsName);
    c.Text("idleAnimation", at + 0x284, 0x40);
    c.F32("minFidgetDelay", at + 0x2C4);
    c.F32("maxFidgetDelay", at + 0x2C8);
    c.Aid("buggySteerAnimation", at + 0x2CC);
    c.Aid("buggyIdleAnimation", at + 0x2D0);
    c.Aid("buggyHitRightAnimation", at + 0x2D4);
    c.Aid("buggyHitLeftAnimation", at + 0x2D8);
    c.Aid("buggyHitFrontAnimation", at + 0x2DC);
    c.Aid("buggyHitRearAnimation", at + 0x2E0);
    c.Text("afterState", at + 0x2E4, 0x40);
    c.U32("hopOffButtons", at + 0x324);
    c.Text("waterAfterState", at + 0x328, 0x40);
    c.I32("unk368", at + 0x368);
    c.Text("thrownState", at + 0x36C, 0x40);
}

void VisitStateDriveVehicle(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("getInAnimation", at + 0xA8, 0x40);
    c.Text("steerAnimation", at + 0xE8, 0x40);
    c.Text("reverseAnimation", at + 0x128, 0x40);
    c.F32("reverseSpeed", at + 0x168);
    c.Text("getOutAnimation", at + 0x16C, 0x40);
    c.Text("putOutAnimation", at + 0x1AC, 0x40);
    c.F32("putOutHeight", at + 0x1EC);
    c.F32("putOutTime", at + 0x1F0);
    c.Text("nearMissAnimation", at + 0x1F4, 0x40);
    c.Text("unk234", at + 0x234, 0x40);
    c.I32("playsGestures", at + 0x274);
    c.F32("minGestureDelay", at + 0x278);
    c.F32("maxGestureDelay", at + 0x27C);
    c.F32("minGestureTime", at + 0x280);
    c.F32("maxGestureTime", at + 0x284);
    c.F32("getInSpeed", at + 0x288);
    c.F32("getOutTime", at + 0x28C);
    c.F32("getInTime", at + 0x290);
    c.F32("getInHeight", at + 0x294);
    c.F32("fastSpeedMph", at + 0x298);
    c.Text("hitAnimationPrefix", at + 0x29C, 0x40);
    c.Text("leanMinusXAnimation", at + 0x2DC, 0x40);
    c.Text("leanPlusXAnimation", at + 0x31C, 0x40);
    c.Text("leanUpAnimation", at + 0x35C, 0x40);
    c.Text("leanDownAnimation", at + 0x39C, 0x40);
    c.List("moodAnimations", at + 0x3DC, 3, 0x40, VisitParamsName);
    c.Text("afterLeanAnimation", at + 0x49C, 0x40);
    c.Text("idleAnimation", at + 0x4DC, 0x40);
    c.F32("idleDelay", at + 0x51C);
    c.I32("moodFollowsLean", at + 0x520);
    c.F32("afterLeanChance", at + 0x524);
    c.Text("afterState", at + 0x528, 0x40);
    c.U32("getOutButtons", at + 0x568);
    c.Text("waterAfterState", at + 0x56C, 0x40);
    c.I32("unk5AC", at + 0x5AC);
    c.U8s("cameraModes", at + 0x5B0, 8);
    c.Text("reachIndicator", at + 0x5B8, 0x40);
    c.Text("tippedIndicator", at + 0x5F8, 0x40);
}

void VisitStateExplodeKind(Codec& c, uint32_t at)
{
    c.F32("duration", at);
    c.F32("extraRadius", at + 0x04);
    c.F32("endStrength", at + 0x08);
    c.F32("startStrength", at + 0x0C);
    c.Text("damageRow", at + 0x10, 0x40);
}

void VisitStateExplode(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.List("kinds", at + 0xA8, 5, 0x50, VisitStateExplodeKind);
}

void VisitStateFall(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("landState", at + 0xA8, 0x40);
    c.Text("aliveLandState", at + 0xE8, 0x40);
    c.Text("callout", at + 0x128, 0x40);
    c.F32("accelerationScale", at + 0x168);
    c.F32("speedFactor", at + 0x16C);
    c.F32("minVelocityY", at + 0x170);
    c.I32("ignoresLedges", at + 0x174);
    c.Text("bounceState", at + 0x178, 0x40);
    c.I32("climbsPoles", at + 0x1B8);
    c.Record("waterState", at + 0x1BC, VisitStateCallout);
    c.Text("slideState", at + 0x240, 0x40);
    c.Record("flagPressState", at + 0x280, VisitStateFlagButtons);
    c.Record("interactions", at + 0x304, VisitStateInteractions);
}

void VisitStateFlip(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.Text("activeFlag", at + 0xE8, 0x40);
    c.F32("flipTime", at + 0x128);
    c.F32("breakOutTime", at + 0x12C);
    c.F32("flipDistance", at + 0x130);
    c.F32("flipHeight", at + 0x134);
    c.F32("flipRadius", at + 0x138);
    c.F32("turnScale", at + 0x13C);
    c.F32("maxStickAmount", at + 0x140);
    c.Record("waterState", at + 0x144, VisitStateCallout);
    c.Text("offFloorState", at + 0x1C8, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x208);
    c.I32("offFloorIgnoresTarget", at + 0x20C);
    c.Record("interactions", at + 0x210, VisitStateInteractions);
}

void VisitStateFlipped(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.F32("lowMass", at + 0xA8);
    c.F32("lowMassPush", at + 0xAC);
    c.F32("lowMassUp", at + 0xB0);
    c.F32("lowMassTurn", at + 0xB4);
    c.F32("highMass", at + 0xB8);
    c.F32("highMassPush", at + 0xBC);
    c.F32("highMassUp", at + 0xC0);
    c.F32("highMassTurn", at + 0xC4);
    c.F32("minTime", at + 0xC8);
    c.Text("afterState", at + 0xCC, 0x40);
}

void VisitStateFly(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("levelAnimation", at + 0xA8, 0x40);
    c.Text("steepAnimation", at + 0xE8, 0x40);
    c.Text("lowAnimation", at + 0x128, 0x40);
    c.F32("lowHeight", at + 0x168);
    c.Text("unk16C", at + 0x16C, 0x40);
    c.F32("unk1AC", at + 0x1AC);
    c.F32("animationSpeed", at + 0x1B0);
    c.Text("activeFlag", at + 0x1B4, 0x40);
    c.F32("accelerationScale", at + 0x1F4);
    c.F32("unk1F8", at + 0x1F8);
    c.F32("unk1FC", at + 0x1FC);
    c.F32s("flightSettings", at + 0x200, 24);
    c.Text("offFloorState", at + 0x260, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x2A0);
    c.I32("offFloorIgnoresTarget", at + 0x2A4);
    c.Record("waterState", at + 0x2A8, VisitStateCallout);
    c.I32("climbsPoles", at + 0x32C);
    c.List("flagPressStates", at + 0x330, 2, 0x84, VisitStateFlagButtons);
}

void VisitStateFlyback(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.Text("deadState", at + 0xE8, 0x40);
    c.F32("lowMass", at + 0x128);
    c.F32("lowMassPush", at + 0x12C);
    c.F32("lowMassUp", at + 0x130);
    c.F32("lowMassTurn", at + 0x134);
    c.F32("highMass", at + 0x138);
    c.F32("highMassPush", at + 0x13C);
    c.F32("highMassUp", at + 0x140);
    c.F32("highMassTurn", at + 0x144);
    c.F32("pushScale2", at + 0x148);
    c.F32("pushScale3", at + 0x14C);
    c.F32("pushScale4", at + 0x150);
    c.F32("otherPushScale", at + 0x154);
    c.F32("duration", at + 0x158);
    c.F32("fallingTime", at + 0x15C);
}

void VisitStateFlyStill(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("moveState", at + 0xA8, 0x40);
    c.Text("activeFlag", at + 0xE8, 0x40);
    c.Text("offFloorState", at + 0x128, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x168);
    c.I32("offFloorIgnoresTarget", at + 0x16C);
    c.Record("waterState", at + 0x170, VisitStateCallout);
}

// The game never reads unkE8, unk12C, unk130 and unk134.
void VisitStateFrozen(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.Text("unkE8", at + 0xE8, 0x40);
    c.F32("thawSpeed", at + 0x128);
    c.Aid("unk12C", at + 0x12C);
    c.Aid("unk130", at + 0x130);
    c.F32("unk134", at + 0x134);
    c.F32("riseAcceleration", at + 0x138);
    c.F32("waterGravityScale", at + 0x13C);
    c.Record("waterState", at + 0x140, VisitStateCallout);
    c.Text("offFloorState", at + 0x1C4, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x204);
    c.I32("offFloorIgnoresTarget", at + 0x208);
    c.Text("waterTopState", at + 0x20C, 0x40);
}

void VisitStateGetUp(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.F32("steerTime", at + 0xA8);
    c.F32("offFloorTime", at + 0xAC);
    c.I32("holdsCounters", at + 0xB0);
    c.Text("activeFlag", at + 0xB4, 0x40);
    c.Record("waterState", at + 0xF4, VisitStateCallout);
    c.Text("slideState", at + 0x178, 0x40);
    c.Text("fallState", at + 0x1B8, 0x40);
}

void VisitStateHit(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.Text("deadState", at + 0xE8, 0x40);
    c.I32("locksTargetCylinder", at + 0x128);
    c.F32("stickEndTime", at + 0x12C);
    c.F32("pushScale", at + 0x130);
    c.Record("waterState", at + 0x134, VisitStateCallout);
}

void VisitStateHitFreezeKind(Codec& c, uint32_t at)
{
    c.F32("shrinkScale", at);
    c.F32("shrinkDuration", at + 0x04);
    c.F32("duration", at + 0x08);
}

void VisitStateHitFreeze(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.Text("unkE8", at + 0xE8, 0x40);
    c.List("kinds", at + 0x128, 5, 0x0C, VisitStateHitFreezeKind);
    c.I32("facesCamera", at + 0x164);
    c.List("animations", at + 0x168, 5, 0x40, VisitParamsName);
    c.I32("picksByHitLevel", at + 0x2A8);
}

void VisitStateIdleEntry(Codec& c, uint32_t at)
{
    c.Text("animation", at, 0x40);
    c.F32("weight", at + 0x40);
    c.F32("pitch", at + 0x44);
}

void VisitStateIdle(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.Text("activeFlag", at + 0xE8, 0x40);
    c.I32("tiltsWithGround", at + 0x128);
    c.I32("repeatCount", at + 0x12C);
    c.I32("restoresModel", at + 0x130);
    c.List("idles", at + 0x134, 10, 0x48, VisitStateIdleEntry);
    c.Text("touchedState", at + 0x404, 0x40);
}

void VisitStateIntoWater(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.Text("movingAfterState", at + 0xE8, 0x40);
    c.Text("heldAfterState", at + 0x128, 0x40);
    c.U32("heldButtons", at + 0x168);
    c.Text("callout", at + 0x16C, 0x40);
    c.F32("gravityScale", at + 0x1AC);
    c.F32("speedScale", at + 0x1B0);
    c.F32("shortFall", at + 0x1B4);
    c.F32("longFall", at + 0x1B8);
    c.F32("shortFallSinkSpeed", at + 0x1BC);
    c.F32("longFallSinkSpeed", at + 0x1C0);
    c.Text("activeFlag", at + 0x1C4, 0x40);
    c.I32("unk204", at + 0x204);
    c.I32("pressWhileSinking", at + 0x208);
    c.Text("offFloorState", at + 0x20C, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x24C);
    c.I32("offFloorIgnoresTarget", at + 0x250);
    c.Text("ceilingPressState", at + 0x254, 0x40);
    c.U32("ceilingPressButtons", at + 0x294);
    c.Text("deadState", at + 0x298, 0x40);
}

void VisitStateJump(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.F32("jumpDuration", at + 0xA8);
    c.F32("jumpHeight", at + 0xAC);
    c.Text("riseAnimation", at + 0xB0, 0x40);
    c.Text("fallAnimation", at + 0xF0, 0x40);
    c.Text("landState", at + 0x130, 0x40);
    c.Text("earlyLandState", at + 0x170, 0x40);
    c.Text("movingLandState", at + 0x1B0, 0x40);
    c.Text("activeFlag", at + 0x1F0, 0x40);
    c.Text("callout", at + 0x230, 0x40);
    c.Text("heldCallout", at + 0x270, 0x40);
    c.F32("accelerationScale", at + 0x2B0);
    c.F32("speedScale", at + 0x2B4);
    c.F32("minVelocityY", at + 0x2B8);
    c.F32("maxTopSpeed", at + 0x2BC);
    c.I32("turnsOnFirstStep", at + 0x2C0);
    c.I32("stopsOnLanding", at + 0x2C4);
    c.I32("startsInAir", at + 0x2C8);
    c.I32("ignoresLedges", at + 0x2CC);
    c.I32("animationValueIndex", at + 0x2D0);
    c.U32("holdButtons", at + 0x2D4);
    c.Text("pressState", at + 0x2D8, 0x40);
    c.U32("pressButtons", at + 0x318);
    c.Text("bounceState", at + 0x31C, 0x40);
    c.I32("climbsPoles", at + 0x35C);
    c.Text("tightropeState", at + 0x360, 0x40);
    c.List("flagPressStates", at + 0x3A0, 2, 0x84, VisitStateFlagButtons);
    c.Record("waterState", at + 0x4A8, VisitStateCallout);
    c.Text("dropState", at + 0x52C, 0x40);
    c.Text("slideState", at + 0x56C, 0x40);
    c.Record("interactions", at + 0x5AC, VisitStateInteractions);
}

void VisitStateJumpAtVehicleKind(Codec& c, uint32_t at)
{
    c.F32("leadTime", at);
    c.F32("catchDistance", at + 0x04);
    c.F32("upForce", at + 0x08);
    c.F32("launchForce", at + 0x0C);
    c.F32("homingForce", at + 0x10);
}

void VisitStateJumpAtVehicle(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("caughtState", at + 0xA8, 0x40);
    c.Text("unkE8", at + 0xE8, 0x40);
    c.List("kinds", at + 0x128, 5, 0x14, VisitStateJumpAtVehicleKind);
}

void VisitStateJumpSlamKind(Codec& c, uint32_t at)
{
    c.F32("jumpHeight", at);
    c.F32("hangTime", at + 0x04);
    c.F32("dropForce", at + 0x08);
    c.F32("leadTime", at + 0x0C);
    c.F32("stopDistance", at + 0x10);
    c.F32("dropGravity", at + 0x14);
    c.F32s("explosion", at + 0x18, 4);
    c.Text("damageRow", at + 0x28, 0x40);
}

void VisitStateJumpSlam(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.List("kinds", at + 0xA8, 5, 0x68, VisitStateJumpSlamKind);
    c.Text("jumpAnimation", at + 0x2B0, 0x40);
    c.Text("dropAnimation", at + 0x2F0, 0x40);
}

void VisitStateKnockDown(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.List("animations", at + 0xA8, 7, 0x40, VisitParamsName);
    c.Text("afterState", at + 0x268, 0x40);
    c.Text("deadState", at + 0x2A8, 0x40);
    c.Record("waterState", at + 0x2E8, VisitStateCallout);
    c.F32("pushScale", at + 0x36C);
    c.I32("facesAttacker", at + 0x370);
    c.F32("flyPitch", at + 0x374);
    c.F32("deadLieTime", at + 0x378);
    c.F32("fallEndHeight", at + 0x37C);
    c.F32("unk380", at + 0x380);
    c.I32("counterHold", at + 0x384);
    c.Text("activeFlag", at + 0x388, 0x40);
    c.Text("callout", at + 0x3C8, 0x40);
}

void VisitStateLedgeGrab(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("dropState", at + 0xA8, 0x40);
    c.Text("grabAnimation", at + 0xE8, 0x40);
    c.Text("hangAnimation", at + 0x128, 0x40);
    c.F32("hangDistance", at + 0x168);
    c.F32("hangHeight", at + 0x16C);
    c.F32("bodyBack", at + 0x170);
    c.F32("bodyUp", at + 0x174);
    c.F32("reachPart", at + 0x178);
    c.F32("stickDelay", at + 0x17C);
    c.F32("maxLedgeSpeed", at + 0x180);
    c.Text("climbState", at + 0x184, 0x40);
    c.U32("climbButtons", at + 0x1C4);
    c.Record("waterState", at + 0x1C8, VisitStateCallout);
    c.Record("interactions", at + 0x24C, VisitStateInteractions);
    c.U32("dropButtons", at + 0x35C);
}

void VisitStatePinballBumperKind(Codec& c, uint32_t at)
{
    c.F32("minBumpAngle", at);
    c.F32("maxBumpAngle", at + 0x04);
    c.F32("chargeTime", at + 0x08);
    c.F32("chargeEffectExtraScale", at + 0x0C);
    c.F32("bumpTime", at + 0x10);
    c.F32("bumpStrength", at + 0x14);
    c.F32("unk18", at + 0x18);
}

void VisitStatePinballBumper(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.List("kinds", at + 0xA8, 5, 0x1C, VisitStatePinballBumperKind);
    c.Aid("bumpCue", at + 0x134);
    c.Text("chargeAnimation", at + 0x138, 0x40);
    c.Text("bumpAnimation", at + 0x178, 0x40);
    c.Text("afterAnimation", at + 0x1B8, 0x40);
}

void VisitStatePush(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("pushAnimation", at + 0xA8, 0x40);
    c.F32("fastAnimationSpeed", at + 0xE8);
    c.F32("slowAnimationSpeed", at + 0xEC);
    c.F32("fastSpeed", at + 0xF0);
    c.Text("stopState", at + 0xF4, 0x40);
    c.Text("offWallState", at + 0x134, 0x40);
    c.Text("activeFlag", at + 0x174, 0x40);
    c.I32("tiltsWithGround", at + 0x1B4);
    c.I32("stopsAtAnySpeed", at + 0x1B8);
    c.F32("maxStickAmount", at + 0x1BC);
    c.F32("fixedSpeedScale", at + 0x1C0);
    c.F32("turnScale", at + 0x1C4);
    c.F32("maxPushStrength", at + 0x1C8);
    c.F32("unk1CC", at + 0x1CC);
    c.F32("lowMassSpeedScale", at + 0x1D0);
    c.F32("highMassSpeedScale", at + 0x1D4);
    c.F32("lowMass", at + 0x1D8);
    c.F32("highMass", at + 0x1DC);
    c.F32("waterGravityScale", at + 0x1E0);
    c.F32("bodyOffset", at + 0x1E4);
    c.Record("flagPressState", at + 0x1E8, VisitStateFlagButtons);
    c.Text("pressState", at + 0x26C, 0x40);
    c.U32("pressButtons", at + 0x2AC);
    c.Text("slideState", at + 0x2B0, 0x40);
    c.Text("fallState", at + 0x2F0, 0x40);
    c.Record("waterState", at + 0x330, VisitStateCallout);
    c.Aid("steering", at + 0x3B4);
    c.Text("waterTopState", at + 0x3B8, 0x40);
    c.Text("ceilingPressState", at + 0x3F8, 0x40);
    c.U32("ceilingPressButtons", at + 0x438);
    c.Text("offFloorState", at + 0x43C, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x47C);
    c.I32("offFloorIgnoresTarget", at + 0x480);
    c.Record("interactions", at + 0x484, VisitStateInteractions);
}

void VisitStateReorient(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.F32("jumpImpulse", at + 0xA8);
    c.I32("turnsAsItJumps", at + 0xAC);
    c.F32("minUpDot", at + 0xB0);
    c.Text("afterState", at + 0xB4, 0x40);
}

void VisitStateRolling(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.F32("hopImpulse", at + 0xA8);
    c.I32("hopOdds", at + 0xAC);
    c.F32("moveForce", at + 0xB0);
    c.F32("rollTorque", at + 0xB4);
    c.I32("unkB8", at + 0xB8);
    c.I32("rollsInAir", at + 0xBC);
    c.I32("lagAddsTorque", at + 0xC0);
    c.F32("maxSpin", at + 0xC4);
    c.F32("downForce", at + 0xC8);
    c.I32("noDownForceOnFloor", at + 0xCC);
    c.F32("offFloorGrace", at + 0xD0);
    c.F32("turnTorque", at + 0xD4);
    c.F32("levelTorque", at + 0xD8);
    c.F32("reverseForce", at + 0xDC);
    c.F32("swingForce", at + 0xE0);
    c.I32("swingsInAir", at + 0xE4);
    c.I32("swingsOnlyWhenHeading", at + 0xE8);
    c.F32("stopForce", at + 0xEC);
    c.Record("waterState", at + 0xF0, VisitStateCallout);
}

void VisitStateSaveBlueprint(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.Text("saveAnimation", at + 0xE8, 0x40);
    c.F32("displayTime", at + 0x128);
    c.Record("waterState", at + 0x12C, VisitStateCallout);
    c.Text("offFloorState", at + 0x1B0, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x1F0);
    c.I32("offFloorIgnoresTarget", at + 0x1F4);
}

// The game never reads unk18: the init step (0x8246E3E0) has its own 0.5.
void VisitStateShootKind(Codec& c, uint32_t at)
{
    c.F32("firstAimTime", at);
    c.F32("firstWaitTime", at + 0x04);
    c.F32("fullLeadDistance", at + 0x08);
    c.F32("nextAimTime", at + 0x0C);
    c.F32("nextWaitTime", at + 0x10);
    c.I32("shotCount", at + 0x14);
    c.F32("unk18", at + 0x18);
    c.Aid("projectile", at + 0x1C);
}

void VisitStateShoot(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.List("kinds", at + 0xA8, 5, 0x20, VisitStateShootKind);
}

void VisitStateSit(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("outOfReachState", at + 0xA8, 0x40);
    c.Text("afterState", at + 0xE8, 0x40);
    c.F32("bodyUp", at + 0x128);
    c.F32("unk12C", at + 0x12C);
    c.F32("sitDepth", at + 0x130);
    c.F32("getOnTimeLimit", at + 0x134);
    c.F32("maxSeatDistance", at + 0x138);
    c.F32("maxSeatHeight", at + 0x13C);
    c.Text("getOnAnimation", at + 0x140, 0x40);
    c.Text("sitAnimation", at + 0x180, 0x40);
    c.Text("getOffAnimation", at + 0x1C0, 0x40);
}

void VisitStateSkid(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.F32("friction", at + 0xA8);
    c.F32("endSpeed", at + 0xAC);
    c.F32("hopSpeed", at + 0xB0);
    c.F32("tipAngle", at + 0xB4);
    c.Text("afterState", at + 0xB8, 0x40);
}

// The game never reads unkA8.
void VisitStateSlide(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("unkA8", at + 0xA8, 0x40);
    c.F32("minVelocityY", at + 0xE8);
    c.F32("topSpeed", at + 0xEC);
    c.F32("acceleration", at + 0xF0);
    c.F32("steerScale", at + 0xF4);
    c.I32("pitchesWithSlope", at + 0xF8);
    c.Text("startAnimation", at + 0xFC, 0x40);
    c.Text("slideAnimation", at + 0x13C, 0x40);
    c.Aid("loopSound", at + 0x17C);
    c.Aid("secondSound", at + 0x180);
    c.Record("flagPressState", at + 0x184, VisitStateFlagButtons);
    c.Text("slowOffFloorState", at + 0x208, 0x40);
    c.I32("slowIgnoresMovable", at + 0x248);
    c.I32("slowIgnoresTarget", at + 0x24C);
    c.Text("stickOffFloorState", at + 0x250, 0x40);
    c.I32("stickIgnoresMovable", at + 0x290);
    c.I32("stickIgnoresTarget", at + 0x294);
    c.Record("waterState", at + 0x298, VisitStateCallout);
    c.Text("fallState", at + 0x31C, 0x40);
    c.F32("noJumpTime", at + 0x35C);
    c.F32("jumpSlideLoss", at + 0x360);
    c.Text("jumpState", at + 0x364, 0x40);
    c.U32("jumpButtons", at + 0x3A4);
    c.Record("interactions", at + 0x3A8, VisitStateInteractions);
    c.F32("secondRumble", at + 0x4B8);
    c.F32("firstRumble", at + 0x4BC);
}

void VisitStateSpinKind(Codec& c, uint32_t at)
{
    c.F32("launchImpulse", at);
    c.F32("riseImpulse", at + 0x04);
    c.F32("spinTime", at + 0x08);
    c.F32("aimTime", at + 0x0C);
    c.F32("leadTime", at + 0x10);
    c.F32("spinAcceleration", at + 0x14);
    c.F32("unk18", at + 0x18);
    c.Text("damageRow", at + 0x1C, 0x40);
}

void VisitStateSpin(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.List("kinds", at + 0xA8, 5, 0x5C, VisitStateSpinKind);
    c.Aid("spinSound", at + 0x274);
    c.Aid("launchSound", at + 0x278);
}

// The game never reads unkE8.
void VisitStateStand(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("moveState", at + 0xA8, 0x40);
    c.Text("unkE8", at + 0xE8, 0x40);
    c.Text("activeFlag", at + 0x12C, 0x40);
    c.I32("unk16C", at + 0x16C);
    c.I32("unk170", at + 0x170);
    c.I32("freezesAnimation", at + 0x174);
    c.I32("skipsCollision", at + 0x178);
    c.I32("animationValueIndex", at + 0x17C);
    c.I32("keepsAnimationValue", at + 0x180);
    c.I32("ignoresStick", at + 0x184);
    c.I32("unk188", at + 0x188);
    c.I32("tiltsWithGround", at + 0x18C);
    c.Aid("sound", at + 0x190);
    c.I32("unk194", at + 0x194);
    c.Text("pushState", at + 0x198, 0x40);
    c.Text("turnState", at + 0x1D8, 0x40);
    c.F32("maxDistanceScale", at + 0x218);
    c.Text("pressState", at + 0x21C, 0x40);
    c.U32("pressButtons", at + 0x25C);
    c.Text("slideState", at + 0x260, 0x40);
    c.Record("flagPressState", at + 0x2A0, VisitStateFlagButtons);
    c.Text("boltHeadState", at + 0x324, 0x40);
    c.U32("boltHeadButtons", at + 0x364);
    c.Text("fallState", at + 0x368, 0x40);
    c.Record("waterState", at + 0x3A8, VisitStateCallout);
    c.Record("interactions", at + 0x42C, VisitStateInteractions);
    c.Text("touchedState", at + 0x53C, 0x40);
}

void VisitStateSuckOrBlowKind(Codec& c, uint32_t at)
{
    c.F32("startRadius", at);
    c.F32("endRadius", at + 0x04);
    c.F32("length", at + 0x08);
    c.F32("strength", at + 0x0C);
    c.F32("duration", at + 0x10);
}

void VisitStateSuckOrBlow(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.List("kinds", at + 0xA8, 5, 0x14, VisitStateSuckOrBlowKind);
    c.Aid("loopCue", at + 0x10C);
    c.Aid("endCue", at + 0x110);
    c.I32("spreadsPushed", at + 0x114);
}

void VisitStateSuckUp(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.I32("tiltsWithGround", at + 0xE8);
    c.I32("removedOnceSwallowed", at + 0xEC);
    c.Aid("sound", at + 0xF0);
    c.F32("runSpeed", at + 0xF4);
    c.F32("lowMass", at + 0xF8);
    c.F32("lowMassForce", at + 0xFC);
    c.F32("highMass", at + 0x100);
    c.F32("highMassForce", at + 0x104);
}

void VisitStateSummonVehicle(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.F32("holdTime", at + 0xA8);
    c.Text("activeFlag", at + 0xAC, 0x40);
    c.Aid("sound", at + 0xEC);
    c.Record("flagPressState", at + 0xF0, VisitStateFlagButtons);
    c.Text("boltHeadState", at + 0x174, 0x40);
    c.U32("boltHeadButtons", at + 0x1B4);
    c.Text("pressState", at + 0x1B8, 0x40);
    c.U32("pressButtons", at + 0x1F8);
    c.Text("slideState", at + 0x1FC, 0x40);
    c.Text("fallState", at + 0x23C, 0x40);
    c.Record("waterState", at + 0x27C, VisitStateCallout);
    c.Text("offFloorState", at + 0x300, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x340);
    c.I32("offFloorIgnoresTarget", at + 0x344);
    c.Record("interactions", at + 0x348, VisitStateInteractions);
}

// The game never reads unk1B8.
void VisitStateSwim(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("swimAnimation", at + 0xA8, 0x40);
    c.I32("unkE8", at + 0xE8);
    c.F32("releaseAnimationTime", at + 0xEC);
    c.Text("releaseState", at + 0xF0, 0x40);
    c.Text("pushState", at + 0x130, 0x40);
    c.Text("activeFlag", at + 0x170, 0x40);
    c.F32("offsetUp", at + 0x1B0);
    c.F32("offsetForward", at + 0x1B4);
    c.F32("unk1B8", at + 0x1B8);
    c.I32("holdsCarried", at + 0x1BC);
    c.Aid("steering", at + 0x1C0);
    c.Record("flagPressState", at + 0x1C4, VisitStateFlagButtons);
    c.Text("boltHeadState", at + 0x248, 0x40);
    c.U32("boltHeadButtons", at + 0x288);
    c.Text("offFloorState", at + 0x28C, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x2CC);
    c.I32("offFloorIgnoresTarget", at + 0x2D0);
    c.Text("waterTopState", at + 0x2D4, 0x40);
    c.Record("interactions", at + 0x314, VisitStateInteractions);
}

void VisitStateSwimStill(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("swimState", at + 0xA8, 0x40);
    c.Text("activeFlag", at + 0xE8, 0x40);
    c.List("stickAnimations", at + 0x128, 4, 0x40, VisitParamsName);
    c.I32("interruptsAnimations", at + 0x228);
    c.F32("accelerationScale", at + 0x22C);
    c.F32("offsetUp", at + 0x230);
    c.F32("turnScale", at + 0x234);
    c.I32("holdsCarried", at + 0x238);
    c.Aid("steering", at + 0x23C);
    c.Record("flagPressState", at + 0x240, VisitStateFlagButtons);
    c.Text("boltHeadState", at + 0x2C4, 0x40);
    c.U32("boltHeadButtons", at + 0x304);
    c.Text("offFloorState", at + 0x308, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x348);
    c.I32("offFloorIgnoresTarget", at + 0x34C);
    c.Text("waterTopState", at + 0x350, 0x40);
    c.Record("interactions", at + 0x390, VisitStateInteractions);
}

// Also the bands of a walk.
void VisitStateBand(Codec& c, uint32_t at)
{
    c.Text("animation", at, 0x40);
    c.F32("fastAnimationSpeed", at + 0x40);
    c.F32("slowAnimationSpeed", at + 0x44);
    c.F32("fastestSpeed", at + 0x48);
}

void VisitStateSwimSurface(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.List("bands", at + 0xA8, 2, 0x4C, VisitStateBand);
    c.Text("stopState", at + 0x140, 0x40);
    c.Text("pushState", at + 0x180, 0x40);
    c.Text("activeFlag", at + 0x1C0, 0x40);
    c.F32("gravityScale", at + 0x200);
    c.F32("minVelocityY", at + 0x204);
    c.I32("stopsAtAnySpeed", at + 0x208);
    c.I32("hasStepAssist", at + 0x20C);
    c.F32("maxStickAmount", at + 0x210);
    c.I32("goesForward", at + 0x214);
    c.F32("forwardStickAmount", at + 0x218);
    c.F32("bodyUp", at + 0x21C);
    c.Text("leaveWaterState", at + 0x220, 0x40);
    c.U32("leaveWaterButtons", at + 0x260);
    c.Text("ceilingPressState", at + 0x264, 0x40);
    c.U32("ceilingPressButtons", at + 0x2A4);
    c.Text("offFloorState", at + 0x2A8, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x2E8);
    c.I32("offFloorIgnoresTarget", at + 0x2EC);
    c.Record("interactions", at + 0x2F0, VisitStateInteractions);
}

void VisitStateTakeOff(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.Text("activeFlag", at + 0xE8, 0x40);
    c.F32("impulsePerMass", at + 0x128);
    c.F32("hangTime", at + 0x12C);
}

void VisitStateTightRope(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("standAnimation", at + 0xA8, 0x40);
    c.Text("walkAnimation", at + 0xE8, 0x40);
    c.Text("wobbleAnimation3", at + 0x128, 0x40);
    c.Text("wobbleAnimation4", at + 0x168, 0x40);
    c.F32("turnStickAmount", at + 0x1A8);
    c.F32("maxLean", at + 0x1AC);
    c.F32("minStickLeanSpeed", at + 0x1B0);
    c.F32("maxStickLeanSpeed", at + 0x1B4);
    c.F32("minSwayTime", at + 0x1B8);
    c.F32("maxSwayTime", at + 0x1BC);
    c.F32("minSwaySpeed", at + 0x1C0);
    c.F32("maxSwaySpeed", at + 0x1C4);
    c.F32("saveTime", at + 0x1C8);
    c.F32("savedLeanPart", at + 0x1CC);
    c.F32("secondRumble", at + 0x1D0);
    c.F32("firstRumble", at + 0x1D4);
    c.Aid("wobbleSound", at + 0x1D8);
    c.F32("fallSpeed", at + 0x1DC);
    c.Text("pressState", at + 0x1E0, 0x40);
    c.U32("pressButtons", at + 0x220);
    c.Text("endState", at + 0x224, 0x40);
    c.Text("fallState", at + 0x264, 0x40);
    c.Record("interactions", at + 0x2A4, VisitStateInteractions);
}

void VisitStateTreadWater(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("moveState", at + 0xA8, 0x40);
    c.F32("gravityScale", at + 0xE8);
    c.F32("bodyUp", at + 0xEC);
    c.I32("hasStepAssist", at + 0xF0);
    c.Text("activeFlag", at + 0xF4, 0x40);
    c.I32("unk134", at + 0x134);
    c.Text("turnState", at + 0x138, 0x40);
    c.Text("leaveWaterState", at + 0x178, 0x40);
    c.U32("leaveWaterButtons", at + 0x1B8);
    c.Text("ceilingPressState", at + 0x1BC, 0x40);
    c.U32("ceilingPressButtons", at + 0x1FC);
    c.Text("offFloorState", at + 0x200, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x240);
    c.I32("offFloorIgnoresTarget", at + 0x244);
    c.Record("interactions", at + 0x248, VisitStateInteractions);
}

void VisitStateTurn(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("afterState", at + 0xA8, 0x40);
    c.Text("movingAfterState", at + 0xE8, 0x40);
    c.Text("negativeTurnAnimation", at + 0x128, 0x40);
    c.Text("positiveTurnAnimation", at + 0x168, 0x40);
    c.F32("maxAngleOff", at + 0x1A8);
    c.F32("pushedMaxAngleOff", at + 0x1AC);
    c.F32("pushedStickAmount", at + 0x1B0);
    c.Text("pressState", at + 0x1B4, 0x40);
    c.U32("pressButtons", at + 0x1F4);
    c.Text("slideState", at + 0x1F8, 0x40);
    c.Record("flagPressState", at + 0x238, VisitStateFlagButtons);
    c.Text("boltHeadState", at + 0x2BC, 0x40);
    c.U32("boltHeadButtons", at + 0x2FC);
    c.Text("fallState", at + 0x300, 0x40);
    c.Record("waterState", at + 0x340, VisitStateCallout);
    c.Text("offFloorState", at + 0x3C4, 0x40);
    c.I32("offFloorIgnoresMovable", at + 0x404);
    c.I32("offFloorIgnoresTarget", at + 0x408);
    c.Text("ceilingPressState", at + 0x40C, 0x40);
    c.U32("ceilingPressButtons", at + 0x44C);
    c.Record("interactions", at + 0x450, VisitStateInteractions);
}

// The game never reads unk2C4.
void VisitStateWalk(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.List("bands", at + 0xA8, 6, 0x4C, VisitStateBand);
    c.Aid("loopSound", at + 0x270);
    c.Aid("fastSound", at + 0x274);
    c.F32("fastSoundDelay", at + 0x278);
    c.F32("minFastSoundDelay", at + 0x27C);
    c.F32("maxFastSoundDelay", at + 0x280);
    c.Text("stopState", at + 0x284, 0x40);
    c.Text("unk2C4", at + 0x2C4, 0x40);
    c.Text("pushState", at + 0x308, 0x40);
    c.Text("fastStopState", at + 0x348, 0x40);
    c.F32("fastStopSpeed", at + 0x388);
    c.Text("turnRoundState", at + 0x38C, 0x40);
    c.I32("hasSteadyState", at + 0x3CC);
    c.Text("steadyState", at + 0x3D0, 0x40);
    c.I32("steadyNeedsTarget", at + 0x410);
    c.F32("steadySpeedMargin", at + 0x414);
    c.F32("steadyTime", at + 0x418);
    c.F32("steadyTargetDistance", at + 0x41C);
    c.Text("activeFlag", at + 0x420, 0x40);
    c.I32("tiltsWithGround", at + 0x460);
    c.I32("stopsAtAnySpeed", at + 0x464);
    c.F32("maxStickAmount", at + 0x468);
    c.F32("speedScale", at + 0x46C);
    c.F32("leadSteps", at + 0x470);
    c.I32("goesForward", at + 0x474);
    c.F32("forwardStickAmount", at + 0x478);
    c.I32("keepsAnimationSpeeds", at + 0x47C);
    c.F32("turnScale", at + 0x480);
    c.Text("pressState", at + 0x484, 0x40);
    c.U32("pressButtons", at + 0x4C4);
    c.Text("tightropeState", at + 0x4C8, 0x40);
    c.Text("slideState", at + 0x508, 0x40);
    c.Record("flagPressState", at + 0x548, VisitStateFlagButtons);
    c.Text("boltHeadState", at + 0x5CC, 0x40);
    c.U32("boltHeadButtons", at + 0x60C);
    c.Text("fallState", at + 0x610, 0x40);
    c.Record("waterState", at + 0x650, VisitStateCallout);
    c.Record("interactions", at + 0x6D4, VisitStateInteractions);
    c.Text("touchedState", at + 0x7E4, 0x40);
}

void VisitStateWhirlwindKind(Codec& c, uint32_t at)
{
    c.F32("vortexStrength", at);
    c.F32("vortexRadius", at + 0x04);
    c.F32("vortexPower", at + 0x08);
    c.F32("vortexInward", at + 0x0C);
    c.F32("spinTime", at + 0x10);
}

void VisitStateWhirlwind(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.List("kinds", at + 0xA8, 5, 0x14, VisitStateWhirlwindKind);
    c.Aid("spinCue", at + 0x10C);
    c.Aid("endCue", at + 0x110);
}

void VisitStateWrenchIt(Codec& c, uint32_t at)
{
    VisitState(c, at);
    c.Text("firstAnimation", at + 0xA8, 0x40);
    c.Text("secondAnimation", at + 0xE8, 0x40);
    c.Text("afterState", at + 0x128, 0x40);
    c.U32("releaseButtons", at + 0x168);
    c.Aid("steering", at + 0x16C);
}

// Debug isn't one of the game's classes: its one asset is only an actorState's size.
constexpr ObjParamsClass kStateClasses[] = {
    {"objDefId_entityStateAnim2Stand", 0x534, VisitStateAnim2Stand},
    {"objDefId_entityStateAnim2TreadWater", 0x478, VisitStateAnim2TreadWater},
    {"objDefId_entityStateAttack", 0x598, VisitStateAttack},
    {"objDefId_entityStateAttackVehicle", 0x2A0, VisitStateAttackVehicle},
    {"objDefId_entityStateClimbPole", 0x498, VisitStateClimbPole},
    {"objDefId_entityStateCoast", 0x144, VisitStateCoast},
    {"objDefId_entityStateDebug", 0xA8, VisitState},
    {"objDefId_entityStateDialog", 0xEC, VisitStateDialog},
    {"objDefId_entityStateDie", 0xB4, VisitStateDie},
    {"objDefId_entityStateDisableGadgets", 0x114, VisitStateDisableGadgets},
    {"objDefId_entityStateDive", 0x31C, VisitStateDive},
    {"objDefId_entityStateDizzy", 0x1D4, VisitStateDizzy},
    {"objDefId_entityStateDriveBuggy", 0x3B4, VisitStateDriveBuggy},
    {"objDefId_entityStateDriveVehicle", 0x638, VisitStateDriveVehicle},
    {"objDefId_entityStateEat", 0xA8, VisitState},
    {"objDefId_entityStateExplode", 0x238, VisitStateExplode},
    {"objDefId_entityStateFall", 0x414, VisitStateFall},
    {"objDefId_entityStateFlip", 0x320, VisitStateFlip},
    {"objDefId_entityStateFlipped", 0x10C, VisitStateFlipped},
    {"objDefId_entityStateFly", 0x438, VisitStateFly},
    {"objDefId_entityStateFlyStill", 0x1F4, VisitStateFlyStill},
    {"objDefId_entityStateFlyback", 0x160, VisitStateFlyback},
    {"objDefId_entityStateFrozen", 0x24C, VisitStateFrozen},
    {"objDefId_entityStateGetUp", 0x1F8, VisitStateGetUp},
    {"objDefId_entityStateHidden", 0xA8, VisitState},
    {"objDefId_entityStateHit", 0x1B8, VisitStateHit},
    {"objDefId_entityStateHitFreeze", 0x2AC, VisitStateHitFreeze},
    {"objDefId_entityStateIdle", 0x444, VisitStateIdle},
    {"objDefId_entityStateIntoWater", 0x2D8, VisitStateIntoWater},
    {"objDefId_entityStateJump", 0x6BC, VisitStateJump},
    {"objDefId_entityStateJumpAtVehicle", 0x18C, VisitStateJumpAtVehicle},
    {"objDefId_entityStateJumpSlam", 0x330, VisitStateJumpSlam},
    {"objDefId_entityStateKnockDown", 0x408, VisitStateKnockDown},
    {"objDefId_entityStateLedgeGrab", 0x360, VisitStateLedgeGrab},
    {"objDefId_entityStatePinballBumper", 0x1F8, VisitStatePinballBumper},
    {"objDefId_entityStatePush", 0x594, VisitStatePush},
    {"objDefId_entityStateReorient", 0xF4, VisitStateReorient},
    {"objDefId_entityStateRolling", 0x174, VisitStateRolling},
    {"objDefId_entityStateSaveBlueprint", 0x1F8, VisitStateSaveBlueprint},
    {"objDefId_entityStateShoot", 0x148, VisitStateShoot},
    {"objDefId_entityStateSit", 0x200, VisitStateSit},
    {"objDefId_entityStateSkid", 0xF8, VisitStateSkid},
    {"objDefId_entityStateSlide", 0x4C0, VisitStateSlide},
    {"objDefId_entityStateSpin", 0x27C, VisitStateSpin},
    {"objDefId_entityStateStand", 0x57C, VisitStateStand},
    {"objDefId_entityStateSuckOrBlow", 0x118, VisitStateSuckOrBlow},
    {"objDefId_entityStateSuckUp", 0x108, VisitStateSuckUp},
    {"objDefId_entityStateSummonVehicle", 0x458, VisitStateSummonVehicle},
    {"objDefId_entityStateSwim", 0x424, VisitStateSwim},
    {"objDefId_entityStateSwimStill", 0x4A0, VisitStateSwimStill},
    {"objDefId_entityStateSwimSurface", 0x400, VisitStateSwimSurface},
    {"objDefId_entityStateTakeOff", 0x130, VisitStateTakeOff},
    {"objDefId_entityStateTightRope", 0x3B4, VisitStateTightRope},
    {"objDefId_entityStateTreadWater", 0x358, VisitStateTreadWater},
    {"objDefId_entityStateTurn", 0x560, VisitStateTurn},
    {"objDefId_entityStateWalk", 0x824, VisitStateWalk},
    {"objDefId_entityStateWhirlwind", 0x114, VisitStateWhirlwind},
    {"objDefId_entityStateWrenchIt", 0x170, VisitStateWrenchIt},
};
} // namespace

std::span<const ObjParamsClass> StateParamsClasses()
{
    return kStateClasses;
}
} // namespace assets
