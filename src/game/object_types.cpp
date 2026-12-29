#include <cstring>

#include "core/memory.h"
#include "core/sort.h"
#include "game/actor.h"
#include "game/actor_body.h"
#include "game/actor_body_banjo.h"
#include "game/actor_body_human.h"
#include "game/actor_mind.h"
#include "game/actor_parts.h"
#include "game/actor_strategy.h"
#include "game/avatar.h"
#include "game/avatar_achievement_unlocker.h"
#include "game/avatar_actor_generator.h"
#include "game/avatar_blimp.h"
#include "game/avatar_blocker.h"
#include "game/avatar_bolt_head.h"
#include "game/avatar_breakable_monitor.h"
#include "game/avatar_buggy.h"
#include "game/avatar_component_crate.h"
#include "game/avatar_contact_detector.h"
#include "game/avatar_jiggy_frame.h"
#include "game/avatar_pit_stop.h"
#include "game/avatar_portal.h"
#include "game/avatar_projectile.h"
#include "game/avatar_projectiles.h"
#include "game/avatar_specospy.h"
#include "game/avatar_sphere_dock.h"
#include "game/avatar_spinbad.h"
#include "game/avatar_vehicle_generator.h"
#include "game/avatar_water_detector.h"
#include "game/avatar_weight_switch.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_cpu.h"
#include "game/avatars_cpu_creator_locator.h"
#include "game/avatars_cpu_flubber.h"
#include "game/avatars_fx.h"
#include "game/avatars_gates.h"
#include "game/avatars_incidental.h"
#include "game/avatars_nutty_acres.h"
#include "game/avatars_nutty_acres_mr_patch.h"
#include "game/avatars_showdown_town.h"
#include "game/avatars_spiral_mountain.h"
#include "game/avatars_terrorium.h"
#include "game/avatars_world_of_sport.h"
#include "game/background.h"
#include "game/banjoactor.h"
#include "game/camera_modes.h"
#include "game/collectable.h"
#include "game/entity_mind_human.h"
#include "game/entity_mind_player.h"
#include "game/entity_strategy.h"
#include "game/entity_strategy_gruntbot.h"
#include "game/entity_strategy_townsfolk.h"
#include "game/entity_strategy_vehicle.h"
#include "game/objects.h"
#include "game/props.h"
#include "game/props_cpu.h"
#include "game/props_misc.h"
#include "game/rope.h"
#include "game/scene_control.h"
#include "game/scene_control_challenge.h"
#include "game/scene_control_common.h"
#include "game/scene_control_credits.h"
#include "game/scene_control_frontend.h"
#include "game/scene_control_klungo.h"
#include "game/scene_control_showdown.h"
#include "game/state_air.h"
#include "game/state_anim2.h"
#include "game/state_attack.h"
#include "game/state_drive.h"
#include "game/state_ground.h"
#include "game/state_hang.h"
#include "game/state_hurt.h"
#include "game/state_misc.h"
#include "game/state_push.h"
#include "game/state_shoot.h"
#include "game/state_summon.h"
#include "game/state_walk.h"
#include "game/state_water.h"
#include "game/state_wrench.h"
#include "game/vehicle_block_accessory.h"
#include "game/vehicle_block_blower.h"
#include "game/vehicle_block_boot.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_container.h"
#include "game/vehicle_block_engines.h"
#include "game/vehicle_block_extras.h"
#include "game/vehicle_block_gadgets.h"
#include "game/vehicle_block_jet.h"
#include "game/vehicle_block_lift.h"
#include "game/vehicle_block_parts.h"
#include "game/vehicle_block_ram.h"
#include "game/vehicle_block_sail.h"
#include "game/vehicle_block_seats.h"
#include "game/vehicle_block_shield.h"
#include "game/vehicle_block_specospy.h"
#include "game/vehicle_block_springs.h"
#include "game/vehicle_block_stickyball.h"
#include "game/vehicle_block_tools.h"
#include "game/vehicle_block_towbar.h"
#include "game/vehicle_block_vacomatic.h"
#include "game/vehicle_block_weapons.h"
#include "game/vehicle_block_wheel.h"
#include "game/vehicle_block_wing.h"
#include "game/vehicle_core.h"

