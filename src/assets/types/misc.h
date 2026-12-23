#pragma once

#include <cstdint>

#include "assets/codec.h"

namespace assets
{
// The asset from there to its end as a list of records of that size.
void VisitMiscRecords(Codec& c, uint32_t at, uint32_t stride,Codec::Visitor visit);
// LevelDialogHint of game/worlds.h, which the garage's and the shops' records hold.
void VisitMiscHint(Codec& c, uint32_t at);

// misc_garage.cpp
void VisitBlockList(Codec& c, uint32_t at);
void VisitUnlocks(Codec& c, uint32_t at);
void VisitGroupings(Codec& c, uint32_t at);
void VisitHints(Codec& c, uint32_t at);
void VisitPaintColours(Codec& c, uint32_t at);
void VisitBlockProperties(Codec& c, uint32_t at);
void VisitInfoPoints(Codec& c, uint32_t at);

// misc_live.cpp
void VisitPartyParams(Codec& c, uint32_t at);
void VisitGameTypeList(Codec& c, uint32_t at);
void VisitLiveChallenges(Codec& c, uint32_t at);
void VisitLiveKeys(Codec& c, uint32_t at);
void VisitNetworkEnum(Codec& c, uint32_t at);

// misc_shop.cpp
void VisitCommonShop(Codec& c, uint32_t at);
void VisitHumbaShop(Codec& c, uint32_t at);
void VisitBoggysGym(Codec& c, uint32_t at);
void VisitJinjoBingo(Codec& c, uint32_t at);
void VisitTrophyThomas(Codec& c, uint32_t at);
void VisitRewards(Codec& c, uint32_t at);

// misc_sound.cpp
void VisitCueTable(Codec& c, uint32_t at);
void VisitCues(Codec& c, uint32_t at);
void VisitChallengeSounds(Codec& c, uint32_t at);
void VisitPlayerSounds(Codec& c, uint32_t at);
void VisitPhysicsSounds(Codec& c, uint32_t at);
void VisitInteractSounds(Codec& c, uint32_t at);
void VisitSurfaceSounds(Codec& c, uint32_t at);
void VisitStereoTracks(Codec& c, uint32_t at);
void VisitMixTable(Codec& c, uint32_t at);
void VisitAudioSettings(Codec& c, uint32_t at);

// misc_vehicle.cpp
void VisitVehicleFixed(Codec& c, uint32_t at);
void VisitVehicleFlight(Codec& c, uint32_t at);
void VisitVehicleValues(Codec& c, uint32_t at);
void VisitVehicleBoat(Codec& c, uint32_t at);
void VisitVehicleBlocks(Codec& c, uint32_t at);
void VisitVehicleDefaults(Codec& c, uint32_t at);
void VisitDamageStages(Codec& c, uint32_t at);
void VisitDamageTable(Codec& c, uint32_t at);
void VisitMaterialDensities(Codec& c, uint32_t at);
void VisitWheelEffects(Codec& c, uint32_t at);
void VisitWheelMarks(Codec& c, uint32_t at);
void VisitSurfaceEffectIds(Codec& c, uint32_t at);
void VisitActionParams(Codec& c, uint32_t at);
void VisitBuggyParams(Codec& c, uint32_t at);
void VisitDriveRules(Codec& c, uint32_t at);
void VisitStatusDials(Codec& c, uint32_t at);

// misc_world.cpp
void VisitActs(Codec& c, uint32_t at);
void VisitCredits(Codec& c, uint32_t at);
void VisitAutobegin(Codec& c, uint32_t at);
void VisitGruntyComments(Codec& c, uint32_t at);
void VisitCharacters(Codec& c, uint32_t at);
void VisitIndicators(Codec& c, uint32_t at);
void VisitTimesOfDay(Codec& c, uint32_t at);
void VisitHavokParams(Codec& c, uint32_t at);
void VisitPhysicsEffects(Codec& c, uint32_t at);
void VisitFriction(Codec& c, uint32_t at);
void VisitSurfaceEffects(Codec& c, uint32_t at);
void VisitCameraSettings(Codec& c, uint32_t at);
void VisitCameraModes(Codec& c, uint32_t at);
void VisitCameraDistances(Codec& c, uint32_t at);
void VisitFlock(Codec& c, uint32_t at);
void VisitSteering(Codec& c, uint32_t at);
void VisitStatSheet(Codec& c, uint32_t at);
void VisitScriptNotes(Codec& c, uint32_t at);
} // namespace assets
