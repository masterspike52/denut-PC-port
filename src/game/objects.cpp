#include "game/objects.h"

#include <cmath>
#include <cstring>
#include <iterator>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/entity_math.h"
#include "game/game_globals.h"
#include "game/level_elements.h"
#include "game/multiplayer.h"
#include "game/net_linked_object.h"
#include "game/network_enum.h"
#include "scripting/scripts.h"

ObjectTypeIndexEntry* g_objectTypeIndex;     // 0x82D99448
int32_t g_objectTypeIndexCount;              // 0x82D9944C
const char* g_nullObjectTag = "objTag_Null"; // 0x82D99450

const char* const kObjectTags[448] = { // 0x82D99454
    "objTag_Actor",
    "objTag_Actor_Cameron",
    "objTag_Avatar",
    "objTag_Avatar_Fx_AnimEmitter",
    "objTag_Avatar_Fx_BurnUp",
    "objTag_Avatar_Fx_Explode",
    "objTag_Avatar_Fx_MotionBlur",
    "objTag_Background",
    "objTag_BanjoX_Actor_Banjo",
    "objTag_BanjoX_Actor_BanjoFat",
    "objTag_BanjoX_Actor_Blubber",
    "objTag_BanjoX_Actor_Boggy",
    "objTag_BanjoX_Actor_Boggy2",
    "objTag_BanjoX_Actor_BoggyKidGroggy",
    "objTag_BanjoX_Actor_BoggyKidMoggy",
    "objTag_BanjoX_Actor_BoggyKidSoggy",
    "objTag_BanjoX_Actor_Bottles",
    "objTag_BanjoX_Actor_Cameron",
    "objTag_BanjoX_Actor_GruntbotBlower1",
    "objTag_BanjoX_Actor_GruntbotBlower2",
    "objTag_BanjoX_Actor_GruntbotBlower3",
    "objTag_BanjoX_Actor_GruntbotBlower4",
    "objTag_BanjoX_Actor_GruntbotBlower5",
    "objTag_BanjoX_Actor_GruntbotBouncer1",
    "objTag_BanjoX_Actor_GruntbotBouncer2",
    "objTag_BanjoX_Actor_GruntbotBouncer3",
    "objTag_BanjoX_Actor_GruntbotBouncer4",
    "objTag_BanjoX_Actor_GruntbotBouncer5",
    "objTag_BanjoX_Actor_GruntbotCharger1",
    "objTag_BanjoX_Actor_GruntbotCharger2",
    "objTag_BanjoX_Actor_GruntbotCharger3",
    "objTag_BanjoX_Actor_GruntbotCharger4",
    "objTag_BanjoX_Actor_GruntbotCharger5",
    "objTag_BanjoX_Actor_GruntbotDisabler1",
    "objTag_BanjoX_Actor_GruntbotDisabler2",
    "objTag_BanjoX_Actor_GruntbotDisabler3",
    "objTag_BanjoX_Actor_GruntbotDisabler4",
    "objTag_BanjoX_Actor_GruntbotDisabler5",
    "objTag_BanjoX_Actor_GruntbotDropper1",
    "objTag_BanjoX_Actor_GruntbotDropper2",
    "objTag_BanjoX_Actor_GruntbotDropper3",
    "objTag_BanjoX_Actor_GruntbotDropper4",
    "objTag_BanjoX_Actor_GruntbotDropper5",
    "objTag_BanjoX_Actor_GruntbotExploder1",
    "objTag_BanjoX_Actor_GruntbotExploder2",
    "objTag_BanjoX_Actor_GruntbotExploder3",
    "objTag_BanjoX_Actor_GruntbotExploder4",
    "objTag_BanjoX_Actor_GruntbotExploder5",
    "objTag_BanjoX_Actor_GruntbotGenerator1",
    "objTag_BanjoX_Actor_GruntbotGenerator2",
    "objTag_BanjoX_Actor_GruntbotGenerator3",
    "objTag_BanjoX_Actor_GruntbotGenerator4",
    "objTag_BanjoX_Actor_GruntbotGenerator5",
    "objTag_BanjoX_Actor_GruntbotJinjoCombat_BanjoLand1",
    "objTag_BanjoX_Actor_GruntbotJinjoCombat_BanjoLand2",
    "objTag_BanjoX_Actor_GruntbotJinjoCombat_Cpu1",
    "objTag_BanjoX_Actor_GruntbotJinjoCombat_Cpu2",
    "objTag_BanjoX_Actor_GruntbotJinjoCombat_NuttyAcres1",
    "objTag_BanjoX_Actor_GruntbotJinjoCombat_NuttyAcres2",
    "objTag_BanjoX_Actor_GruntbotJinjoCombat_Terrorium1",
    "objTag_BanjoX_Actor_GruntbotJinjoCombat_Terrorium2",
    "objTag_BanjoX_Actor_GruntbotJinjoCombat_WeirdWest1",
    "objTag_BanjoX_Actor_GruntbotJinjoCombat_WeirdWest2",
    "objTag_BanjoX_Actor_GruntbotJinjoCombat_WorldOfSport1",
    "objTag_BanjoX_Actor_GruntbotJinjoCombat_WorldOfSport2",
    "objTag_BanjoX_Actor_GruntbotJinjoRace_Blue",
    "objTag_BanjoX_Actor_GruntbotJinjoRace_Green",
    "objTag_BanjoX_Actor_GruntbotJinjoRace_Orange",
    "objTag_BanjoX_Actor_GruntbotJinjoRace_Pink",
    "objTag_BanjoX_Actor_GruntbotJinjoRace_Red",
    "objTag_BanjoX_Actor_GruntbotJinjoRace_Yellow",
    "objTag_BanjoX_Actor_GruntbotLightener1",
    "objTag_BanjoX_Actor_GruntbotLightener2",
    "objTag_BanjoX_Actor_GruntbotLightener3",
    "objTag_BanjoX_Actor_GruntbotLightener4",
    "objTag_BanjoX_Actor_GruntbotLightener5",
    "objTag_BanjoX_Actor_GruntbotMine1",
    "objTag_BanjoX_Actor_GruntbotMine2",
    "objTag_BanjoX_Actor_GruntbotMine3",
    "objTag_BanjoX_Actor_GruntbotMine4",
    "objTag_BanjoX_Actor_GruntbotMine5",
    "objTag_BanjoX_Actor_GruntbotPossessor1",
    "objTag_BanjoX_Actor_GruntbotPossessor2",
    "objTag_BanjoX_Actor_GruntbotPossessor3",
    "objTag_BanjoX_Actor_GruntbotPossessor4",
    "objTag_BanjoX_Actor_GruntbotPossessor5",
    "objTag_BanjoX_Actor_GruntbotRuster1",
    "objTag_BanjoX_Actor_GruntbotRuster2",
    "objTag_BanjoX_Actor_GruntbotRuster3",
    "objTag_BanjoX_Actor_GruntbotRuster4",
    "objTag_BanjoX_Actor_GruntbotRuster5",
    "objTag_BanjoX_Actor_GruntbotScoffer1",
    "objTag_BanjoX_Actor_GruntbotScoffer2",
    "objTag_BanjoX_Actor_GruntbotScoffer3",
    "objTag_BanjoX_Actor_GruntbotScoffer4",
    "objTag_BanjoX_Actor_GruntbotScoffer5",
    "objTag_BanjoX_Actor_GruntbotShooter1",
    "objTag_BanjoX_Actor_GruntbotShooter2",
    "objTag_BanjoX_Actor_GruntbotShooter3",
    "objTag_BanjoX_Actor_GruntbotShooter4",
    "objTag_BanjoX_Actor_GruntbotShooter5",
    "objTag_BanjoX_Actor_GruntbotStandard1",
    "objTag_BanjoX_Actor_GruntbotStandard2",
    "objTag_BanjoX_Actor_GruntbotStandard3",
    "objTag_BanjoX_Actor_GruntbotStandard4",
    "objTag_BanjoX_Actor_GruntbotStandard5",
    "objTag_BanjoX_Actor_GruntbotStealer1",
    "objTag_BanjoX_Actor_GruntbotStealer2",
    "objTag_BanjoX_Actor_GruntbotStealer3",
    "objTag_BanjoX_Actor_GruntbotStealer4",
    "objTag_BanjoX_Actor_GruntbotStealer5",
    "objTag_BanjoX_Actor_GruntbotSucker1",
    "objTag_BanjoX_Actor_GruntbotSucker2",
    "objTag_BanjoX_Actor_GruntbotSucker3",
    "objTag_BanjoX_Actor_GruntbotSucker4",
    "objTag_BanjoX_Actor_GruntbotSucker5",
    "objTag_BanjoX_Actor_GruntbotSwallower1",
    "objTag_BanjoX_Actor_GruntbotSwallower2",
    "objTag_BanjoX_Actor_GruntbotSwallower3",
    "objTag_BanjoX_Actor_GruntbotSwallower4",
    "objTag_BanjoX_Actor_GruntbotSwallower5",
    "objTag_BanjoX_Actor_GruntbotTerroriumInvincibleBandit",
    "objTag_BanjoX_Actor_GruntbotWeighty1",
    "objTag_BanjoX_Actor_GruntbotWeighty2",
    "objTag_BanjoX_Actor_GruntbotWeighty3",
    "objTag_BanjoX_Actor_GruntbotWeighty4",
    "objTag_BanjoX_Actor_GruntbotWeighty5",
    "objTag_BanjoX_Actor_GruntbotWhirlwind1",
    "objTag_BanjoX_Actor_GruntbotWhirlwind2",
    "objTag_BanjoX_Actor_GruntbotWhirlwind3",
    "objTag_BanjoX_Actor_GruntbotWhirlwind4",
    "objTag_BanjoX_Actor_GruntbotWhirlwind5",
    "objTag_BanjoX_Actor_Grunty",
    "objTag_BanjoX_Actor_GruntysHead",
    "objTag_BanjoX_Actor_Humba",
    "objTag_BanjoX_Actor_JamJarsRadio",
    "objTag_BanjoX_Actor_Jinjo1",
    "objTag_BanjoX_Actor_Jinjo2",
    "objTag_BanjoX_Actor_Jinjo3",
    "objTag_BanjoX_Actor_Jinjo4",
    "objTag_BanjoX_Actor_Jinjo5",
    "objTag_BanjoX_Actor_Jinjo6",
    "objTag_BanjoX_Actor_Jolly",
    "objTag_BanjoX_Actor_Kazooie",
    "objTag_BanjoX_Actor_KingJingaling",
    "objTag_BanjoX_Actor_Klungo",
    "objTag_BanjoX_Actor_LOG",
    "objTag_BanjoX_Actor_Minion",
    "objTag_BanjoX_Actor_MrFit",
    "objTag_BanjoX_Actor_Mumbo",
    "objTag_BanjoX_Actor_Penguin",
    "objTag_BanjoX_Actor_Piddles",
    "objTag_BanjoX_Actor_PigPig",
    "objTag_BanjoX_Actor_Pikelet",
    "objTag_BanjoX_Actor_PikeletChair",
    "objTag_BanjoX_Actor_Police",
    "objTag_BanjoX_Actor_PoliceConstable",
    "objTag_BanjoX_Actor_PoliceSergeant",
    "objTag_BanjoX_Actor_PoliceUpgrade",
    "objTag_BanjoX_Actor_Rhino",
    "objTag_BanjoX_Actor_ShowdownTown_GhostPig",
    "objTag_BanjoX_Actor_ShowdownTown_Jinjo",
    "objTag_BanjoX_Actor_ShowdownTown_Minjo1",
    "objTag_BanjoX_Actor_ShowdownTown_Minjo2",
    "objTag_BanjoX_Actor_ShowdownTown_Minjo3",
    "objTag_BanjoX_Actor_ShowdownTown_Minjo4",
    "objTag_BanjoX_Actor_ShowdownTown_Minjo5",
    "objTag_BanjoX_Actor_ShowdownTown_Minjo6",
    "objTag_BanjoX_Actor_Termite",
    "objTag_BanjoX_Actor_Thomas",
    "objTag_BanjoX_Actor_WindUp_Alien",
    "objTag_BanjoX_Actor_WindUp_AlienBigEye",
    "objTag_BanjoX_Actor_WindUp_AlienHat",
    "objTag_BanjoX_Actor_WindUp_Ant",
    "objTag_BanjoX_Actor_WindUp_Bee",
    "objTag_BanjoX_Actor_WindUp_BirdBlue",
    "objTag_BanjoX_Actor_WindUp_BirdGreen",
    "objTag_BanjoX_Actor_WindUp_BirdRobin",
    "objTag_BanjoX_Actor_WindUp_Bull",
    "objTag_BanjoX_Actor_WindUp_Cockroach",
    "objTag_BanjoX_Actor_WindUp_Crab",
    "objTag_BanjoX_Actor_WindUp_DragonFly",
    "objTag_BanjoX_Actor_WindUp_Duck",
    "objTag_BanjoX_Actor_WindUp_Fish",
    "objTag_BanjoX_Actor_WindUp_FishPink",
    "objTag_BanjoX_Actor_WindUp_Germ",
    "objTag_BanjoX_Actor_WindUp_Mouse",
    "objTag_BanjoX_Actor_WindUp_MudMonster",
    "objTag_BanjoX_Actor_WindUp_Onion",
    "objTag_BanjoX_Actor_WindUp_Penguin",
    "objTag_BanjoX_Actor_WindUp_Rabbit",
    "objTag_BanjoX_Actor_WindUp_Virus",
    "objTag_BanjoX_Actor_WindUp_Virus1",
    "objTag_BanjoX_Actor_WindUp_Virus2",
    "objTag_BanjoX_Actor_WindUp_Whale",
    "objTag_BanjoX_Avatar_Compound_Notes",
    "objTag_BanjoX_Balls_BallThatPops",
    "objTag_BanjoX_Balls_Basketball",
    "objTag_BanjoX_Balls_Bowlingball",
    "objTag_BanjoX_Balls_Football",
    "objTag_BanjoX_Balls_ShottPutt",
    "objTag_BanjoX_Banjoland_Cactus",
    "objTag_BanjoX_Banjoland_CactusPlatform",
    "objTag_BanjoX_Banjoland_ClankerEye",
    "objTag_BanjoX_Banjoland_GeorgeIceCube",
    "objTag_BanjoX_Banjoland_InflatableSheep",
    "objTag_BanjoX_Banjoland_Litter",
    "objTag_BanjoX_Banjoland_LockerThatFloats",
    "objTag_BanjoX_Banjoland_LockerThatSinks",
    "objTag_BanjoX_Banjoland_Loggo",
    "objTag_BanjoX_Banjoland_MansionPiece",
    "objTag_BanjoX_Banjoland_MildredIceCube",
    "objTag_BanjoX_Banjoland_MysteryEgg",
    "objTag_BanjoX_Banjoland_RubbishBin",
    "objTag_BanjoX_Banjoland_SecurityCamera",
    "objTag_BanjoX_Banjoland_Stoney",
    "objTag_BanjoX_Banjoland_Targetzan",
    "objTag_BanjoX_Banjoland_TerryEgg",
    "objTag_BanjoX_Banjoland_UFO",
    "objTag_BanjoX_Banner_Start",
    "objTag_BanjoX_BoltHead",
    "objTag_BanjoX_Bomb",
    "objTag_BanjoX_Boulder",
    "objTag_BanjoX_Buggy",
    "objTag_BanjoX_CPU_Antennae",
    "objTag_BanjoX_CPU_AudioChip",
    "objTag_BanjoX_CPU_BrightnessControlUnit",
    "objTag_BanjoX_CPU_BugZapper",
    "objTag_BanjoX_CPU_Chip",
    "objTag_BanjoX_CPU_CircuitBoard",
    "objTag_BanjoX_CPU_ConsoleAccessHatch",
    "objTag_BanjoX_CPU_FanUnit",
    "objTag_BanjoX_CPU_FlavourTablet",
    "objTag_BanjoX_CPU_FlubberFunnelGrill",
    "objTag_BanjoX_CPU_FlubberSponge",
    "objTag_BanjoX_CPU_FlubberSpongeBase",
    "objTag_BanjoX_CPU_FlubberSpongeSponge",
    "objTag_BanjoX_CPU_FlubberUnit",
    "objTag_BanjoX_CPU_GPUChip",
    "objTag_BanjoX_CPU_Lift",
    "objTag_BanjoX_CPU_MemoryChip",
    "objTag_BanjoX_CPU_SecurityCamera",
    "objTag_BanjoX_CPU_Transistor",
    "objTag_BanjoX_CarPark_PaintCan1",
    "objTag_BanjoX_CarPark_PaintCan2",
    "objTag_BanjoX_CarPark_PaintCan3",
    "objTag_BanjoX_CarparkPole",
    "objTag_BanjoX_Challenge_GetThemOut",
    "objTag_BanjoX_Challenge_PickUp",
    "objTag_BanjoX_Coconut",
    "objTag_BanjoX_CoconutBush",
    "objTag_BanjoX_ComponentCrate",
    "objTag_BanjoX_Dice1",
    "objTag_BanjoX_Dice2",
    "objTag_BanjoX_Dice3",
    "objTag_BanjoX_Dice4",
    "objTag_BanjoX_Dice5",
    "objTag_BanjoX_Dice6",
    "objTag_BanjoX_GameSphere_Banjoland",
    "objTag_BanjoX_GameSphere_CPU",
    "objTag_BanjoX_GameSphere_NuttyAcres",
    "objTag_BanjoX_GameSphere_SpiralMountain",
    "objTag_BanjoX_GameSphere_Terrorium",
    "objTag_BanjoX_GameSphere_WeirdWest",
    "objTag_BanjoX_GameSphere_WorldOfSport",
    "objTag_BanjoX_InfoPoint01",
    "objTag_BanjoX_InfoPoint02",
    "objTag_BanjoX_InfoPoint03",
    "objTag_BanjoX_InfoPoint04",
    "objTag_BanjoX_InfoPoint05",
    "objTag_BanjoX_InfoPoint06",
    "objTag_BanjoX_InfoPoint07",
    "objTag_BanjoX_InfoPoint08",
    "objTag_BanjoX_InfoPoint09",
    "objTag_BanjoX_InfoPoint10",
    "objTag_BanjoX_InfoPoint11",
    "objTag_BanjoX_InfoPoint12",
    "objTag_BanjoX_InfoPoint13",
    "objTag_BanjoX_InfoPoint14",
    "objTag_BanjoX_InfoPoint15",
    "objTag_BanjoX_InfoPoint16",
    "objTag_BanjoX_InfoPoint17",
    "objTag_BanjoX_InfoPoint18",
    "objTag_BanjoX_InfoPoint19",
    "objTag_BanjoX_InfoPoint20",
    "objTag_BanjoX_InfoPoint21",
    "objTag_BanjoX_InfoPoint22",
    "objTag_BanjoX_InfoPoint23",
    "objTag_BanjoX_InfoPoint24",
    "objTag_BanjoX_InfoPoint25",
    "objTag_BanjoX_InfoPoint26",
    "objTag_BanjoX_InfoPoint27",
    "objTag_BanjoX_InfoPoint28",
    "objTag_BanjoX_InfoPoint29",
    "objTag_BanjoX_InfoPoint30",
    "objTag_BanjoX_JinjoFetchObject",
    "objTag_BanjoX_JinjoHurlingBall",
    "objTag_BanjoX_MrPatch",
    "objTag_BanjoX_Nuttyacres_Barbeque",
    "objTag_BanjoX_Nuttyacres_Bomb",
    "objTag_BanjoX_Nuttyacres_CoconutCocoon",
    "objTag_BanjoX_Nuttyacres_CookingEgg",
    "objTag_BanjoX_Nuttyacres_EggTree",
    "objTag_BanjoX_Nuttyacres_Fireball",
    "objTag_BanjoX_Nuttyacres_LocoCoco",
    "objTag_BanjoX_Nuttyacres_Statue",
    "objTag_BanjoX_Portal",
    "objTag_BanjoX_Projectiles_CitrusSlick",
    "objTag_BanjoX_Projectiles_ClockworkKazooie",
    "objTag_BanjoX_Projectiles_EMP",
    "objTag_BanjoX_Projectiles_Egg",
    "objTag_BanjoX_Projectiles_Freezeezy",
    "objTag_BanjoX_Projectiles_Grenade",
    "objTag_BanjoX_Projectiles_GruntbotSpawner",
    "objTag_BanjoX_Projectiles_Laser",
    "objTag_BanjoX_Projectiles_LiquidSquirter",
    "objTag_BanjoX_Projectiles_MumboBombo",
    "objTag_BanjoX_Projectiles_Rustbin",
    "objTag_BanjoX_Projectiles_Torpedile",
    "objTag_BanjoX_Projectiles_WeldarsBreath",
    "objTag_BanjoX_Ramp",
    "objTag_BanjoX_ShowDownTown_Blimp",
    "objTag_BanjoX_ShowDownTown_CraneSmall1",
    "objTag_BanjoX_ShowDownTown_CraneSmall2",
    "objTag_BanjoX_ShowDownTown_GhostCharacter_Pig1",
    "objTag_BanjoX_ShowDownTown_JigOVend",
    "objTag_BanjoX_ShowDownTown_Jiggy",
    "objTag_BanjoX_ShowDownTown_JiggyBank",
    "objTag_BanjoX_ShowDownTown_JiggyBankBlocker",
    "objTag_BanjoX_ShowDownTown_JiggyTamperer",
    "objTag_BanjoX_ShowDownTown_JinjoHome1",
    "objTag_BanjoX_ShowDownTown_JinjoHome2",
    "objTag_BanjoX_ShowDownTown_JinjoHome3",
    "objTag_BanjoX_ShowDownTown_JinjoHome4",
    "objTag_BanjoX_ShowDownTown_JinjoHome5",
    "objTag_BanjoX_ShowDownTown_JinjoHome6",
    "objTag_BanjoX_ShowDownTown_LOGsPalace",
    "objTag_BanjoX_ShowDownTown_LaserGate",
    "objTag_BanjoX_ShowDownTown_Lockup1",
    "objTag_BanjoX_ShowDownTown_Lockup2",
    "objTag_BanjoX_ShowDownTown_Lockup3",
    "objTag_BanjoX_ShowDownTown_Lockup4",
    "objTag_BanjoX_ShowDownTown_Lockup5",
    "objTag_BanjoX_ShowDownTown_Lockup6",
    "objTag_BanjoX_ShowDownTown_LogBarrier",
    "objTag_BanjoX_ShowDownTown_MinjoHidingPlace1",
    "objTag_BanjoX_ShowDownTown_MinjoHidingPlace2",
    "objTag_BanjoX_ShowDownTown_MinjoHidingPlace3",
    "objTag_BanjoX_ShowDownTown_MinjoHidingPlace4",
    "objTag_BanjoX_ShowDownTown_MinjoHidingPlace5",
    "objTag_BanjoX_ShowDownTown_MinjoHidingPlace6",
    "objTag_BanjoX_ShowDownTown_PoliceSpawner",
    "objTag_BanjoX_ShowDownTown_SafeHouse",
    "objTag_BanjoX_ShowDownTown_SphereDock",
    "objTag_BanjoX_ShowDownTown_SphereDock_Banjoland",
    "objTag_BanjoX_ShowDownTown_SphereDock_CPU",
    "objTag_BanjoX_ShowDownTown_SphereDock_NuttyAcres",
    "objTag_BanjoX_ShowDownTown_SphereDock_Terrorium",
    "objTag_BanjoX_ShowDownTown_SphereDock_WorldOfSport",
    "objTag_BanjoX_ShowDownTown_WarpPad",
    "objTag_BanjoX_Signpost",
    "objTag_BanjoX_SnagPoint",
    "objTag_BanjoX_SpiralMountain_BalloonTarget",
    "objTag_BanjoX_SpiralMountain_GruntyEye",
    "objTag_BanjoX_SpiralMountain_HoneyComb",
    "objTag_BanjoX_SpiralMountain_InfoPoint_BottlesGrave",
    "objTag_BanjoX_SpiralMountain_InfoPoint_DiggerTunnel",
    "objTag_BanjoX_SpiralMountain_InfoPoint_GruntysGrave",
    "objTag_BanjoX_Target_Flying",
    "objTag_BanjoX_Terrorium_Alien",
    "objTag_BanjoX_Terrorium_BallBandits",
    "objTag_BanjoX_Terrorium_Button",
    "objTag_BanjoX_Terrorium_FloatberryFruit",
    "objTag_BanjoX_Terrorium_FloatberrySeed",
    "objTag_BanjoX_Terrorium_FlowerHead",
    "objTag_BanjoX_Terrorium_FungusBall",
    "objTag_BanjoX_Terrorium_Germ",
    "objTag_BanjoX_Terrorium_LiquidSquirter",
    "objTag_BanjoX_Terrorium_MudSucker",
    "objTag_BanjoX_Terrorium_PlanetTarget",
    "objTag_BanjoX_Terrorium_Rotator",
    "objTag_BanjoX_Terrorium_SpaceJunk",
    "objTag_BanjoX_Terrorium_TeaAndBiscuits",
    "objTag_BanjoX_TreeStand",
    "objTag_BanjoX_Vehicle",
    "objTag_BanjoX_WeightPlatform",
    "objTag_BanjoX_WeightPlatformFrame",
    "objTag_BanjoX_WorldOfSport_BallCover",
    "objTag_BanjoX_WorldOfSport_BallPillar",
    "objTag_BanjoX_WorldOfSport_BasketballHoop",
    "objTag_BanjoX_WorldOfSport_DartboardPlatform",
    "objTag_BanjoX_WorldOfSport_Dice1",
    "objTag_BanjoX_WorldOfSport_Dice2",
    "objTag_BanjoX_WorldOfSport_Dice3",
    "objTag_BanjoX_WorldOfSport_Dice4",
    "objTag_BanjoX_WorldOfSport_Dice5",
    "objTag_BanjoX_WorldOfSport_Dice6",
    "objTag_BanjoX_WorldOfSport_Domino",
    "objTag_BanjoX_WorldOfSport_Goal",
    "objTag_BanjoX_WorldOfSport_Hurdle",
    "objTag_BanjoX_WorldOfSport_Pizza",
    "objTag_BanjoX_WorldOfSport_PizzaStall",
    "objTag_BanjoX_WorldOfSport_PoolBall",
    "objTag_BanjoX_WorldOfSport_PoolBall1",
    "objTag_BanjoX_WorldOfSport_PoolBall2",
    "objTag_BanjoX_WorldOfSport_PoolBall3",
    "objTag_BanjoX_WorldOfSport_PoolBall4",
    "objTag_BanjoX_WorldOfSport_PoolBall5",
    "objTag_BanjoX_WorldOfSport_PoolBall6",
    "objTag_BanjoX_WorldOfSport_PoolBall7",
    "objTag_BanjoX_WorldOfSport_PoolBall8",
    "objTag_BanjoX_WorldOfSport_PoolBall9",
    "objTag_BanjoX_WorldOfSport_Rostrum",
    "objTag_BanjoX_WorldOfSport_Scoreboard",
    "objTag_BanjoX_WorldOfSport_SumoBlock",
    "objTag_Body",
    "objTag_Body_Camera",
    "objTag_Body_Human",
    "objTag_Body_Player",
    "objTag_Camera",
    "objTag_CameraState",
    "objTag_Collectable",
    "objTag_Destructible",
    "objTag_Frontend",
    "objTag_Mind",
    "objTag_Mind_Cameraman",
    "objTag_Mind_Cinema",
    "objTag_Mind_Human",
    "objTag_Mind_Player",
    "objTag_Misc_AnimDelete",
    "objTag_Misc_AnimatedLight",
    "objTag_Misc_Prop",
    "objTag_Move",
    "objTag_PadHardwareDXDevice",
    "objTag_PadHardwareDXDevice_Generic",
    "objTag_PadHardwareDXDevice_Keyboard",
    "objTag_PadHardwareDXDevice_Mouse",
    "objTag_Powerup",
    "objTag_Props",
    "objTag_SceneControl",
    "objTag_Spawn",
    "objTag_State",
    "objTag_Strategy",
    "objTag_Strategy_Bot",
    "objTag_Strategy_Director",
    "objTag_Strategy_Human",
    "objTag_Strategy_Player",
    "objTag_Weapon",
};