namespace
{
// 0x82105C98: types 0 to 35.
const ObjectTypeRecord kBaseObjectTypes[36] = {
    {"null", 0, 0x00000000}, // 0
    {"obj", 0, 0x8236A360}, // 1
    {"avatar", 1, 0x8229D210}, // 2
    {"sceneControlObj", 1, 0x82384A28}, // 3
    {"background", 2, 0x822BAC98}, // 4
    {"actor", 2, 0x8227CCF8}, // 5
    {"actorBody", 1, 0x822797D8}, // 6
    {"actorMind", 1, 0x8227DEC0}, // 7
    {"actorStrategy", 1, 0x82281C60}, // 8
    {"actorState", 1, 0x82281A10}, // 9
    {"actorMove", 1, 0x8227EA10}, // 10
    {"cameraObj", 1, 0x822CFC08}, // 11
    {"uiObj", 1, 0x823AE4C0}, // 12
    {"props", 2, 0x8236F570}, // 13
    {"entityAvatarActorGenerator", 2, 0x822EE178}, // 14
    {"entityAvatarSimpleHits", 2, 0x822EF9A8}, // 15
    {"entityAvatarFxAnimEmitter", 2, 0x822EF048}, // 16
    {"entityAvatarFxMotionBlur", 2, 0x822EF480}, // 17
    {"entityAvatarFxExplodeParts", 2, 0x822EF220}, // 18
    {"entityAvatarMiscAnimDelete", 2, 0x822EF7B8}, // 19
    {"cameraModeEditor", 11, 0x822C1A68}, // 20
    {"cameraModeString", 11, 0x822CB8E0}, // 21
    {"cameraModeVehicle", 11, 0x822CC310}, // 22
    {"cameraModeGame", 11, 0x8223DEC0}, // 23
    {"cameraModeSpecialised", 11, 0x822C7EC8}, // 24
    {"entityMoveActuatorXYZnoG", 10, 0x822EFAC0}, // 25
    {"entityMoveSpecOSpy", 10, 0x822F0118}, // 26
    {"entityMoveXZGravity", 10, 0x822F0430}, // 27
    {"entityMoveXYZnoG", 10, 0x822F0328}, // 28
    {"entitySceneControlBaddieAttack", 3, 0x822F04F0}, // 29
    {"entitySceneControlPropGenerator", 3, 0x822F16F0}, // 30
    {"entitySceneControlPropRespawner", 3, 0x822F2410}, // 31
    {"entitySceneControlRegionalLightsAnims", 3, 0x822F28D0}, // 32
    {"entitySceneControlE3Demo", 3, 0x822F0AB0}, // 33
    {"entitySceneControlFx", 3, 0x822F1048}, // 34
    {"entitySceneControlUI", 3, 0x822F2D48}, // 35
};

// 0x82100B30: types 36 to 311.
const ObjectTypeRecord kGameObjectTypes[276] = {
    {"banjoactor", 5, 0x823CF830}, // 36
    {"banjobg", 4, 0x823D4B20}, // 37
    {"banjoactorBody", 6, 0x823CCAC8}, // 38
    {"banjoactorStrategy", 8, 0x823D3E68}, // 39
    {"collectable", 2, 0x823E7FE0}, // 40
    {"entityAvatarAchievementUnlocker", 2, 0x823F1330}, // 41
    {"entityAvatarAirGate", 2, 0x823F1678}, // 42
    {"entityAvatarBall", 2, 0x823F2360}, // 43
    {"entityAvatarBanjolandCactus", 2, 0x823F3348}, // 44
    {"entityAvatarBanjolandCactusPlatform", 2, 0x823F38C8}, // 45
    {"entityAvatarBanjolandInfoPoint", 2, 0x822603D0}, // 46
    {"entityAvatarBanjolandLoggo", 2, 0x823F45F8}, // 47
    {"entityAvatarBanjolandMansionPiece", 2, 0x823F4B30}, // 48
    {"entityAvatarBanjolandTargetzan", 2, 0x823F68A0}, // 49
    {"entityAvatarBlimp", 2, 0x823F8420}, // 50
    {"entityAvatarBlocker", 2, 0x82238448}, // 51
    {"entityAvatarBoltHead", 2, 0x8220CFF8}, // 52
    {"entityAvatarBreakableMonitor", 2, 0x823FA328}, // 53
    {"entityAvatarBuggy", 13, 0x823FAA18}, // 54
    {"entityAvatarBuggyBoat", 54, 0x823FD190}, // 55
    {"entityAvatarBuggyCar", 54, 0x823FD780}, // 56
    {"entityAvatarBuggyPlane", 54, 0x823FDD08}, // 57
    {"entityAvatarBuggyPolice", 54, 0x8222D960}, // 58
    {"entityAvatarBuggyTrain", 54, 0x823FF030}, // 59
    {"entityAvatarContactDetector", 2, 0x823FF668}, // 60
    {"entityAvatarCPUBugZapper", 2, 0x824001F8}, // 61
    {"entityAvatarCPUBrightnessControlUnit", 2, 0x823FFEC0}, // 62
    {"entityAvatarCPUConsoleAccessHatch", 2, 0x821E2FF0}, // 63
    {"entityAvatarCPUFlubberSponge", 2, 0x824010B8}, // 64
    {"entityAvatarCPUFlubberSpongeSponge", 2, 0x824019A8}, // 65
    {"entityAvatarCPUFlubberUnit", 2, 0x82401CE0}, // 66
    {"entityAvatarCPUFlubberFall", 2, 0x82400DD8}, // 67
    {"entityAvatarCPUGamePlayCreatorLocator", 2, 0x824021C8}, // 68
    {"entityAvatarCPULift", 2, 0x824031E0}, // 69
    {"entityAvatarCPUSpinningDisk", 2, 0x82403BB0}, // 70
    {"entityAvatarIncidentalSwarm", 2, 0x82404F08}, // 71
    {"entityAvatarIncidentalButterfly", 2, 0x82403F90}, // 72
    {"entityAvatarJiggyFrame", 2, 0x824060C0}, // 73
    {"entityAvatarNuttyAcresBomb", 2, 0x824079E8}, // 74
    {"entityAvatarNuttyAcresCoconutCocoon", 2, 0x82407E80}, // 75
    {"entityAvatarNuttyAcresFireball", 2, 0x824098D0}, // 76
    {"entityAvatarNuttyAcresMrPatch", 2, 0x8240A748}, // 77
    {"entityAvatarPitStop", 2, 0x8240CDD0}, // 78
    {"entityAvatarPortal", 2, 0x8240D0F8}, // 79
    {"entityAvatarProjectile", 2, 0x82412110}, // 80
    {"entityAvatarProjectileEgg", 80, 0x82413818}, // 81
    {"entityAvatarProjectileEmp", 80, 0x82414108}, // 82
    {"entityAvatarProjectileCitrusSlick", 80, 0x82411DB0}, // 83
    {"entityAvatarProjectileClockworkKazooie", 80, 0x82412268}, // 84
    {"entityAvatarProjectileFreezeezy", 80, 0x82414468}, // 85
    {"entityAvatarProjectileGrenade", 80, 0x82415420}, // 86
    {"entityAvatarProjectileGruntbotSpawner", 80, 0x82415940}, // 87
    {"entityAvatarProjectileLaser", 80, 0x82415B58}, // 88
    {"entityAvatarProjectileLiquidSquirter", 80, 0x824160D0}, // 89
    {"entityAvatarProjectileMumboBombo", 80, 0x824163E0}, // 90
    {"entityAvatarProjectileRustbin", 80, 0x82418250}, // 91
    {"entityAvatarProjectileTorpedile", 80, 0x82419450}, // 92
    {"entityAvatarProjectileWeldarsBreath", 80, 0x8241A030}, // 93
    {"entityAvatarShowDownTownCrane", 2, 0x8224CEE0}, // 94
    {"entityAvatarShowDownTownCraneSmall", 2, 0x821E27E8}, // 95
    {"entityAvatarShowDownTownGhostCharacter", 2, 0x82235280}, // 96
    {"entityAvatarShowDownTownJiggyBank", 2, 0x82223DC8}, // 97
    {"entityAvatarShowDownTownJiggyTamperer", 2, 0x82244DA0}, // 98
    {"entityAvatarShowDownTownJigOVend", 2, 0x8221E620}, // 99
    {"entityAvatarShowDownTownLaserGate", 2, 0x8223C300}, // 100
    {"entityAvatarShowDownTownLockup", 2, 0x821F0158}, // 101
    {"entityAvatarShowDownTownLOGsPalace", 2, 0x8224AD58}, // 102
    {"entityAvatarShowDownTownPoliceSpawner", 14, 0x82226478}, // 103
    {"entityAvatarShowDownTownSafeHouse", 2, 0x821ED0A8}, // 104
    {"entityAvatarShowDownTownWarpPad", 2, 0x82426070}, // 105
    {"entityAvatarSpinbad", 2, 0x8242B078}, // 106
    {"entityAvatarSpecospy", 2, 0x824289F0}, // 107
    {"entityAvatarSphereDock", 2, 0x8222D230}, // 108
    {"entityAvatarSpiralMountainDumpster", 2, 0x8226E288}, // 109
    {"entityAvatarSpiralMountainHoneyComb", 13, 0x8242BA20}, // 110
    {"entityAvatarTerroriumFloatberrySeed", 2, 0x8242C688}, // 111
    {"entityAvatarTerroriumFlowerHead", 2, 0x8242D6A0}, // 112
    {"entityAvatarTerroriumFungusBall", 2, 0x8242DC58}, // 113
    {"entityAvatarTerroriumLiquidSquirter", 2, 0x8242E040}, // 114
    {"entityAvatarTerroriumButton", 2, 0x8242BE80}, // 115
    {"entityAvatarTerroriumRotator", 2, 0x8242E4A8}, // 116
    {"entityAvatarTerroriumMudMonster", 43, 0x8242E2B0}, // 117
    {"entityAvatarTimedGate", 2, 0x82232978}, // 118
    {"entityAvatarVehicleGenerator", 2, 0x8242EFE0}, // 119
    {"entityAvatarWaterDetector", 2, 0x8242F948}, // 120
    {"entityAvatarWeightSwitch", 2, 0x8242FB70}, // 121
    {"entityAvatarWorldOfSportDartboardPlatform", 2, 0x824312F8}, // 122
    {"entityAvatarWorldOfSportDomino", 2, 0x824335B8}, // 123
    {"entityAvatarWorldOfSportHoop", 2, 0x82433A20}, // 124
    {"entityAvatarWorldOfSportHurdle", 2, 0x82434CF0}, // 125
    {"entityAvatarWorldOfSportBallCover", 2, 0x82430B00}, // 126
    {"entityAvatarWorldOfSportPizzaStall", 2, 0x82435528}, // 127
    {"entityAvatarWorldOfSportRostrum", 2, 0x82435B80}, // 128
    {"entityAvatarWorldOfSportScoreboard", 2, 0x82436328}, // 129
    {"entityAvatarWorldOfSportSumoBlock", 2, 0x82436B70}, // 130
    {"entityAvatarComponentCrate", 2, 0x8220B8B0}, // 131
    {"entityBodyCamera", 38, 0x82436D60}, // 132
    {"entityBodyHuman", 38, 0x82436F58}, // 133
    {"entityMindHuman", 7, 0x8243BDB0}, // 134
    {"entityMindPlayer", 7, 0x8243C7B8}, // 135
    {"entityMoveKnockDown", 10, 0x821C11C8}, // 136
    {"entityMoveXZGravityEx", 10, 0x82205BE0}, // 137
    {"entityStateAnim2Stand", 9, 0x822301A0}, // 138
    {"entityStateAnim2TreadWater", 9, 0x82452468}, // 139
    {"entityStateAttack", 9, 0x82452CD0}, // 140
    {"entityStateAttackVehicle", 9, 0x824540E0}, // 141
    {"entityStateClimbPole", 9, 0x82454850}, // 142
    {"entityStateCoast", 9, 0x8226E218}, // 143
    {"entityStateDialog", 9, 0x82455E08}, // 144
    {"entityStateDie", 9, 0x82456098}, // 145
    {"entityStateDisableGadgets", 9, 0x824567E0}, // 146
    {"entityStateDive", 9, 0x824570B0}, // 147
    {"entityStateDizzy", 9, 0x82457750}, // 148
    {"entityStateDriveBuggy", 9, 0x82206C40}, // 149
    {"entityStateDriveVehicle", 9, 0x82205278}, // 150
    {"entityStateEat", 9, 0x8245E820}, // 151
    {"entityStateExplode", 9, 0x8245EC58}, // 152
    {"entityStateFall", 9, 0x8245EF40}, // 153
    {"entityStateFlip", 9, 0x8245F698}, // 154
    {"entityStateFlipped", 9, 0x8245FCD8}, // 155
    {"entityStateFly", 9, 0x824600A0}, // 156
    {"entityStateFlyback", 9, 0x82460E50}, // 157
    {"entityStateFlyStill", 9, 0x82461708}, // 158
    {"entityStateFrozen", 9, 0x82461A78}, // 159
    {"entityStateGetUp", 9, 0x82462070}, // 160
    {"entityStateHidden", 9, 0x82462578}, // 161
    {"entityStateHit", 9, 0x82462798}, // 162
    {"entityStateHitFreeze", 9, 0x82462B90}, // 163
    {"entityStateIdle", 9, 0x821D49F8}, // 164
    {"entityStateIntoWater", 9, 0x824643E0}, // 165
    {"entityStateJump", 9, 0x82464A08}, // 166
    {"entityStateJumpAtVehicle", 9, 0x82465C30}, // 167
    {"entityStateJumpSlam", 9, 0x82466570}, // 168
    {"entityStateKnockDown", 9, 0x82467C68}, // 169
    {"entityStateLedgeGrab", 9, 0x82469B00}, // 170
    {"entityStatePinballBumper", 9, 0x8246A808}, // 171
    {"entityStatePush", 9, 0x8246B6B8}, // 172
    {"entityStateReorient", 9, 0x8246C568}, // 173
    {"entityStateRolling", 9, 0x8246CA70}, // 174
    {"entityStateSaveBlueprint", 9, 0x8246DF58}, // 175
    {"entityStateShoot", 9, 0x8246E370}, // 176
    {"entityStateSit", 9, 0x821BAED0}, // 177
    {"entityStateSkid", 9, 0x8246F1D8}, // 178
    {"entityStateSlide", 9, 0x8246FAA0}, // 179
    {"entityStateSpin", 9, 0x82264C08}, // 180
    {"entityStateStand", 9, 0x8222E300}, // 181
    {"entityStateSuckOrBlow", 9, 0x82472018}, // 182
    {"entityStateSuckUp", 9, 0x82473018}, // 183
    {"entityStateSummonVehicle", 9, 0x824734D8}, // 184
    {"entityStateSwim", 9, 0x82474010}, // 185
    {"entityStateSwimStill", 9, 0x824747D8}, // 186
    {"entityStateSwimSurface", 9, 0x824751C0}, // 187
    {"entityStateTakeOff", 9, 0x82475A58}, // 188
    {"entityStateTightRope", 9, 0x824763C8}, // 189
    {"entityStateTreadWater", 9, 0x82477650}, // 190
    {"entityStateTurn", 9, 0x82478058}, // 191
    {"entityStateWalk", 9, 0x821F38D0}, // 192
    {"entityStateWhirlwind", 9, 0x82479F68}, // 193
    {"entityStateWrenchIt", 9, 0x8247A8E0}, // 194
    {"entityStrategyBroomstick", 39, 0x8247B7C0}, // 195
    {"entityStrategyCoaster", 39, 0x821F4278}, // 196
    {"entityStrategyCollector", 39, 0x8247D600}, // 197
    {"entityStrategyFatOaf", 39, 0x8247DDF8}, // 198
    {"entityStrategyFortress", 39, 0x8247F068}, // 199
    {"entityStrategyGruntbot", 39, 0x8247F7C8}, // 200
    {"entityStrategyGruntbotCharger", 200, 0x82482700}, // 201
    {"entityStrategyGruntbotExploder", 200, 0x824827B8}, // 202
    {"entityStrategyGruntbotGoalkeeper", 200, 0x82482E20}, // 203
    {"entityStrategyGruntbotJinjoCombat", 200, 0x82483448}, // 204
    {"entityStrategyGruntbotMrPatch", 207, 0x82483F38}, // 205
    {"entityStrategyGruntbotMine", 200, 0x82483BB0}, // 206
    {"entityStrategyGruntbotNudger", 200, 0x82484168}, // 207
    {"entityStrategyGruntbotRuster", 200, 0x82485040}, // 208
    {"entityStrategyGruntbotSaveOurStatue", 207, 0x824852A8}, // 209
    {"entityStrategyGruntbotScoffer", 200, 0x82485928}, // 210
    {"entityStrategyGruntbotStealer", 200, 0x82486298}, // 211
    {"entityStrategyGruntbotSwallower", 200, 0x82486A48}, // 212
    {"entityStrategyGruntbotWeightModifier", 200, 0x82486AF8}, // 213
    {"entityStrategyGrunty", 39, 0x821D2900}, // 214
    {"entityStrategyGunner", 39, 0x82487938}, // 215
    {"entityStrategyJinjo", 39, 0x82487D50}, // 216
    {"entityStrategyJogger", 39, 0x82236978}, // 217
    {"entityStrategyMinjo", 39, 0x82489998}, // 218
    {"entityStrategyNineBall", 39, 0x8248A8A8}, // 219
    {"entityStrategyNPC", 39, 0x82231850}, // 220
    {"entityStrategyPassenger", 39, 0x8248CF78}, // 221
    {"entityStrategyPlayer", 39, 0x8248DA00}, // 222
    {"entityStrategyPolice", 39, 0x821F4DD0}, // 223
    {"entityStrategyRacer", 39, 0x82256AF0}, // 224
    {"entityStrategyRammer", 39, 0x82490878}, // 225
    {"entityStrategySidekick", 39, 0x821F4698}, // 226
    {"entityStrategySpringBreak", 39, 0x82491488}, // 227
    {"entityStrategySumo", 39, 0x82491FE8}, // 228
    {"entityStrategyTapOn", 39, 0x82492478}, // 229
    {"entityStrategyTestPathEngine", 39, 0x82494048}, // 230
    {"entityStrategyTestPC", 39, 0x82494460}, // 231
    {"entityStrategyTownsfolk", 39, 0x822317C0}, // 232
    {"entityPropsBanjolandClankerEye", 13, 0x8243EE00}, // 233
    {"entityPropsBanjolandSecurityCamera", 13, 0x8243F8D8}, // 234
    {"entityAvatarBanjolandChristmasTreeLight", 13, 0x823F3B98}, // 235
    {"entityPropsCollectable", 13, 0x82253320}, // 236
    {"entityPropsCPUChip", 13, 0x824401A0}, // 237
    {"entityPropsCPUFanUnit", 2, 0x82440880}, // 238
    {"entityPropsHover", 13, 0x82441558}, // 239
    {"entityPropsJiggy", 13, 0x82441E28}, // 240
    {"entityPropsNuttyAcresCookingEgg", 13, 0x824422F0}, // 241
    {"entityPropsNuttyAcresStatue", 13, 0x82442B58}, // 242
    {"entityPropsRespawner", 13, 0x82442CE0}, // 243
    {"entityPropsTarget", 13, 0x82442EF0}, // 244
    {"entityPropsTerroriumGerm", 13, 0x824434A0}, // 245
    {"entityPropsTestTrackHurdle", 2, 0x82443B38}, // 246
    {"entitySceneControlEditVehicle", 3, 0x824507F0}, // 247
    {"entitySceneControlFrontend", 3, 0x82450A20}, // 248
    {"entitySceneControlViewReplay", 3, 0x82450E58}, // 249
    {"entityUiMainMenu", 12, 0x82497110}, // 250
    {"entitySceneControlBanjoXCourseController", 3, 0x82443D98}, // 251
    {"entitySceneControlBanjoXCredits", 3, 0x824446E8}, // 252
    {"entitySceneControlBanjoXGateController", 3, 0x82445AB8}, // 253
    {"entitySceneControlBanjoXHouseInterior", 3, 0x82446920}, // 254
    {"entitySceneControlBanjoXKlungoPong", 3, 0x82447998}, // 255
    {"entitySceneControlBanjoXKlungosArcade", 3, 0x824485B0}, // 256
    {"entitySceneControlBanjoXKlungosDLC", 3, 0x8244D758}, // 257
    {"entitySceneControlBanjoXJinjoController", 3, 0x824472C8}, // 258
    {"entitySceneControlBanjoXPolice", 3, 0x82243280}, // 259
    {"entitySceneControlBanjoXScriptLauncher", 3, 0x8244E960}, // 260
    {"entitySceneControlBanjoXShowDownTown", 3, 0x821C7A38}, // 261
    {"entitySceneControlBanjoXStartScreen", 3, 0x82275020}, // 262
    {"entitySceneControlBanjoXStartScreenButtonHandler", 3, 0x821B1360}, // 263
    {"entitySceneControlBanjoXWater", 3, 0x824505F0}, // 264
    {"entitySceneControlSpiralMountFatBanjo", 3, 0x82450B20}, // 265
    {"rope", 2, 0x824F67F8}, // 266
    {"vehicle", 2, 0x825D9710}, // 267
    {"vehicleBlock", 1, 0x826077A8}, // 268
    {"vehicleBlockAircushion", 268, 0x825FED68}, // 269
    {"vehicleBlockBalloon", 268, 0x82600F98}, // 270
    {"vehicleBlockContainer", 268, 0x82607DE8}, // 271
    {"vehicleBlockEngine", 268, 0x8260D060}, // 272
    {"vehicleBlockJetEngine", 268, 0x8260FF90}, // 273
    {"vehicleBlockSail", 268, 0x8261A268}, // 274
    {"vehicleBlockSeat", 268, 0x8261B328}, // 275
    {"vehicleBlockTowbar", 268, 0x82621C40}, // 276
    {"vehicleBlockVacomatic", 268, 0x82623198}, // 277
    {"vehicleBlockWeapon", 268, 0x82625018}, // 278
    {"vehicleBlockWheel", 268, 0x826296B0}, // 279
    {"vehicleBlockWing", 268, 0x8262AED0}, // 280
    {"vehicleBlockStickyBall", 268, 0x826201B8}, // 281
    {"vehicleBlockGyroscope", 268, 0x8260E9B0}, // 282
    {"vehicleBlockEjectorSeat", 268, 0x8260B7F8}, // 283
    {"vehicleBlockLiquidSquirter", 268, 0x82614298}, // 284
    {"vehicleBlockReplenisher", 268, 0x82618B20}, // 285
    {"vehicleBlockChameleon", 268, 0x826069A8}, // 286
    {"vehicleBlockRobofix", 268, 0x826199D0}, // 287
    {"vehicleBlockSpecospy", 268, 0x8261D9C0}, // 288
    {"vehicleBlockAerial", 268, 0x825FDF20}, // 289
    {"vehicleBlockHorn", 268, 0x8260F790}, // 290
    {"vehicleBlockStereo", 268, 0x8261F8C0}, // 291
    {"vehicleBlockEnergyShield", 268, 0x8260C270}, // 292
    {"vehicleBlockSmokeSphere", 268, 0x8261C9E0}, // 293
    {"vehicleBlockSpring", 268, 0x8261EE00}, // 294
    {"vehicleBlockBlower", 268, 0x826026F0}, // 295
    {"vehicleBlockSelfDestruct", 268, 0x8261BD80}, // 296
    {"vehicleBlockArmour", 268, 0x82600750}, // 297
    {"vehicleBlockRam", 268, 0x82617560}, // 298
    {"vehicleBlockDetacher", 268, 0x8260A0A8}, // 299
    {"vehicleBlockAutopilot", 268, 0x82600EA8}, // 300
    {"vehicleBlockWeight", 268, 0x82628E38}, // 301
    {"vehicleBlockRemoteControl", 268, 0x82618A18}, // 302
    {"vehicleBlockSpotlight", 268, 0x8261E888}, // 303
    {"vehicleBlockLogOlympicTorch", 268, 0x826152B8}, // 304
    {"vehicleBlockBootInABox", 268, 0x826040B8}, // 305
    {"vehicleBlockBuffer", 268, 0x826059D0}, // 306
    {"vehicleBlockSpoiler", 268, 0x8261E798}, // 307
    {"vehicleBlockConnector", 268, 0x82607990}, // 308
    {"vehicleBlockAccessory", 268, 0x825FBB10}, // 309
    {"vehicleBlockFuel", 268, 0x8260DB50}, // 310
    {"vehicleBlockAmmo", 268, 0x825FF8F0}, // 311
};

const ObjectTypeBlock kGameObjectTypeBlock = {kGameObjectTypes, 276, 36, 312}; // 0x82147F68

// The block a type falls in: g_baseObjectTypeBlock, then g_gameObjectTypeBlock; null when neither holds it.
const ObjectTypeBlock* BlockFor(int32_t type)
{
    if (type >= g_baseObjectTypeBlock.first && type < g_baseObjectTypeBlock.end)
        return &g_baseObjectTypeBlock;
    const ObjectTypeBlock* const next = g_gameObjectTypeBlock;
    if (!next || type < next->first || type >= next->end)
        return nullptr;
    return next;
}
} // namespace

