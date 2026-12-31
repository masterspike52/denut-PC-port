#pragma once

class MultiplayerObject;

// The step of a vehicle's net object: sends its vehicle's values when it's this machine's, or gives it the ones that
// came.
void VehicleNetObj_Step(MultiplayerObject* net);         // 0x825F0818
void VehicleNetObj_ApplyPendingFreeze(MultiplayerObject* net);           // 0x825F1C50, freezes a block it was asked to
void VehicleNetObj_DamageOutsideRegion(MultiplayerObject* net);  // 0x825F1D18, damages it out of its region
void VehicleNetObj_WreckWhenDestroyed(MultiplayerObject* net);  // 0x825F1E60, a destruction derby's wreck
void VehicleNetObj_AddLivesBadge(MultiplayerObject* net);  // 0x825F1F60, its badges, once