namespace
{
// Copies until the terminator or the end of the buffer, and terminates a full buffer at its last byte.
template <size_t N>
void CopyName(char (&dest)[N], const char* src)
{
    size_t i = 0;
    while (i < N && (dest[i] = src[i]) != '\0')
        ++i;
    if (i == N)
        dest[N - 1] = '\0';
}
} // namespace

// 0x8236C3D0. The header alone, tagged objTag_Null, for the null class.
void ObjCreateParams_InitNull(ObjCreateParams* params)
{
    params->size = sizeof(ObjCreateParams);
    CopyName(params->tagName, g_nullObjectTag);
    CopyName(params->definitionName, "objDefId_null");
    params->worldAddress = 0;
    params->typeBits = 0;
    params->assetId = 0;
    params->notNetworked = 0;
    params->isRemote = 0;
}

// 0x8236A348. The Xbox gives its own 48 bytes.
void obj_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Object);
    sizes->paramsSize = sizeof(ObjCreateParams);
}

// 0x822645D0. A local object made while g_runsDeferredElements is set takes the next run number and counts under it.
int32_t obj_Init(Object* object, const ObjCreateParams* params)
{
    object->assetId = params->assetId;
    object->tag = ObjType_FindByName(params->tagName);
    object->unk14 = 0;
    object->typeBits = params->typeBits;
    object->countsInRun = 0;
    object->runNumber = 0;
    if (object->isNetworked)
    {
        const bool local = object->netObject ? NetObj_IsLocal(object->netObject) : object->isLocal != 0;
        if (local && g_runsDeferredElements)
        {
            object->countsInRun = 1;
            object->runNumber = g_deferredRun;
            ++g_deferredRunObjectCounts[g_deferredRun];
            ++g_deferredRun;
        }
    }
    return 1;
}