ObjectTypeBlock g_baseObjectTypeBlock = {kBaseObjectTypes, 36, 0, 36}; // 0x82D99434
const ObjectTypeBlock* g_gameObjectTypeBlock;                          // 0x82D99444

// 0x8236A4C8. The Xbox reads through a null block for a type neither holds.
const char* ObjectType_Name(int32_t type)
{
    const ObjectTypeBlock* const block = BlockFor(type);
    return block->entries[type - block->first].name;
}

// 0x82245AB8
int32_t ObjectType_Parent(int32_t type)
{
    const ObjectTypeBlock* const block = BlockFor(type);
    return block->entries[type - block->first].parent;
}

const ObjectClass* ObjectClass_FromGetter(uint32_t getter)
{
    switch (getter)
    {
    case 0x82205278:
        return EntityStateDriveVehicle_GetClass();
    case 0x82205BE0:
        return EntityMoveXZGravityEx_GetClass();
    case 0x82206C40:
        return EntityStateDriveBuggy_GetClass();
    case 0x821B1360:
        return EntitySceneControlBanjoXStartScreenButtonHandler_GetClass();
    case 0x821BAED0:
        return EntityStateSit_GetClass();
    case 0x821C11C8:
        return EntityMoveKnockDown_GetClass();
    case 0x821C7A38:
        return EntitySceneControlBanjoXShowDownTown_GetClass();
    case 0x821D2900:
        return EntityStrategyGrunty_GetClass();
    case 0x821D49F8:
        return EntityStateIdle_GetClass();
    case 0x821E27E8:
        return EntityAvatarShowDownTownCraneSmall_GetClass();
    case 0x821E2FF0:
        return EntityAvatarCPUConsoleAccessHatch_GetClass();
    case 0x821ED0A8:
        return EntityAvatarShowDownTownSafeHouse_GetClass();
    case 0x821F0158:
        return EntityAvatarShowDownTownLockup_GetClass();
    case 0x821F38D0:
        return EntityStateWalk_GetClass();
    case 0x821F4278:
        return EntityStrategyCoaster_GetClass();
    case 0x821F4698:
        return EntityStrategySidekick_GetClass();
    case 0x821F4DD0:
        return EntityStrategyPolice_GetClass();
    case 0x8220B8B0:
        return EntityAvatarComponentCrate_GetClass();
    case 0x8220CFF8:
        return EntityAvatarBoltHead_GetClass();
    case 0x8221E620:
        return EntityAvatarShowDownTownJigOVend_GetClass();
    case 0x82223DC8:
        return EntityAvatarShowDownTownJiggyBank_GetClass();
    case 0x82226478:
        return EntityAvatarShowDownTownPoliceSpawner_GetClass();
    case 0x8222D230:
        return EntityAvatarSphereDock_GetClass();
    case 0x8222D960:
        return EntityAvatarBuggyPolice_GetClass();
    case 0x8222E300:
        return EntityStateStand_GetClass();
    case 0x822301A0:
        return EntityStateAnim2Stand_GetClass();
    case 0x822317C0:
        return EntityStrategyTownsfolk_GetClass();
    case 0x82231850:
        return EntityStrategyNPC_GetClass();
    case 0x82232978:
        return EntityAvatarTimedGate_GetClass();
    case 0x82235280:
        return EntityAvatarShowDownTownGhostCharacter_GetClass();
    case 0x82236978:
        return EntityStrategyJogger_GetClass();
    case 0x82238448:
        return EntityAvatarBlocker_GetClass();
    case 0x8223C300:
        return EntityAvatarShowDownTownLaserGate_GetClass();
    case 0x8223DEC0:
        return CameraModeGame_GetClass();
    case 0x82243280:
        return EntitySceneControlBanjoXPolice_GetClass();
    case 0x82244DA0:
        return EntityAvatarShowDownTownJiggyTamperer_GetClass();
    case 0x8224AD58:
        return EntityAvatarShowDownTownLOGsPalace_GetClass();
    case 0x8224CEE0:
        return EntityAvatarShowDownTownCrane_GetClass();
    case 0x82253320:
        return EntityPropsCollectable_GetClass();
    case 0x82256AF0:
        return EntityStrategyRacer_GetClass();
    case 0x822603D0:
        return EntityAvatarBanjolandInfoPoint_GetClass();
    case 0x82264C08:
        return EntityStateSpin_GetClass();
    case 0x8226E218:
        return EntityStateCoast_GetClass();
    case 0x8226E288:
        return EntityAvatarSpiralMountainDumpster_GetClass();
    case 0x82275020:
        return EntitySceneControlBanjoXStartScreen_GetClass();
    case 0x822797D8:
        return ActorBody_GetClass();
    case 0x8227CCF8:
        return Actor_GetClass();
    case 0x8227DEC0:
        return ActorMind_GetClass();
    case 0x8227EA10:
        return ActorMove_GetClass();
    case 0x82281A10:
        return ActorState_GetClass();
    case 0x82281C60:
        return ActorStrategy_GetClass();
    case 0x8229D210:
        return Avatar_GetClass();
    case 0x822BAC98:
        return Background_GetClass();
    case 0x822C1A68:
        return CameraModeEditor_GetClass();
    case 0x822C7EC8:
        return CameraModeSpecialised_GetClass();
    case 0x822CB8E0:
        return CameraModeString_GetClass();
    case 0x822CC310:
        return CameraModeVehicle_GetClass();
    case 0x822CFC08:
        return CameraObj_GetClass();
    case 0x822EE178:
        return EntityAvatarActorGenerator_GetClass();
    case 0x822EF048:
        return EntityAvatarFxAnimEmitter_GetClass();
    case 0x822EF220:
        return EntityAvatarFxExplodeParts_GetClass();
    case 0x822EF480:
        return EntityAvatarFxMotionBlur_GetClass();
    case 0x822EF7B8:
        return EntityAvatarMiscAnimDelete_GetClass();
    case 0x822EF9A8:
        return EntityAvatarSimpleHits_GetClass();
    case 0x822EFAC0:
        return EntityMoveActuatorXYZnoG_GetClass();
    case 0x822F0118:
        return EntityMoveSpecOSpy_GetClass();
    case 0x822F0328:
        return EntityMoveXYZnoG_GetClass();
    case 0x822F0430:
        return EntityMoveXZGravity_GetClass();
    case 0x822F04F0:
        return EntitySceneControlBaddieAttack_GetClass();
    case 0x822F0AB0:
        return EntitySceneControlE3Demo_GetClass();
    case 0x822F1048:
        return EntitySceneControlFx_GetClass();
    case 0x822F16F0:
        return EntitySceneControlPropGenerator_GetClass();
    case 0x822F2410:
        return EntitySceneControlPropRespawner_GetClass();
    case 0x822F28D0:
        return EntitySceneControlRegionalLightsAnims_GetClass();
    case 0x822F2D48:
        return EntitySceneControlUI_GetClass();
    case 0x8236A360:
        return Obj_GetClass();
    case 0x8236F570:
        return Props_GetClass();
    case 0x82384A28:
        return SceneControlObj_GetClass();
    case 0x823AE4C0:
        return UiObj_GetClass();
    case 0x823CCAC8:
        return BanjoactorBody_GetClass();
    case 0x823CF830:
        return Banjoactor_GetClass();
    case 0x823D3E68:
        return BanjoactorStrategy_GetClass();
    case 0x823D4B20:
        return Banjobg_GetClass();
    case 0x823E7FE0:
        return Collectable_GetClass();
    case 0x823F1330:
        return EntityAvatarAchievementUnlocker_GetClass();
    case 0x823F1678:
        return EntityAvatarAirGate_GetClass();
    case 0x823F2360:
        return EntityAvatarBall_GetClass();
    case 0x823F3348:
        return EntityAvatarBanjolandCactus_GetClass();
    case 0x823F38C8:
        return EntityAvatarBanjolandCactusPlatform_GetClass();
    case 0x823F3B98:
        return EntityAvatarBanjolandChristmasTreeLight_GetClass();
    case 0x823F45F8:
        return EntityAvatarBanjolandLoggo_GetClass();
    case 0x823F4B30:
        return EntityAvatarBanjolandMansionPiece_GetClass();
    case 0x823F68A0:
        return EntityAvatarBanjolandTargetzan_GetClass();
    case 0x823F8420:
        return EntityAvatarBlimp_GetClass();
    case 0x823FA328:
        return EntityAvatarBreakableMonitor_GetClass();
    case 0x823FAA18:
        return EntityAvatarBuggy_GetClass();
    case 0x823FD190:
        return EntityAvatarBuggyBoat_GetClass();
    case 0x823FD780:
        return EntityAvatarBuggyCar_GetClass();
    case 0x823FDD08:
        return EntityAvatarBuggyPlane_GetClass();
    case 0x823FF030:
        return EntityAvatarBuggyTrain_GetClass();
    case 0x823FF668:
        return EntityAvatarContactDetector_GetClass();
    case 0x823FFEC0:
        return EntityAvatarCPUBrightnessControlUnit_GetClass();
    case 0x824001F8:
        return EntityAvatarCPUBugZapper_GetClass();
    case 0x82400DD8:
        return EntityAvatarCPUFlubberFall_GetClass();
    case 0x824010B8:
        return EntityAvatarCPUFlubberSponge_GetClass();
    case 0x824019A8:
        return EntityAvatarCPUFlubberSpongeSponge_GetClass();
    case 0x82401CE0:
        return EntityAvatarCPUFlubberUnit_GetClass();
    case 0x824021C8:
        return EntityAvatarCPUGamePlayCreatorLocator_GetClass();
    case 0x824031E0:
        return EntityAvatarCPULift_GetClass();
    case 0x82403BB0:
        return EntityAvatarCPUSpinningDisk_GetClass();
    case 0x82403F90:
        return EntityAvatarIncidentalButterfly_GetClass();
    case 0x82404F08:
        return EntityAvatarIncidentalSwarm_GetClass();
    case 0x824060C0:
        return EntityAvatarJiggyFrame_GetClass();
    case 0x824079E8:
        return EntityAvatarNuttyAcresBomb_GetClass();
    case 0x82407E80:
        return EntityAvatarNuttyAcresCoconutCocoon_GetClass();
    case 0x824098D0:
        return EntityAvatarNuttyAcresFireball_GetClass();
    case 0x8240A748:
        return EntityAvatarNuttyAcresMrPatch_GetClass();
    case 0x8240CDD0:
        return EntityAvatarPitStop_GetClass();
    case 0x8240D0F8:
        return EntityAvatarPortal_GetClass();
    case 0x82411DB0:
        return EntityAvatarProjectileCitrusSlick_GetClass();
    case 0x82412110:
        return EntityAvatarProjectile_GetClass();
    case 0x82412268:
        return EntityAvatarProjectileClockworkKazooie_GetClass();
    case 0x82413818:
        return EntityAvatarProjectileEgg_GetClass();
    case 0x82414108:
        return EntityAvatarProjectileEmp_GetClass();
    case 0x82414468:
        return EntityAvatarProjectileFreezeezy_GetClass();
    case 0x82415420:
        return EntityAvatarProjectileGrenade_GetClass();
    case 0x82415940:
        return EntityAvatarProjectileGruntbotSpawner_GetClass();
    case 0x82415B58:
        return EntityAvatarProjectileLaser_GetClass();
    case 0x824160D0:
        return EntityAvatarProjectileLiquidSquirter_GetClass();
    case 0x824163E0:
        return EntityAvatarProjectileMumboBombo_GetClass();
    case 0x82418250:
        return EntityAvatarProjectileRustbin_GetClass();
    case 0x82419450:
        return EntityAvatarProjectileTorpedile_GetClass();
    case 0x8241A030:
        return EntityAvatarProjectileWeldarsBreath_GetClass();
    case 0x82426070:
        return EntityAvatarShowDownTownWarpPad_GetClass();
    case 0x824289F0:
        return EntityAvatarSpecospy_GetClass();
    case 0x8242B078:
        return EntityAvatarSpinbad_GetClass();
    case 0x8242BA20:
        return EntityAvatarSpiralMountainHoneyComb_GetClass();
    case 0x8242BE80:
        return EntityAvatarTerroriumButton_GetClass();
    case 0x8242C688:
        return EntityAvatarTerroriumFloatberrySeed_GetClass();
    case 0x8242D6A0:
        return EntityAvatarTerroriumFlowerHead_GetClass();
    case 0x8242DC58:
        return EntityAvatarTerroriumFungusBall_GetClass();
    case 0x8242E040:
        return EntityAvatarTerroriumLiquidSquirter_GetClass();
    case 0x8242E2B0:
        return EntityAvatarTerroriumMudMonster_GetClass();
    case 0x8242E4A8:
        return EntityAvatarTerroriumRotator_GetClass();
    case 0x8242EFE0:
        return EntityAvatarVehicleGenerator_GetClass();
    case 0x8242F948:
        return EntityAvatarWaterDetector_GetClass();
    case 0x8242FB70:
        return EntityAvatarWeightSwitch_GetClass();
    case 0x82430B00:
        return EntityAvatarWorldOfSportBallCover_GetClass();
    case 0x824312F8:
        return EntityAvatarWorldOfSportDartboardPlatform_GetClass();
    case 0x824335B8:
        return EntityAvatarWorldOfSportDomino_GetClass();
    case 0x82433A20:
        return EntityAvatarWorldOfSportHoop_GetClass();
    case 0x82434CF0:
        return EntityAvatarWorldOfSportHurdle_GetClass();
    case 0x82435528:
        return EntityAvatarWorldOfSportPizzaStall_GetClass();
    case 0x82435B80:
        return EntityAvatarWorldOfSportRostrum_GetClass();
    case 0x82436328:
        return EntityAvatarWorldOfSportScoreboard_GetClass();
    case 0x82436B70:
        return EntityAvatarWorldOfSportSumoBlock_GetClass();
    case 0x82436D60:
        return EntityBodyCamera_GetClass();
    case 0x82436F58:
        return EntityBodyHuman_GetClass();
    case 0x8243BDB0:
        return EntityMindHuman_GetClass();
    case 0x8243C7B8:
        return EntityMindPlayer_GetClass();
    case 0x8243EE00:
        return EntityPropsBanjolandClankerEye_GetClass();
    case 0x8243F8D8:
        return EntityPropsBanjolandSecurityCamera_GetClass();
    case 0x824401A0:
        return EntityPropsCPUChip_GetClass();
    case 0x82440880:
        return EntityPropsCPUFanUnit_GetClass();
    case 0x82441558:
        return EntityPropsHover_GetClass();
    case 0x82441E28:
        return EntityPropsJiggy_GetClass();
    case 0x824422F0:
        return EntityPropsNuttyAcresCookingEgg_GetClass();
    case 0x82442B58:
        return EntityPropsNuttyAcresStatue_GetClass();
    case 0x82442CE0:
        return EntityPropsRespawner_GetClass();
    case 0x82442EF0:
        return EntityPropsTarget_GetClass();
    case 0x824434A0:
        return EntityPropsTerroriumGerm_GetClass();
    case 0x82443B38:
        return EntityPropsTestTrackHurdle_GetClass();
    case 0x82443D98:
        return EntitySceneControlBanjoXCourseController_GetClass();
    case 0x824446E8:
        return EntitySceneControlBanjoXCredits_GetClass();
    case 0x82445AB8:
        return EntitySceneControlBanjoXGateController_GetClass();
    case 0x82446920:
        return EntitySceneControlBanjoXHouseInterior_GetClass();
    case 0x824472C8:
        return EntitySceneControlBanjoXJinjoController_GetClass();
    case 0x82447998:
        return EntitySceneControlBanjoXKlungoPong_GetClass();
    case 0x824485B0:
        return EntitySceneControlBanjoXKlungosArcade_GetClass();
    case 0x8244D758:
        return EntitySceneControlBanjoXKlungosDLC_GetClass();
    case 0x8244E960:
        return EntitySceneControlBanjoXScriptLauncher_GetClass();
    case 0x824505F0:
        return EntitySceneControlBanjoXWater_GetClass();
    case 0x824507F0:
        return EntitySceneControlEditVehicle_GetClass();
    case 0x82450A20:
        return EntitySceneControlFrontend_GetClass();
    case 0x82450B20:
        return EntitySceneControlSpiralMountFatBanjo_GetClass();
    case 0x82450E58:
        return EntitySceneControlViewReplay_GetClass();
    case 0x82452468:
        return EntityStateAnim2TreadWater_GetClass();
    case 0x82452CD0:
        return EntityStateAttack_GetClass();
    case 0x824540E0:
        return EntityStateAttackVehicle_GetClass();
    case 0x82454850:
        return EntityStateClimbPole_GetClass();
    case 0x82455E08:
        return EntityStateDialog_GetClass();
    case 0x82456098:
        return EntityStateDie_GetClass();
    case 0x824567E0:
        return EntityStateDisableGadgets_GetClass();
    case 0x824570B0:
        return EntityStateDive_GetClass();
    case 0x82457750:
        return EntityStateDizzy_GetClass();
    case 0x8245E820:
        return EntityStateEat_GetClass();
    case 0x8245EC58:
        return EntityStateExplode_GetClass();
    case 0x8245EF40:
        return EntityStateFall_GetClass();
    case 0x8245F698:
        return EntityStateFlip_GetClass();
    case 0x8245FCD8:
        return EntityStateFlipped_GetClass();
    case 0x824600A0:
        return EntityStateFly_GetClass();
    case 0x82460E50:
        return EntityStateFlyback_GetClass();
    case 0x82461708:
        return EntityStateFlyStill_GetClass();
    case 0x82461A78:
        return EntityStateFrozen_GetClass();
    case 0x82462070:
        return EntityStateGetUp_GetClass();
    case 0x82462578:
        return EntityStateHidden_GetClass();
    case 0x82462798:
        return EntityStateHit_GetClass();
    case 0x82462B90:
        return EntityStateHitFreeze_GetClass();
    case 0x824643E0:
        return EntityStateIntoWater_GetClass();
    case 0x82464A08:
        return EntityStateJump_GetClass();
    case 0x82465C30:
        return EntityStateJumpAtVehicle_GetClass();
    case 0x82466570:
        return EntityStateJumpSlam_GetClass();
    case 0x82467C68:
        return EntityStateKnockDown_GetClass();
    case 0x82469B00:
        return EntityStateLedgeGrab_GetClass();
    case 0x8246A808:
        return EntityStatePinballBumper_GetClass();
    case 0x8246B6B8:
        return EntityStatePush_GetClass();
    case 0x8246C568:
        return EntityStateReorient_GetClass();
    case 0x8246CA70:
        return EntityStateRolling_GetClass();
    case 0x8246DF58:
        return EntityStateSaveBlueprint_GetClass();
    case 0x8246E370:
        return EntityStateShoot_GetClass();
    case 0x8246F1D8:
        return EntityStateSkid_GetClass();
    case 0x8246FAA0:
        return EntityStateSlide_GetClass();
    case 0x82472018:
        return EntityStateSuckOrBlow_GetClass();
    case 0x82473018:
        return EntityStateSuckUp_GetClass();
    case 0x824734D8:
        return EntityStateSummonVehicle_GetClass();
    case 0x82474010:
        return EntityStateSwim_GetClass();
    case 0x824747D8:
        return EntityStateSwimStill_GetClass();
    case 0x824751C0:
        return EntityStateSwimSurface_GetClass();
    case 0x82475A58:
        return EntityStateTakeOff_GetClass();
    case 0x824763C8:
        return EntityStateTightRope_GetClass();
    case 0x82477650:
        return EntityStateTreadWater_GetClass();
    case 0x82478058:
        return EntityStateTurn_GetClass();
    case 0x82479F68:
        return EntityStateWhirlwind_GetClass();
    case 0x8247A8E0:
        return EntityStateWrenchIt_GetClass();
    case 0x8247B7C0:
        return EntityStrategyBroomstick_GetClass();
    case 0x8247D600:
        return EntityStrategyCollector_GetClass();
    case 0x8247DDF8:
        return EntityStrategyFatOaf_GetClass();
    case 0x8247F068:
        return EntityStrategyFortress_GetClass();
    case 0x8247F7C8:
        return EntityStrategyGruntbot_GetClass();
    case 0x82482700:
        return EntityStrategyGruntbotCharger_GetClass();
    case 0x824827B8:
        return EntityStrategyGruntbotExploder_GetClass();
    case 0x82482E20:
        return EntityStrategyGruntbotGoalkeeper_GetClass();
    case 0x82483448:
        return EntityStrategyGruntbotJinjoCombat_GetClass();
    case 0x82483BB0:
        return EntityStrategyGruntbotMine_GetClass();
    case 0x82483F38:
        return EntityStrategyGruntbotMrPatch_GetClass();
    case 0x82484168:
        return EntityStrategyGruntbotNudger_GetClass();
    case 0x82485040:
        return EntityStrategyGruntbotRuster_GetClass();
    case 0x824852A8:
        return EntityStrategyGruntbotSaveOurStatue_GetClass();
    case 0x82485928:
        return EntityStrategyGruntbotScoffer_GetClass();
    case 0x82486298:
        return EntityStrategyGruntbotStealer_GetClass();
    case 0x82486A48:
        return EntityStrategyGruntbotSwallower_GetClass();
    case 0x82486AF8:
        return EntityStrategyGruntbotWeightModifier_GetClass();
    case 0x82487938:
        return EntityStrategyGunner_GetClass();
    case 0x82487D50:
        return EntityStrategyJinjo_GetClass();
    case 0x82489998:
        return EntityStrategyMinjo_GetClass();
    case 0x8248A8A8:
        return EntityStrategyNineBall_GetClass();
    case 0x8248CF78:
        return EntityStrategyPassenger_GetClass();
    case 0x8248DA00:
        return EntityStrategyPlayer_GetClass();
    case 0x82490878:
        return EntityStrategyRammer_GetClass();
    case 0x82491488:
        return EntityStrategySpringBreak_GetClass();
    case 0x82491FE8:
        return EntityStrategySumo_GetClass();
    case 0x82492478:
        return EntityStrategyTapOn_GetClass();
    case 0x82494048:
        return EntityStrategyTestPathEngine_GetClass();
    case 0x82494460:
        return EntityStrategyTestPC_GetClass();
    case 0x82497110:
        return EntityUiMainMenu_GetClass();
    case 0x824F67F8:
        return Rope_GetClass();
    case 0x825D9710:
        return Vehicle_GetClass();
    case 0x825FBB10:
        return VehicleBlockAccessory_GetClass();
    case 0x825FDF20:
        return VehicleBlockAerial_GetClass();
    case 0x825FED68:
        return VehicleBlockAircushion_GetClass();
    case 0x825FF8F0:
        return VehicleBlockAmmo_GetClass();
    case 0x82600750:
        return VehicleBlockArmour_GetClass();
    case 0x82600EA8:
        return VehicleBlockAutopilot_GetClass();
    case 0x82600F98:
        return VehicleBlockBalloon_GetClass();
    case 0x826026F0:
        return VehicleBlockBlower_GetClass();
    case 0x826040B8:
        return VehicleBlockBootInABox_GetClass();
    case 0x826059D0:
        return VehicleBlockBuffer_GetClass();
    case 0x826069A8:
        return VehicleBlockChameleon_GetClass();
    case 0x826077A8:
        return VehicleBlock_GetClass();
    case 0x82607990:
        return VehicleBlockConnector_GetClass();
    case 0x82607DE8:
        return VehicleBlockContainer_GetClass();
    case 0x8260A0A8:
        return VehicleBlockDetacher_GetClass();
    case 0x8260B7F8:
        return VehicleBlockEjectorSeat_GetClass();
    case 0x8260C270:
        return vehicleBlockEnergyShield_GetClass();
    case 0x8260D060:
        return VehicleBlockEngine_GetClass();
    case 0x8260DB50:
        return VehicleBlockFuel_GetClass();
    case 0x8260E9B0:
        return VehicleBlockGyroscope_GetClass();
    case 0x8260F790:
        return VehicleBlockHorn_GetClass();
    case 0x8260FF90:
        return VehicleBlockJetEngine_GetClass();
    case 0x82614298:
        return VehicleBlockLiquidSquirter_GetClass();
    case 0x826152B8:
        return VehicleBlockLogOlympicTorch_GetClass();
    case 0x82617560:
        return VehicleBlockRam_GetClass();
    case 0x82618A18:
        return VehicleBlockRemoteControl_GetClass();
    case 0x82618B20:
        return VehicleBlockReplenisher_GetClass();
    case 0x826199D0:
        return VehicleBlockRobofix_GetClass();
    case 0x8261A268:
        return VehicleBlockSail_GetClass();
    case 0x8261B328:
        return VehicleBlockSeat_GetClass();
    case 0x8261BD80:
        return VehicleBlockSelfDestruct_GetClass();
    case 0x8261C9E0:
        return VehicleBlockSmokeSphere_GetClass();
    case 0x8261D9C0:
        return VehicleBlockSpecospy_GetClass();
    case 0x8261E798:
        return VehicleBlockSpoiler_GetClass();
    case 0x8261E888:
        return VehicleBlockSpotlight_GetClass();
    case 0x8261EE00:
        return VehicleBlockSpring_GetClass();
    case 0x8261F8C0:
        return VehicleBlockStereo_GetClass();
    case 0x826201B8:
        return VehicleBlockStickyBall_GetClass();
    case 0x82621C40:
        return VehicleBlockTowbar_GetClass();
    case 0x82623198:
        return VehicleBlockVacomatic_GetClass();
    case 0x82625018:
        return VehicleBlockWeapon_GetClass();
    case 0x82628E38:
        return VehicleBlockWeight_GetClass();
    case 0x826296B0:
        return VehicleBlockWheel_GetClass();
    case 0x8262AED0:
        return VehicleBlockWing_GetClass();
    default:
        return nullptr;
    }
}

