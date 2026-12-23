#pragma once

class MultiplayerObject;

// The step of a vehicle's net object: sends its vehicle's values when it's this machine's, or gives it the ones that
// came.
void UsesStr_mpVehicleSpawn_825F0818(MultiplayerObject* net);         // 0x825F0818
void UsesStr_mpVehicleSpawn_helper(MultiplayerObject* net);           // 0x825F1C50, freezes a block it was asked to
void UsesStr_mpVehicleSpawn_helper_825F1D18(MultiplayerObject* net);  // 0x825F1D18, damages it out of its region
void UsesStr_mpVehicleSpawn_helper_825F1E60(MultiplayerObject* net);  // 0x825F1E60, a destruction derby's wreck
void UsesStr_mpVehicleSpawn_helper_825F1F60(MultiplayerObject* net);  // 0x825F1F60, its badges, once