// 0x821BFBA8. The run number's count goes once it reaches 0.
void obj_Destroy(Object* object)
{
    if (!object->countsInRun)
        return;
    if (g_deferredRunObjectCounts[object->runNumber]-- == 1)
        g_deferredRunObjectCounts.erase(object->runNumber);
    object->countsInRun = 0;
    object->runNumber = 0;
}

// 0x8236A360
const ObjectClass* Obj_GetClass()
{
    static const ObjectClass objectClass = {obj_GetSize, obj_Init, obj_Destroy, ObjectClass_DoNothing, nullptr};
    return &objectClass;
}

// 0x824970F8. The Xbox's object is 56 bytes, obj's 48 and 8 that nothing here uses.
void entityUiMainMenu_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Object) + 8;
    sizes->paramsSize = 0xA0;
}

// 0x82497110
const ObjectClass* EntityUiMainMenu_GetClass()
{
    static const EntityUiClass objectClass = [] {
        EntityUiClass table{};
        table.getSize = entityUiMainMenu_GetSize;
        table.init = ObjectClass_ReturnOne;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = ObjectClass_DoNothing;
        for (auto& step : table.steps)
            step = ObjectClass_DoNothing;
        return table;
    }();
    return &objectClass;
}

// 0x8236C470. Tag 0 is g_nullObjectTag, the rest index kObjectTags; the Xbox keeps them as one table.
void ObjCreateParams_SetTag(ObjCreateParams* params, int32_t tag)
{
    CopyName(params->tagName, tag == 0 ? g_nullObjectTag : kObjectTags[tag - 1]);
}

