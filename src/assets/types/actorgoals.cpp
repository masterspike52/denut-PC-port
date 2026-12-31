#include "assets/record_types.h"

// Goal assets: ActorGoalRecord in game/actor_mind.cpp, then the goal's params: ActorGoal_Param(goal, x) is at x + 0x2C.
namespace assets
{
namespace
{
constexpr uint32_t kHeaderBytes = 0x44;
constexpr uint32_t kNameBytes = 0x40;

// What WalkByGoal in game/entity_mind_common.h reads.
void VisitWalk(Codec& c, uint32_t at)
{
    c.U32("mask", at + 0x5C);
    c.I32("boundNear", at + 0x60);
    c.F32("step", at + 0x64);
    c.F32("stepOffMesh", at + 0x68);
    c.F32("stepReach", at + 0x6C);
    c.F32("near", at + 0x70);
    c.F32("far", at + 0x74);
    c.I32("curve", at + 0x78);
    c.I32("noDirection", at + 0x7C);
    c.F32("curveLength", at + 0x80);
    c.F32("curve1", at + 0x84);
    c.F32("curve2", at + 0x88);
}

void VisitWalkTo(Codec& c, uint32_t at)
{
    c.F32("minSpeed", at + 0x44);
    c.F32("maxSpeed", at + 0x48);
    c.F32("arrive", at + 0x4C);
    c.F32("slow", at + 0x50);
    c.F32("unk54", at + 0x54);
    VisitWalk(c, at);
}

void VisitWalkToTarget(Codec& c, uint32_t at)
{
    VisitWalkTo(c, at);
    c.I32("findPoint", at + 0x8C);
    c.F32("findPointHorizontal", at + 0x90);
    c.F32("findPointDistance", at + 0x94);
    c.F32("ahead", at + 0x98);
    c.I32("aheadOnlyWhenApproaching", at + 0x9C);
    c.I32("waitsUntilCanAttack", at + 0xA0);
    c.I32("waitsWhileTargetDown", at + 0xA4);
    c.I32("faceOnArrival", at + 0xA8);
    c.I32("walksStraight", at + 0xAC);
    c.Text("flag", at + 0xB0, kNameBytes);
}

// MindFlyParams in game/entity_mind_flight.h.
void VisitFly(Codec& c, uint32_t at)
{
    c.F32("minSpeed", at + 0x44);
    c.F32("maxSpeed", at + 0x48);
    c.F32("arriveDistance", at + 0x4C);
    c.F32("slowDistance", at + 0x50);
    c.I32("allowsFloor", at + 0x54);
    c.I32("fliesInGroup", at + 0x58);
    c.Aid("flockAsset", at + 0x5C);
}

void VisitFlyToTarget(Codec& c, uint32_t at)
{
    VisitFly(c, at);
    c.F32("ahead", at + 0x60);
    c.I32("aheadOnlyWhenApproaching", at + 0x64);
    c.I32("waitsWhileTargetDown", at + 0x68);
    c.I32("keepsFlying", at + 0x6C);
    c.F32("aimHeight", at + 0x70);
}

void VisitDriveBuggyFaceTarget(Codec& c, uint32_t at)
{
    c.F32("speedLimit", at + 0x44);
    c.F32("near", at + 0x48);
    c.F32("ahead", at + 0x4C);
    c.I32("ignoresHeight", at + 0x50);
    c.I32("waitsWhenNear", at + 0x54);
    c.I32("endsWhenFar", at + 0x58);
    c.F32("far", at + 0x5C);
    c.I32("endsOnTouch", at + 0x60);
}

void VisitEvade(Codec& c, uint32_t at)
{
    c.F32("minDistance", at + 0x44);
    c.F32("maxDistance", at + 0x48);
    c.F32("ahead", at + 0x4C);
    c.F32("minSpeed", at + 0x50);
    c.F32("maxSpeed", at + 0x54);
    c.F32("arrive", at + 0x58);
    c.F32("slow", at + 0x5C);
    c.F32("unk60", at + 0x60);
    c.U32("mask", at + 0x68);
    c.I32("unk6C", at + 0x6C);
    c.F32s("stepsNearAndFar", at + 0x70, 5);
    c.I32("unk84", at + 0x84);
    c.I32("unk88", at + 0x88);
    c.F32("unk8C", at + 0x8C);
    c.F32("unk90", at + 0x90);
    c.F32("unk94", at + 0x94);
}

void VisitEvadeVehicle(Codec& c, uint32_t at)
{
    c.F32s("unk44", at + 0x44, 2);
    c.F32("minDistance", at + 0x4C);
    c.F32("maxDistance", at + 0x50);
    c.F32("ahead", at + 0x54);
    c.F32("unk58", at + 0x58);
    c.U32("mask", at + 0x5C);
}

void VisitGenerateRandomDestination(Codec& c, uint32_t at)
{
    c.F32("unk44", at + 0x44);
    c.F32("radius", at + 0x48);
    c.I32("anywhereInShape", at + 0x4C);
    c.I32("aroundSetup", at + 0x50);
    c.I32("atSetup", at + 0x54);
    c.I32("unk58", at + 0x58);
    c.I32("ignoresNavigation", at + 0x5C);
    c.U32("mask", at + 0x60);
}

void VisitGenerateRandomFlyDestination(Codec& c, uint32_t at)
{
    c.F32("unk44", at + 0x44);
    c.F32("radius", at + 0x48);
    c.I32("aroundSetup", at + 0x4C);
    c.I32("atSetup", at + 0x50);
    c.I32("nearest", at + 0x54);
    c.U32("kind", at + 0x58);
}

void VisitGenerateRandomFlyDestinationCloseToTarget(Codec& c, uint32_t at)
{
    c.I32("allowsNoTarget", at + 0x44);
    c.F32("radius", at + 0x4C);
    c.I32("aroundSetup", at + 0x50);
    c.I32("atSetup", at + 0x54);
    c.I32("nearest", at + 0x58);
    c.U32("kind", at + 0x5C);
}

void VisitGetClosestAvailableVehicle(Codec& c, uint32_t at)
{
    c.F32("radius", at + 0x44);
    c.I32("aroundSetup", at + 0x48);
    c.I32("kind", at + 0x4C);
    c.I32("placeKind", at + 0x50);
    c.I32("nearest", at + 0x54);
    c.I32("needsAmmo", at + 0x5C);
    c.I32("needsFuel", at + 0x60);
}

void VisitWalkAroundCourse(Codec& c, uint32_t at)
{
    c.F32("speed", at + 0x44);
    c.F32("lead", at + 0x48);
    c.F32("swayUp", at + 0x4C);
    c.F32("swayAcross", at + 0x50);
    c.F32("offCourseTimeLimit", at + 0x54);
}

void VisitCircleTarget(Codec& c, uint32_t at)
{
    c.F32("speed", at + 0x44);
    c.F32("wideRadius", at + 0x48);
    c.F32("nearRadius", at + 0x4C);
    c.F32("highest", at + 0x50);
    c.F32("lowest", at + 0x54);
    c.F32("closeInTime", at + 0x58);
    c.F32("descentTime", at + 0x5C);
    c.F32("unk60", at + 0x60);
}

bool VisitStateGoal(Codec& c, uint32_t at, std::string name)
{
    if (name == "actorMindGoalId_SetState")
    {
        c.Text("state", at + 0x44, kNameBytes);
        c.Text("animation", at + 0x84, kNameBytes);
        c.I32("waitsForSafeChange", at + 0xC4);
        c.U32("flags", at + 0xC8);
    }
    else if (name == "actorMindGoalId_SetStateIfFlag")
    {
        c.Text("state", at + 0x44, kNameBytes);
        c.Text("flag", at + 0x84, kNameBytes);
        c.I32("flagValue", at + 0xC4);
        c.I32("waitsForFlag", at + 0xC8);
    }
    else if (name == "actorMindGoalId_SetStateForWantedBasis")
    {
        c.Text("state", at + 0x44, kNameBytes);
        c.Text("waterState", at + 0x84, kNameBytes);
        c.Text("airState", at + 0xC4, kNameBytes);
    }
    else if (name == "actorMindGoalId_SetStateForWantedBasisIfFlag")
    {
        c.Text("state", at + 0x44, kNameBytes);
        c.Text("waterState", at + 0x84, kNameBytes);
        c.Text("airState", at + 0xC4, kNameBytes);
        c.Text("flag", at + 0x104, kNameBytes);
        c.I32("flagValue", at + 0x144);
        c.I32("waitsForFlag", at + 0x148);
    }
    else if (name == "actorMindGoalId_ClearGoalsIfBodyFlag" || name == "actorMindGoalId_WaitForFlag")
    {
        c.Text("flag", at + 0x44, kNameBytes);
        c.I32("flagValue", at + 0x84);
    }
    else if (name == "actorMindGoalId_SetGoalFlag")
        c.Text("goalFlag", at + 0x44, 0x30);
    else
        return false;
    return true;
}

bool VisitMoveGoal(Codec& c, uint32_t at, std::string name)
{
    if (name == "actorMindGoalId_WalkToCourse" || name == "actorMindGoalId_WalkToVehicle")
        VisitWalkTo(c, at);
    else if (name == "actorMindGoalId_WalkToDestination")
    {
        VisitWalkTo(c, at);
        c.I32("failsAfterFailure", at + 0x8C);
    }
    else if (name == "actorMindGoalId_WalkToTarget")
        VisitWalkToTarget(c, at);
    else if (name == "actorMindGoalId_WalkAroundCourse")
        VisitWalkAroundCourse(c, at);
    else if (name == "actorMindGoalId_WarpToDestination")
        c.I32("hasEffect", at + 0x44);
    else if (name == "actorMindGoalId_FlyToDestination")
    {
        VisitFly(c, at);
        c.I32("sameCylinder", at + 0x60);
    }
    else if (name == "actorMindGoalId_FlyToTarget" || name == "actorMindGoalId_GruntbotFlyToTarget")
        VisitFlyToTarget(c, at);
    else if (name == "actorMindGoalId_GetInFrontOfTarget")
    {
        c.F32("unk44", at + 0x44);
        c.I32("toShape", at + 0x48);
        c.F32("gap", at + 0x4C);
        c.F32("near", at + 0x50);
    }
    else if (name == "actorMindGoalId_GruntbotFlyEvadeTarget")
    {
        c.F32("speedLimit", at + 0x44);
        c.I32("keepsEvading", at + 0x48);
        c.F32("far", at + 0x4C);
        c.F32("climbPercent", at + 0x50);
    }
    else if (name == "actorMindGoalId_CircleTarget")
        VisitCircleTarget(c, at);
    else if (name == "actorMindGoalId_DiveBombAtTarget")
    {
        c.F32("speed", at + 0x44);
        c.F32("rollsPerSecond", at + 0x48);
    }
    else if (name == "actorMindGoalId_TurnToFaceDestination")
    {
        c.F32("thresholdDegrees", at + 0x44);
        c.F32("maxDistance", at + 0x48);
    }
    else if (name == "actorMindGoalId_TurnToFaceInitialRot")
    {
        c.F32("thresholdDegrees", at + 0x44);
        c.I32("failsAfterFailure", at + 0x48);
    }
    else if (name == "actorMindGoalId_TurnToFaceTarget")
        c.F32("thresholdDegrees", at + 0x44);
    else
        return false;
    return true;
}

bool VisitVehicleGoal(Codec& c, uint32_t at, std::string name)
{
    if (name == "actorMindGoalId_DriveAtTarget")
        c.F32("unk44", at + 0x44);
    else if (name == "actorMindGoalId_DriveBuggyAroundCourse")
    {
        c.F32("speedLimit", at + 0x44);
        c.F32("unk48", at + 0x48);
        c.F32("swayUp", at + 0x4C);
        c.F32("swayAcross", at + 0x50);
    }
    else if (name == "actorMindGoalId_DriveBuggyFaceTarget")
        VisitDriveBuggyFaceTarget(c, at);
    else if (name == "actorMindGoalId_DriveToDestination")
    {
        c.F32("near", at + 0x44);
        c.I32("drivesStraight", at + 0x48);
        c.F32("speedLimit", at + 0x4C);
    }
    else if (name == "actorMindGoalId_EnterVehicle")
    {
        c.I32("way", at + 0x48);
        c.F32("timeLimit", at + 0x4C);
    }
    else if (name == "actorMindGoalId_EvadeVehicle")
        VisitEvadeVehicle(c, at);
    else if (name == "actorMindGoalId_GetClosestAvailableVehicle")
        VisitGetClosestAvailableVehicle(c, at);
    else if (name == "actorMindGoalId_ReverseBuggy")
    {
        c.F32("time", at + 0x44);
        c.I32("facesTarget", at + 0x48);
        c.I32("stopsWhenFar", at + 0x4C);
        c.F32("far", at + 0x50);
    }
    else
        return false;
    return true;
}

bool VisitDestinationGoal(Codec& c, uint32_t at, std::string name)
{
    if (name == "actorMindGoalId_Evade")
        VisitEvade(c, at);
    else if (name == "actorMindGoalId_GenerateEvasionDestination")
    {
        c.F32("unk44", at + 0x44);
        c.F32("distance", at + 0x48);
        c.F32s("unk4C", at + 0x4C, 2);
    }
    else if (name == "actorMindGoalId_GenerateRandomDestination")
        VisitGenerateRandomDestination(c, at);
    else if (name == "actorMindGoalId_GenerateRandomFlyDestination")
        VisitGenerateRandomFlyDestination(c, at);
    else if (name == "actorMindGoalId_GenerateRandomFlyDestinationCloseToTarget")
        VisitGenerateRandomFlyDestinationCloseToTarget(c, at);
    else
        return false;
    return true;
}

bool VisitOtherGoal(Codec& c, uint32_t at, std::string name)
{
    if (name == "actorMindGoalId_AimAtTarget")
    {
        c.F32("unk44", at + 0x44);
        c.F32("least", at + 0x48);
        c.F32("most", at + 0x4C);
    }
    else if (name == "actorMindGoalId_BeginScriptAid")
    {
        c.Aid("asset", at + 0x44);
        c.I32("prepends", at + 0x48);
    }
    else if (name == "actorMindGoalId_ClearGoalsIfExitStatus")
    {
        c.I32("exitStatus", at + 0x44);
        c.I32("clearsOnlyItsAsset", at + 0x48);
    }
    else if (name == "actorMindGoalId_FireWeapon")
    {
        c.I32("ignoresOwnVehicle", at + 0x44);
        c.I32("shotCount", at + 0x48);
        c.F32("wait", at + 0x4C);
    }
    else if (name == "actorMindGoalId_SceneActorSyncSetStatus")
        c.I32("status", at + 0x44);
    else if (name == "actorMindGoalId_SceneActorSyncWaitNReady")
        c.I32("readyCount", at + 0x44);
    else if (name == "actorMindGoalId_SimulateButtonPress")
        c.U32("buttons", at + 0x44);
    else if (name == "actorMindGoalId_WaitForSafeStateChange")
        c.U32("flags", at + 0x44);
    else if (name == "actorMindGoalId_Wait")
    {
        c.F32("least", at + 0x44);
        c.F32("most", at + 0x48);
    }
    else
        return name == "actorMindGoalId_Null" || name == "actorMindGoalId_Celebrate" ||
               name == "actorMindGoalId_SceneActorSyncRegister";
    return true;
}
} // namespace

// The game stops at the first name it doesn't know, GruntbotFlyToTarget in one asset; the records go on after it.
void VisitActorGoals(Codec& c, uint32_t at)
{
    c.BeginList("records");
    while (c.Ok() && at < c.Size())
    {
        c.BeginItem();
        const uint32_t size = c.U16("size", at);
        c.U16("unk02", at + 0x02);
        const std::string name = c.Text("name", at + 0x04, kNameBytes);
        if (!VisitStateGoal(c, at, name) && !VisitMoveGoal(c, at, name) && !VisitVehicleGoal(c, at, name) &&
            !VisitDestinationGoal(c, at, name) && !VisitOtherGoal(c, at, name))
            c.Fail("a goal of an unknown name");
        c.EndItem();
        if (size < kHeaderBytes)
            c.Fail("a goal without a size");
        at += size;
    }
    c.EndList();
}
} // namespace assets
