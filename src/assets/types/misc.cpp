#include "assets/types/misc.h"

#include "assets/record_types.h"

// Misc assets: whatever one piece of code asks for by name or by an id, with nothing in the bytes to tell them apart.
// The table gives each id its visitor; those in the misc_*.cpp files name the struct they follow.
namespace assets
{
namespace
{
constexpr uint32_t kFlagName = 0x40;

// Game flags, or the text keys of the live challenges' AI players.
void VisitName(Codec& c, uint32_t at)
{
    c.Text("name", at, kFlagName);
}

void VisitNames(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, kFlagName, VisitName);
}

// NamedAsset of game/named_assets.h
void VisitNamedAsset(Codec& c, uint32_t at)
{
    c.Text("name", at, 0x40);
    c.Aid("id", at + 0x40);
}

void VisitNamedAssets(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x44, VisitNamedAsset);
}

void VisitIds(Codec& c, uint32_t at)
{
    c.Aids("ids", at, c.Size() / 4);
}

void VisitFloats(Codec& c, uint32_t at)
{
    c.F32s("values", at, c.Size() / 4);
}

// g_demoFlag of game/named_assets.h, the demo flag's.
void VisitDemoFlag(Codec& c, uint32_t at)
{
    c.U32s("values", at, 3);
}

struct MiscAsset
{
    uint32_t id;
    Codec::Visitor visit;
};