// 0x822B9B40. The avatar class's defaults, tagged objTag_Avatar.
// The Xbox stores 0x110's three floats from v77, the zero vector (kVecZero).
void AvatarParams_InitDefaults(AvatarParams* params)
{
    constexpr int32_t kAvatarTag = 3;  // objTag_Avatar
    constexpr int32_t kAvatarType = 2; // the avatar class
    ObjCreateParams_InitNull(params);
    params->size = sizeof(AvatarParams);
    ObjCreateParams_SetTag(params, kAvatarTag);
    String_Printf(params->definitionName, sizeof(params->definitionName), "objDefId_%s", ObjectType_Name(kAvatarType));
    for (float& value : params->position)
        value = 0.0f;
    params->anglesAndScale[0] = 0.0f;
    params->anglesAndScale[1] = 0.0f;
    params->anglesAndScale[2] = 0.0f;
    params->anglesAndScale[3] = 1.0f;
    params->modelScale = 1.0f;
    params->modelVariant = 0;
    params->tintIndex = 0;
    params->modelId = 0;
    params->havokId = 0;
    params->animationId = 0;
    params->animationEventsId = 0;
    params->animSetId = 0;
    params->calloutsId = 0;
    params->attachedFxId = 0;
    params->attachedFxBone = 0xFFFF;
    params->elementId = 0;
    params->linkedElementId = 0;
    params->unkE8 = 0;
    params->skipsScriptHandle = 0;
    params->gameRef = 0;
    params->staysAfterGame = 0;
    params->scoreContribution = 0;
    params->takesBodyFromAsset = 0;
    params->restitution = 0.5f;
    params->friction = 0.5f;
    params->mass = 0.0f;
    for (float& value : params->centerOfMassOffset)
        value = 0.0f;
    params->hasCollisionSound = 0;
    params->makesProbe = 0;
    params->isBuoyant = 0;
    CopyName(params->collisionSoundName, "");
    params->probeId = 0;
    params->collisionDamageScale = 1.0f;
    CopyName(params->collisionEffectName, "");
    params->ragdollId = 0;
    params->navigationKind = 0;
}