// 0x82245958. Runs the type's class getter; the Xbox reads through a null block for a type neither holds.
const ObjectClass* ObjectType_Class(int32_t type)
{
    const ObjectTypeBlock* const block = BlockFor(type);
    return ObjectClass_FromGetter(block->entries[type - block->first].getterAddress);
}

// 0x8236A528. strcmp on unsigned bytes.
int ObjectTypes_CompareNames(const void* a, const void* b)
{
    const auto* left = reinterpret_cast<const unsigned char*>(static_cast<const ObjectTypeIndexEntry*>(a)->name);
    const auto* right = reinterpret_cast<const unsigned char*>(static_cast<const ObjectTypeIndexEntry*>(b)->name);
    while (*left == *right)
    {
        if (*left == '\0')
            return 0;
        ++left;
        ++right;
    }
    return *left - *right;
}

// 0x8236A3B8. Links the second block, then indexes both blocks' names, sorted; unk08 is left as allocated.
void ObjectTypes_BuildIndex()
{
    g_gameObjectTypeBlock = &kGameObjectTypeBlock;
    const int32_t count = g_baseObjectTypeBlock.count + 276;
    auto* index = static_cast<ObjectTypeIndexEntry*>(Mem_Alloc(sizeof(ObjectTypeIndexEntry) * count));
    g_objectTypeIndex = index;

    ObjectTypeIndexEntry* out = index;
    for (int32_t i = 0; i < g_baseObjectTypeBlock.end - g_baseObjectTypeBlock.first; ++i, ++out)
    {
        out->name = g_baseObjectTypeBlock.entries[i].name;
        out->type = i;
    }
    for (int32_t i = 0; i < 276; ++i, ++out)
    {
        out->name = kGameObjectTypes[i].name;
        out->type = i + 36;
    }
    g_objectTypeIndexCount = count;
    Sort_Elements(index, count, sizeof(ObjectTypeIndexEntry), ObjectTypes_CompareNames);
}