constexpr MiscAsset kMiscAssets[] = {
    // The demo flag, and the tables GameAssetRefs_Load adds.
    {0x0BCE8AF1, VisitDemoFlag},
    {0x0B0EE730, VisitNamedAssets}, {0x0B2D7A25, VisitNamedAssets}, {0x0B2ECD56, VisitNamedAssets},
    {0x0B2EF1C3, VisitNamedAssets}, {0x0B637F6B, VisitNamedAssets}, {0x0B90C1BF, VisitNamedAssets},
    {0x0BA62D4E, VisitNamedAssets}, {0x0BA68B6A, VisitNamedAssets}, {0x0BADD7FB, VisitNamedAssets},
    {0x0BE16193, VisitNamedAssets},

    // "live_partyparams" and "dlc_live_partyparams", the game type lists, their challenges and tips, the network enums.
    {0x0B522E42, VisitPartyParams}, {0x0BE1CDF7, VisitPartyParams},
    {0x0B3D62EC, VisitGameTypeList}, {0x0BB176C2, VisitGameTypeList}, {0x0BAFF669, VisitGameTypeList},
    {0x0B0B0E6D, VisitLiveChallenges}, {0x0B975EB2, VisitLiveChallenges}, {0x0B545AE0, VisitLiveChallenges},
    {0x0B2100EB, VisitLiveChallenges}, {0x0B453A6A, VisitLiveChallenges}, {0x0B306061, VisitLiveChallenges},
    {0x0B863E38, VisitLiveChallenges},
    {0x0BE9FC77, VisitLiveKeys},
    {0x0B5C82E3, VisitNetworkEnum}, {0x0BEF6156, VisitNetworkEnum},

    // Lists of names.
    {0x0B06721A, VisitNames}, {0x0B13D836, VisitNames}, {0x0B1A0751, VisitNames}, {0x0B239771, VisitNames},
    {0x0B24A7E7, VisitNames}, {0x0B26EAFB, VisitNames}, {0x0B2AC6CB, VisitNames}, {0x0B33FC7B, VisitNames},
    {0x0B34CCED, VisitNames}, {0x0B3AADC1, VisitNames}, {0x0B403244, VisitNames}, {0x0B43A1BF, VisitNames},
    {0x0B4702D2, VisitNames}, {0x0B4E5368, VisitNames}, {0x0B50594E, VisitNames}, {0x0B5769D8, VisitNames},
    {0x0B62E7B9, VisitNames}, {0x0B65D72F, VisitNames}, {0x0B6C8695, VisitNames}, {0x0B713C39, VisitNames},
    {0x0B7168F8, VisitNames}, {0x0B7D797C, VisitNames}, {0x0B9AAA39, VisitNames}, {0x0B9D9AAF, VisitNames},
    {0x0BAFC497, VisitNames}, {0x0BB30580, VisitNames}, {0x0BBA543A, VisitNames}, {0x0BBD64AC, VisitNames},
    {0x0BD9F10F, VisitNames}, {0x0BDEC199, VisitNames}, {0x0BE5C738, VisitNames}, {0x0BF05EB6, VisitNames},
    {0x0BF90F0C, VisitNames}, {0x0BFE3F9A, VisitNames},

    // "contexttable", "havokphysics_sfx" and the prop generators' props.
    {0x0BB05BCC, VisitIds}, {0x0B456092, VisitIds}, {0x0B7CAD94, VisitIds}, {0x0B085243, VisitIds},

    // The path meshes' traversal costs, "pathengine_shapes", "activation_table" and "gamma_params".
    {0x0B1B8731, VisitFloats}, {0x0B480E0B, VisitFloats}, {0x0BC1BF44, VisitFloats}, {0x0B0830E2, VisitFloats},
    {0x0B9D7FCC, VisitFloats}, {0x0B913BF6, VisitFloats}, {0x0BF3998B, VisitFloats}, {0x0B87F065, VisitFloats},
    {0x0BC6FB79, VisitFloats},

    // "acts_<world>", the credits and the lists of challenges that begin on their own.
    {0x0BAC8C0C, VisitActs}, {0x0B1EA8DA, VisitActs}, {0x0BD43E22, VisitActs}, {0x0BA50584, VisitActs},
    {0x0BFC7DD0, VisitActs}, {0x0BF144E3, VisitActs}, {0x0BC01FBB, VisitActs},
    {0x0B75B9C3, VisitCredits},
    {0x0B1A03E7, VisitAutobegin}, {0x0B889762, VisitAutobegin},

    // The world's and its characters'.
    {0x0BC26AED, VisitGruntyComments},
    {0x0B9AB814, VisitCharacters},
    {0x0B5B5999, VisitIndicators}, {0x0BE8BA2C, VisitIndicators},
    {0x0B314736, VisitTimesOfDay}, {0x0B1153B0, VisitTimesOfDay},
    {0x0B86E7D1, VisitHavokParams},
    {0x0B8DF587, VisitPhysicsEffects},
    {0x0B8C319C, VisitFriction},
    {0x0BD904D9, VisitSurfaceEffects},
    {0x0BEC86D6, VisitCameraSettings},
    {0x0BEE03CA, VisitCameraModes},
    {0x0B63012E, VisitCameraDistances},
    {0x0BB6415D, VisitFlock}, {0x0BBAC4F7, VisitFlock}, {0x0B696C1D, VisitFlock},
    {0x0B74F84E, VisitSteering}, {0x0B829FD2, VisitSteering},
    {0x0BD1BDD3, VisitStatSheet},
    {0x0B74778E, VisitScriptNotes}, {0x0B61F70A, VisitScriptNotes}, {0x0B411A39, VisitScriptNotes},

    // The shops and quizzes, and what the showdown gives.
    {0x0BD12387, VisitCommonShop}, {0x0BA6E1B8, VisitCommonShop},
    {0x0B309F44, VisitCommonShop}, {0x0B035D45, VisitCommonShop}, {0x0BD37DFB, VisitCommonShop},
    {0x0B75D874, VisitCommonShop}, {0x0B1C1384, VisitCommonShop}, {0x0B6B18D0, VisitCommonShop},
    {0x0B0F8D73, VisitCommonShop}, {0x0B01EC5F, VisitCommonShop}, {0x0B6C2846, VisitCommonShop},
    {0x0B08BDE5, VisitCommonShop}, {0x0B251558, VisitCommonShop},
    {0x0B66970D, VisitHumbaShop},
    {0x0BDCBCFD, VisitBoggysGym},
    {0x0B7218B9, VisitJinjoBingo},
    {0x0B777B40, VisitTrophyThomas},
    {0x0B12DE35, VisitRewards},

    // "frontend_sfx", "effect_sfx", "ingamesfx" and "havokwater_sfx".
    {0x0B10677A, VisitCueTable}, {0x0BA82736, VisitCueTable}, {0x0BAF29F8, VisitCueTable}, {0x0B523021, VisitCues},

    // "challenge_sfx" and the levels' own.
    {0x0B0FD6BB, VisitChallengeSounds}, {0x0B22207E, VisitChallengeSounds}, {0x0B26BCCF, VisitChallengeSounds},
    {0x0B3EE1B0, VisitChallengeSounds}, {0x0B431867, VisitChallengeSounds}, {0x0B56904E, VisitChallengeSounds},
    {0x0B5FD9A9, VisitChallengeSounds}, {0x0B9C9B72, VisitChallengeSounds}, {0x0BAB531E, VisitChallengeSounds},
    {0x0BB7B1B7, VisitChallengeSounds}, {0x0BBAA4F6, VisitChallengeSounds}, {0x0BCA6B07, VisitChallengeSounds},
    {0x0BDB9CEF, VisitChallengeSounds}, {0x0BF7F77B, VisitChallengeSounds}, {0x0BFDA36B, VisitChallengeSounds},
    {0x0BBA00C9, VisitPlayerSounds},

    // The tables "havokphysics_sfx" lists, "interactphysics_sfx", "surface_sfx" and a stereo's tracks.
    {0x0B09D0F9, VisitPhysicsSounds}, {0x0B3F4EFC, VisitPhysicsSounds}, {0x0B6919C6, VisitPhysicsSounds},
    {0x0BA9E8BA, VisitPhysicsSounds}, {0x0BACCAD1, VisitPhysicsSounds}, {0x0BDBA2FA, VisitPhysicsSounds},
    {0x0BDF8064, VisitPhysicsSounds}, {0x0BED2625, VisitPhysicsSounds},
    {0x0BC1EE28, VisitInteractSounds},
    {0x0BF11F5B, VisitSurfaceSounds},
    {0x0B8B9B97, VisitStereoTracks},

    // "wetdrymixtable" and the others of its kind, then "settings_audio".
    {0x0B3D7FA7, VisitMixTable}, {0x0B693EC0, VisitMixTable}, {0x0B70A086, VisitMixTable},
    {0x0B89D556, VisitMixTable}, {0x0BA92B41, VisitMixTable}, {0x0BAEAC95, VisitMixTable},
    {0x0BBBC550, VisitMixTable}, {0x0BD77EDB, VisitMixTable}, {0x0BDB4CF8, VisitMixTable},
    {0x0BF294D8, VisitMixTable},
    {0x0B119A3D, VisitAudioSettings},

    // The vehicles'.
    {0x0B9DF5DC, VisitVehicleFixed},
    {0x0BF636AC, VisitVehicleFlight},
    {0x0BDDF6D0, VisitVehicleValues}, {0x0B6E9B73, VisitVehicleValues}, {0x0BE0D9B8, VisitVehicleValues},
    {0x0B8E235E, VisitVehicleBoat},
    {0x0B03E02E, VisitVehicleBlocks},
    {0x0BBBE16A, VisitVehicleDefaults},
    {0x0B722781, VisitDamageStages},
    {0x0B32195A, VisitDamageTable},
    {0x0BA13444, VisitMaterialDensities},
    {0x0BB14166, VisitWheelEffects},
    {0x0B4D8001, VisitWheelMarks},
    {0x0B6AEF57, VisitStatusDials},

    // What wheels, jets and buggies show on each surface.
    {0x0B04EEA0, VisitSurfaceEffectIds}, {0x0B0CDC8E, VisitSurfaceEffectIds}, {0x0B19F82C, VisitSurfaceEffectIds},
    {0x0B2C2884, VisitSurfaceEffectIds}, {0x0B322118, VisitSurfaceEffectIds}, {0x0B50D2B5, VisitSurfaceEffectIds},
    {0x0B55B4E6, VisitSurfaceEffectIds}, {0x0B598475, VisitSurfaceEffectIds}, {0x0B6F5008, VisitSurfaceEffectIds},
    {0x0B7221DC, VisitSurfaceEffectIds}, {0x0B7B1605, VisitSurfaceEffectIds}, {0x0B82BB1C, VisitSurfaceEffectIds},
    {0x0B866201, VisitSurfaceEffectIds}, {0x0B87B04B, VisitSurfaceEffectIds}, {0x0B8F3226, VisitSurfaceEffectIds},
    {0x0BAE2EAA, VisitSurfaceEffectIds}, {0x0BDCD7AE, VisitSurfaceEffectIds}, {0x0BF0CA25, VisitSurfaceEffectIds},
    {0x0BF6FD05, VisitSurfaceEffectIds}, {0x0BF99A02, VisitSurfaceEffectIds},

    // What moves the spy camera, the buggies and the vehicles of the strategies with their own action.
    {0x0B2BFF02, VisitActionParams}, {0x0B5108C8, VisitActionParams}, {0x0B614489, VisitActionParams},
    {0x0BB009EF, VisitActionParams}, {0x0BB9A68C, VisitActionParams}, {0x0BE6736E, VisitActionParams},
    {0x0B19511B, VisitBuggyParams}, {0x0B3F29B4, VisitBuggyParams}, {0x0B42EBF5, VisitBuggyParams},
    {0x0B52BA77, VisitBuggyParams}, {0x0BB11402, VisitBuggyParams}, {0x0BBC148A, VisitBuggyParams},
    {0x0BC5F00E, VisitBuggyParams}, {0x0BE085EC, VisitBuggyParams}, {0x0BF5ECF7, VisitBuggyParams},

    // When a driver is out.
    {0x0B06178A, VisitDriveRules}, {0x0B117830, VisitDriveRules}, {0x0B261800, VisitDriveRules},
    {0x0B34789D, VisitDriveRules}, {0x0B3FB8BB, VisitDriveRules}, {0x0B495FCB, VisitDriveRules},
    {0x0B55C4FA, VisitDriveRules}, {0x0B639824, VisitDriveRules}, {0x0B6B7952, VisitDriveRules},
    {0x0B7A54B4, VisitDriveRules}, {0x0B7ACBA5, VisitDriveRules}, {0x0B7FFB1D, VisitDriveRules},
    {0x0B84689E, VisitDriveRules}, {0x0B87DA29, VisitDriveRules}, {0x0B93C887, VisitDriveRules},
    {0x0BA00A33, VisitDriveRules}, {0x0BA9CF31, VisitDriveRules}, {0x0BAD9A7D, VisitDriveRules},
    {0x0BC885E8, VisitDriveRules}, {0x0BC9B706, VisitDriveRules}, {0x0BEB89B3, VisitDriveRules},
    {0x0BEBC5B0, VisitDriveRules},

    // The garage's: "infopoint_data", "paint_colours", "block_properties", "garage_instructions", "class_groupings" and
    // the groupings it names.
    {0x0B828B87, VisitInfoPoints},
    {0x0B594BCB, VisitPaintColours},
    {0x0BAB2C42, VisitBlockProperties},
    {0x0B181EE0, VisitHints},
    {0x0B4EBCE5, VisitGroupings}, {0x0B026F84, VisitGroupings}, {0x0B169D06, VisitGroupings},
    {0x0B16AA92, VisitGroupings}, {0x0B20D3D7, VisitGroupings}, {0x0B3B4E73, VisitGroupings},
    {0x0B47BB83, VisitGroupings}, {0x0B4A229A, VisitGroupings}, {0x0B527E8F, VisitGroupings},
    {0x0B763842, VisitGroupings}, {0x0B8227DE, VisitGroupings}, {0x0B8C7527, VisitGroupings},
    {0x0B913BF2, VisitGroupings}, {0x0B93613B, VisitGroupings}, {0x0BB0361D, VisitGroupings},
    {0x0BB56901, VisitGroupings}, {0x0BBE6F7E, VisitGroupings}, {0x0BD9D914, VisitGroupings},
    {0x0BDEC6D7, VisitGroupings}, {0x0BEA8314, VisitGroupings}, {0x0BFAF789, VisitGroupings},
    {0x0BFD9079, VisitGroupings},

    // Blueprints and block sets that flags unlock, then the tiers of the Humba shop.
    {0x0B15D08E, VisitUnlocks}, {0x0B1B488F, VisitUnlocks}, {0x0B47BA09, VisitUnlocks},
    {0x0B523C3A, VisitUnlocks}, {0x0B6110B0, VisitUnlocks}, {0x0B69D23D, VisitUnlocks},
    {0x0B8D729E, VisitUnlocks}, {0x0BB2085E, VisitUnlocks}, {0x0BBE2521, VisitUnlocks},
    {0x0BC8E51C, VisitUnlocks}, {0x0BDF88B2, VisitUnlocks}, {0x0BEE454A, VisitUnlocks},
    {0x0B01A4E7, VisitUnlocks}, {0x0B338194, VisitUnlocks}, {0x0B34B102, VisitUnlocks},
    {0x0B3AD02E, VisitUnlocks}, {0x0B3DE0B8, VisitUnlocks}, {0x0B571437, VisitUnlocks},
    {0x0B59751B, VisitUnlocks}, {0x0B5E458D, VisitUnlocks}, {0x0B8BAC93, VisitUnlocks},
    {0x0BB0D85A, VisitUnlocks}, {0x0BB7E8CC, VisitUnlocks}, {0x0BB989E0, VisitUnlocks},
    {0x0BBEB976, VisitUnlocks}, {0x0BD37D6F, VisitUnlocks}, {0x0BD44DF9, VisitUnlocks},
    {0x0BDD1C43, VisitUnlocks}, {0x0BDD397A, VisitUnlocks},

    // Block sets: "garage_allblocks", "garage_demoblocks", and those the lists above and the markers name.
    {0x0BE788E4, VisitBlockList}, {0x0B1F1EF9, VisitBlockList}, {0x0B776347, VisitBlockList},
    {0x0B0176B8, VisitBlockList}, {0x0B02A63D, VisitBlockList}, {0x0B030051, VisitBlockList},
    {0x0B0430C7, VisitBlockList}, {0x0B0596AB, VisitBlockList}, {0x0B06462E, VisitBlockList},
    {0x0B0764A9, VisitBlockList}, {0x0B0A51EB, VisitBlockList}, {0x0B0D617D, VisitBlockList},
    {0x0B1160AA, VisitBlockList}, {0x0B16503C, VisitBlockList}, {0x0B183110, VisitBlockList},
    {0x0B1A47F9, VisitBlockList}, {0x0B1D776F, VisitBlockList}, {0x0B1F0186, VisitBlockList},
    {0x0B2032BE, VisitBlockList}, {0x0B270228, VisitBlockList}, {0x0B296304, VisitBlockList},
    {0x0B2B15ED, VisitBlockList}, {0x0B2C257B, VisitBlockList}, {0x0B2E5392, VisitBlockList},
    {0x0B3024AC, VisitBlockList}, {0x0B306868, VisitBlockList}, {0x0B325245, VisitBlockList},
    {0x0B3562D3, VisitBlockList}, {0x0B37143A, VisitBlockList}, {0x0B3758FE, VisitBlockList},
    {0x0B3939D2, VisitBlockList}, {0x0B3A02E2, VisitBlockList}, {0x0B3C3369, VisitBlockList},
    {0x0B3E0944, VisitBlockList}, {0x0B40E07F, VisitBlockList}, {0x0B41D956, VisitBlockList},
    {0x0B43978B, VisitBlockList}, {0x0B44A71D, VisitBlockList}, {0x0B46E9C0, VisitBlockList},
    {0x0B47D0E9, VisitBlockList}, {0x0B4AC631, VisitBlockList}, {0x0B4DF6A7, VisitBlockList},
    {0x0B50F66D, VisitBlockList}, {0x0B51F770, VisitBlockList}, {0x0B53CD5D, VisitBlockList},
    {0x0B54FDCB, VisitBlockList}, {0x0B56C7E6, VisitBlockList}, {0x0B57C6FB, VisitBlockList},
    {0x0B58A6CA, VisitBlockList}, {0x0B59A7D7, VisitBlockList}, {0x0B5DAC71, VisitBlockList},
    {0x0B5E9741, VisitBlockList}, {0x0B5F965C, VisitBlockList}, {0x0B60A564, VisitBlockList},
    {0x0B610308, VisitBlockList}, {0x0B66339E, VisitBlockList}, {0x0B6795F2, VisitBlockList},
    {0x0B6852B2, VisitBlockList}, {0x0B69F4DE, VisitBlockList}, {0x0B6EC448, VisitBlockList},
    {0x0B72C59F, VisitBlockList}, {0x0B75F509, VisitBlockList}, {0x0B7A9B12, VisitBlockList},
    {0x0B7B9425, VisitBlockList}, {0x0B7CA4B3, VisitBlockList}, {0x0B80590C, VisitBlockList},
    {0x0B8114D5, VisitBlockList}, {0x0B815031, VisitBlockList}, {0x0B815811, VisitBlockList},
    {0x0B816025, VisitBlockList}, {0x0B8650B3, VisitBlockList}, {0x0B8660A7, VisitBlockList},
    {0x0B866887, VisitBlockList}, {0x0B87699A, VisitBlockList}, {0x0B8809AB, VisitBlockList},
    {0x0B88319F, VisitBlockList}, {0x0B8908B6, VisitBlockList}, {0x0B8E3820, VisitBlockList},
    {0x0B8F0109, VisitBlockList}, {0x0B8F311D, VisitBlockList}, {0x0B8F393D, VisitBlockList},
    {0x0B9239F7, VisitBlockList}, {0x0B9300DE, VisitBlockList}, {0x0B931A1D, VisitBlockList},
    {0x0B9338EA, VisitBlockList}, {0x0B94087C, VisitBlockList}, {0x0B942A8B, VisitBlockList},
    {0x0B943048, VisitBlockList}, {0x0B950961, VisitBlockList}, {0x0B9A4BA7, VisitBlockList},
    {0x0B9A5164, VisitBlockList}, {0x0B9A6950, VisitBlockList}, {0x0B9B684D, VisitBlockList},
    {0x0B9C58DB, VisitBlockList}, {0x0B9D59C6, VisitBlockList}, {0x0B9D7B31, VisitBlockList},
    {0x0BA26AFE, VisitBlockList}, {0x0BA3B9B2, VisitBlockList}, {0x0BA55A68, VisitBlockList},
    {0x0BAB3B44, VisitBlockList}, {0x0BAC0BD2, VisitBlockList}, {0x0BB00A05, VisitBlockList},
    {0x0BB73A93, VisitBlockList}, {0x0BB95BBF, VisitBlockList}, {0x0BBE6B29, VisitBlockList},
    {0x0BC1CFCB, VisitBlockList}, {0x0BC6FF5D, VisitBlockList}, {0x0BC89E71, VisitBlockList},
    {0x0BCAE898, VisitBlockList}, {0x0BCCC9CE, VisitBlockList}, {0x0BCDD80E, VisitBlockList},
    {0x0BCFAEE7, VisitBlockList}, {0x0BD1D9D9, VisitBlockList}, {0x0BD3AF30, VisitBlockList},
    {0x0BD49FA6, VisitBlockList}, {0x0BD6E94F, VisitBlockList}, {0x0BDAFE8A, VisitBlockList},
    {0x0BDDCE1C, VisitBlockList}, {0x0BE08BCD, VisitBlockList}, {0x0BE2F504, VisitBlockList},
    {0x0BE2FD24, VisitBlockList}, {0x0BE3FC39, VisitBlockList}, {0x0BE4CCAF, VisitBlockList},
    {0x0BE5C592, VisitBlockList}, {0x0BE5CDB2, VisitBlockList}, {0x0BE7BB5B, VisitBlockList},
    {0x0BEAAD83, VisitBlockList}, {0x0BEB94AA, VisitBlockList}, {0x0BEBA4BE, VisitBlockList},
    {0x0BEBAC9E, VisitBlockList}, {0x0BEC9C08, VisitBlockList}, {0x0BED9D15, VisitBlockList},
    {0x0BF0A5EB, VisitBlockList}, {0x0BF19CC2, VisitBlockList}, {0x0BF6AC54, VisitBlockList},
    {0x0BF78FBE, VisitBlockList}, {0x0BF7957D, VisitBlockList}, {0x0BF7AD49, VisitBlockList},
    {0x0BF8CD78, VisitBlockList}, {0x0BF9CC65, VisitBlockList}, {0x0BF9EE92, VisitBlockList},
    {0x0BF9F451, VisitBlockList}, {0x0BFBBA8C, VisitBlockList}, {0x0BFC8A1A, VisitBlockList},
    {0x0BFEC4C7, VisitBlockList}, {0x0BFEDE04, VisitBlockList}, {0x0BFEFCF3, VisitBlockList},
    {0x0BFFFDEE, VisitBlockList},
};
} // namespace

void VisitMiscRecords(Codec& c, uint32_t at, uint32_t stride, Codec::Visitor visit)
{
    if ((c.Size() - at) % stride != 0)
    {
        c.Fail("not whole records");
        return;
    }
    c.List("records", at, (c.Size() - at) / stride, stride, visit);
}

void VisitMiscHint(Codec& c, uint32_t at)
{
    c.Aid("dialogId", at);
    c.Text("flagName", at + 4, 0x40);
    c.F32("delay", at + 0x44);
}

void VisitMisc(Codec& c, uint32_t at)
{
    for (const MiscAsset& asset : kMiscAssets)
    {
        if (asset.id == c.Id())
        {
            asset.visit(c, at);
            return;
        }
    }
    c.Fail("a misc asset no visitor is known for");
}
} // namespace assets