// 0x822B9CE8. Sets the params' angles from the quaternion; with the x angle at about a quarter turn, the y angle is
// 0 and the z angle takes the rest.
void AvatarParams_SetAnglesFromQuat(AvatarParams* params, const Vec4* rotation)
{
    constexpr float kGimbalBound = 0.000001f;
    const float x = rotation->x;
    const float y = rotation->y;
    const float z = rotation->z;
    const float w = rotation->w;
    const float sinX = z * 2.0f * y - w * (x * 2.0f);
    const float sinY = w * (y * 2.0f) + z * 2.0f * x;
    const float cosY = 1.0f - (y * (y * 2.0f) + x * (x * 2.0f));
    const float cosX = std::sqrt(cosY * cosY + sinY * sinY);
    float angleY = 0.0f;
    float angleZ;
    if (cosX <= kGimbalBound)
    {
        angleZ = Math_Atan2(-(y * 2.0f * x - w * (z * 2.0f)), 1.0f - (z * (z * 2.0f) + y * (y * 2.0f)));
    }
    else
    {
        angleZ = Math_Atan2(y * 2.0f * x + w * (z * 2.0f), 1.0f - (z * (z * 2.0f) + x * (x * 2.0f)));
        angleY = Math_Atan2(sinY, cosY);
    }
    params->anglesAndScale[0] = Math_Atan2(-sinX, cosX);
    params->anglesAndScale[1] = angleY;
    params->anglesAndScale[2] = angleZ;
}

// 0x8224AA08. A heap copy of a params asset, sized by its first halfword; the caller frees it.
ObjCreateParams* Asset_AllocCopy(const AssetId* id)
{
    auto* data = static_cast<const ObjCreateParams*>(Asset_Get(id, 0));
    if (!data)
        return nullptr;

    auto* copy = static_cast<ObjCreateParams*>(Mem_Alloc(data->size));
    if (copy)
    {
        std::memcpy(copy, data, data->size);
        copy->notNetworked = 0;
    }
    copy->assetId = *id;
    Asset_Release(const_cast<ObjCreateParams*>(data));
    return copy;
}

// 0x821E5370. A binary search of the class name index; 0 when the name isn't there.
int32_t ObjectTypes_Find(const char* name)
{
    if (!g_objectTypeIndex)
        return 0;

    int32_t low = 0;
    int32_t high = g_objectTypeIndexCount - 1;
    while (low <= high)
    {
        const int32_t middle = (low + high) >> 1;
        const ObjectTypeIndexEntry& entry = g_objectTypeIndex[middle];
        const int32_t order = std::strcmp(entry.name, name);
        if (order == 0)
            return entry.type;
        if (order > 0)
            high = middle - 1;
        else
            low = middle + 1;
    }
    return 0;
}

std::set<Object*> g_networkedObjects; // 0x82E1BD28

// 0x8236A828. Runs each ancestor's destroy step in turn, skipping one that is the same as the step before it.
void Object_RunDestroyChain(Object* object, int32_t type, ObjectDestroyStep previous)
{
    for (;;)
    {
        const ObjectClass* const objectClass = ObjectType_Class(type);
        if (objectClass->destroy && objectClass->destroy != previous)
            objectClass->destroy(object);
        type = ObjectType_Parent(type);
        if (!type)
            return;
        previous = objectClass->destroy;
    }
}

// 0x821EDD50. Whether g_networkedObjects holds the object.
bool Object_IsNetworked(Object* object)
{
    return g_networkedObjects.find(object) != g_networkedObjects.end();
}

// 0x822459C0. Lets go of its net object, runs its class's destroy steps up the chain and frees it.
void Object_DestroyAndFree(void* block)
{
    auto* const object = static_cast<Object*>(block);
    scripting::ObjectDestroyed(object);
    if (object->isNetworked)
    {
        if (object->netObject)
        {
            if (NetObj_IsLocal(object->netObject) && object->netObject)
                object->netObject->Destroy(1);
            // The Xbox reads netObject again after deleting it.
            if (object->netObject)
            {
                NetObj_SetLinkedObject(object->netObject, nullptr);
                object->netObject = nullptr;
            }
        }
        object->netObject = nullptr;
        if (Object_IsNetworked(object))
            g_networkedObjects.erase(object);
    }
    const int32_t type = object->type;
    const ObjectClass* const objectClass = ObjectType_Class(type);
    if (objectClass->destroy)
        objectClass->destroy(object);
    if (const int32_t parent = ObjectType_Parent(type))
        Object_RunDestroyChain(object, parent, objectClass->destroy);
    Mem_Free(object);
    --g_liveObjectCount;
}

// 0x8236A740
int32_t Object_InitClassChain(Object* object, int32_t type, const ObjCreateParams* params, int32_t unk)
{
    const ObjectClass* const objectClass = ObjectType_Class(type);
    ObjectInitStep parentInit = nullptr;
    if (const int32_t parent = ObjectType_Parent(type))
    {
        if (!Object_InitClassChain(object, parent, params, 0))
            return 0;
        parentInit = ObjectType_Class(parent)->init;
    }
    const ObjectInitStep init = objectClass->init;
    if (!init || init == parentInit || init(object, params))
        return 1;
    const ObjectClass* const failed = ObjectType_Class(type);
    if (failed->destroy)
        failed->destroy(object);
    if (const int32_t parent = ObjectType_Parent(type))
        Object_RunDestroyChain(object, parent, failed->destroy);
    return 0;
}

// 0x8236A570. Null when the params' size isn't the class's. An object from a networked asset, or with a net
// object, is kept in g_networkedObjects.
Object* Object_Create(int32_t type, const ObjCreateParams* params, MultiplayerObject* net)
{
    if (!type)
        return nullptr;
    const ObjectClass* const objectClass = ObjectType_Class(type);
    ObjectSizes sizes = {};
    objectClass->getSize(&sizes);
    if (params->size != sizes.paramsSize)
        return nullptr;
    sizes = {};
    ObjectType_Class(type)->getSize(&sizes);
    const uint32_t size = sizes.objectSize;
    auto* const object = static_cast<Object*>(Mem_Alloc(size));
    if (!object)
        return nullptr;
    std::memset(object, 0, size);
    object->assetId = 0;
    object->objectClass = objectClass;
    object->type = type;
    if (params->assetId)
        object->isNetworked = NetworkEnum_HasNetObj(&params->assetId) && !params->notNetworked ? 1 : 0;
    else
        object->isNetworked = 0;
    if (net)
    {
        object->isNetworked = 1;
        object->isLocal = NetObj_IsLocal(net) ? 1 : 0;
    }
    else
    {
        object->isLocal = params->isRemote ? 0 : 1;
    }
    if (!Object_InitClassChain(object, type, params, 1))
    {
        Mem_Free(object);
        return nullptr;
    }
    if (net)
    {
        object->isNetworked = 1;
        NetObj_SetLinkedObject(net, object);
        object->netObject = net;
        object->isNetworked = 1;
        static_cast<ObjNetObj*>(net)->OnObjectLinked();
    }
    if (object->isNetworked)
        g_networkedObjects.insert(object);
    ++g_liveObjectCount;
    scripting::ObjectCreated(object);
    return object;
}

// 0x82264588. The name's object tag: its index in the sorted tags plus one, or 0 (objTag_Null) for none.
int32_t ObjType_FindByName(const char* name)
{
    const int32_t index = WorldChallenges_FindSortedName(static_cast<int32_t>(std::size(kObjectTags)),
                                                         kObjectTags, name);
    return index == -1 ? 0 : index + 1;
}
