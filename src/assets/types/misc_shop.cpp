#include "assets/types/misc.h"

// The shops' misc assets: the CommonShop records of game/common_shop.h, chained by size up to a type 0, and the
// settings of game/humba_shop.h, boggys_gym.h and jinjo_bingo.h.
namespace assets
{
namespace
{
constexpr uint32_t kShopRecordEnd = 0;
constexpr uint32_t kShopRecordHeader = 1;
constexpr uint32_t kShopRecordMenu = 2;
constexpr uint32_t kShopRecordMenuEnd = 3;
constexpr uint32_t kShopItemSubmenu = 4;
constexpr uint32_t kShopItemCounter = 5;
constexpr uint32_t kShopItemFlag = 6;
constexpr uint32_t kShopItemOnce = 7;
constexpr uint32_t kShopItemBribe = 8;
constexpr uint32_t kShopItemTime = 9;
constexpr uint32_t kShopRecordTimeDialogs = 10;
constexpr uint32_t kShopItemLevel = 11;
constexpr uint32_t kShopRecordCounterNeeded = 12;
constexpr uint32_t kShopRecordFlagNeeded = 13;
constexpr uint32_t kShopItemScript = 14;
constexpr uint32_t kShopKey = 41;
constexpr uint32_t kShopFlag = 0x40;
constexpr uint32_t kBingoRows = 12;

// CommonShopHeader
void VisitShopHeader(Codec& c, uint32_t at)
{
    c.I32("shopkeeper", at + 8);
    c.Aid("tooFewNotesDialog", at + 0xC);
    c.Aid("timeBoughtDialog", at + 0x10);
    c.Aid("timeDeclinedDialog", at + 0x14);
    c.Aid("locText", at + 0x18);
    c.Text("locTextSection", at + 0x1C, 44);
    c.I32("showsNotes", at + 0x48);
    c.I32("unk4C", at + 0x4C);
    c.Aid("greetingDialog", at + 0x50);
    c.Aid("bribeDialog", at + 0x54);
    c.I32("picksRandomMenus", at + 0x58);
}

// CommonShopMenu
void VisitShopMenu(Codec& c, uint32_t at)
{
    c.Text("name", at + 8, kShopKey);
    c.Text("titleKey", at + 0x31, kShopKey);
    c.Text("subtitleKey", at + 0x5A, 42);
    c.Aid("openingDialog", at + 0x84);
}

// CommonShopSubmenu
void VisitShopSubmenu(Codec& c, uint32_t at)
{
    c.Text("menuName", at + 8, kShopKey);
    c.Text("textKey", at + 0x31, kShopKey);
    c.Text("neededFlag", at + 0x5A, 66);
    c.U32("neededProgress", at + 0x9C);
}

// CommonShopCounterItem
void VisitShopCounterItem(Codec& c, uint32_t at)
{
    c.Text("textKey", at + 8, kShopKey);
    c.Text("counterName", at + 0x31, kShopFlag);
    c.Text("boughtFlag", at + 0x71, kShopFlag);
    c.Text("neededFlag", at + 0xB1, 67);
    c.U32("neededProgress", at + 0xF4);
    c.U32("price", at + 0xF8);
    c.Aid("dialog", at + 0xFC);
}

// CommonShopFlagItem
void VisitShopFlagItem(Codec& c, uint32_t at)
{
    c.Text("textKey", at + 8, kShopKey);
    c.Text("boughtFlag", at + 0x31, kShopFlag);
    c.Text("neededFlag", at + 0x71, 67);
    c.U32("neededProgress", at + 0xB4);
    c.U32("price", at + 0xB8);
    c.Aid("dialog", at + 0xBC);
}

// CommonShopOnceItem
void VisitShopOnceItem(Codec& c, uint32_t at)
{
    c.Text("textKey", at + 8, kShopKey);
    c.Text("boughtFlag", at + 0x31, 67);
    c.U32("neededProgress", at + 0x74);
    c.U32("price", at + 0x78);
    c.Aid("focusDialog", at + 0x7C);
    c.Text("firstPurchaseFlag", at + 0x80, kShopFlag);
    c.Aid("firstPurchaseDialog", at + 0xC0);
}

// CommonShopBribeItem
void VisitShopBribeItem(Codec& c, uint32_t at)
{
    c.Text("textKey", at + 8, 44);
    c.U32("price", at + 0x34);
    c.I32("bribe", at + 0x38);
    c.Aid("paidDialog", at + 0x3C);
    c.Aid("focusDialog", at + 0x40);
}

// CommonShopValueItem as type 9 has it. In a quiz unk38 is the next question's menu; the struct leaves it as bytes.
void VisitShopTimeItem(Codec& c, uint32_t at)
{
    c.Text("textKey", at + 8, 44);
    c.I32("buysTime", at + 0x34);
    c.Text("unk38", at + 0x38, 44);
    c.U32("addedSeconds", at + 0x64);
}

// CommonShopRequirement
void VisitShopRequirement(Codec& c, uint32_t at)
{
    c.Text("name", at + 8, kShopFlag);
    c.U32("neededValue", at + 0x48);
    c.I32("canBribe", at + 0x4C);
}

void VisitShopRecord(Codec& c, uint32_t type, uint32_t at)
{
    if (type == kShopRecordHeader)
        VisitShopHeader(c, at);
    else if (type == kShopRecordMenu)
        VisitShopMenu(c, at);
    else if (type == kShopItemSubmenu)
        VisitShopSubmenu(c, at);
    else if (type == kShopItemCounter)
        VisitShopCounterItem(c, at);
    else if (type == kShopItemFlag)
        VisitShopFlagItem(c, at);
    else if (type == kShopItemOnce)
        VisitShopOnceItem(c, at);
    else if (type == kShopItemBribe)
        VisitShopBribeItem(c, at);
    else if (type == kShopItemTime)
        VisitShopTimeItem(c, at);
    else if (type == kShopRecordTimeDialogs)
        c.Aids("dialogs", at + 8, 5);
    else if (type == kShopRecordCounterNeeded || type == kShopRecordFlagNeeded)
        VisitShopRequirement(c, at);
    else if (type == kShopItemLevel || type == kShopItemScript)
    {
        c.Text("textKey", at + 8, 44);
        c.Aid("asset", at + 0x34);
    }
    else if (type != kShopRecordMenuEnd && type != kShopRecordEnd)
        c.Fail("a shop record of no known type");
}

// HumbaShopTier
void VisitHumbaTier(Codec& c, uint32_t at)
{
    c.Aid("itemsAsset", at);
    c.Text("unlockFlagName", at + 4, kShopFlag);
}

void VisitBingoPrize(Codec& c, uint32_t at)
{
    c.Text("flagName", at, kShopFlag);
}

// RewardRecord of game/scene_control_showdown.cpp
void VisitReward(Codec& c, uint32_t at)
{
    c.I32("jiggyCount", at);
    c.I32("kind", at + 4);
    c.Text("flagName", at + 8, kShopFlag);
}
} // namespace

void VisitCommonShop(Codec& c, uint32_t at)
{
    c.BeginList("records");
    uint32_t type = kShopRecordHeader;
    while (c.Ok() && type != kShopRecordEnd)
    {
        c.BeginItem();
        type = c.U32("type", at);
        const uint32_t size = c.U32("size", at + 4);
        if (size < 8 || at + size > c.Size())
            c.Fail("a shop record of a wrong size");
        VisitShopRecord(c, type, at);
        c.EndItem();
        at += size;
    }
    c.EndList();
}

// HumbaShopSettings
void VisitHumbaShop(Codec& c, uint32_t at)
{
    c.Aid("greetingDialog", at);
    c.Aid("leaveDialog", at + 4);
    c.Aid("notEnoughNotesDialog", at + 8);
    c.Aid("noBlueprintsDialog", at + 0xC);
    c.Aid("noComponentsDialog", at + 0x10);
    c.Aid("blueprintBoughtDialog", at + 0x14);
    c.Aid("unk18", at + 0x18);
    c.List("componentTiers", at + 0x1C, 10, 0x44, VisitHumbaTier);
    c.List("blueprintTiers", at + 0x2C4, 10, 0x44, VisitHumbaTier);
}

// BoggysGymSettings; nothing reads the two dialogs at 0x24.
void VisitBoggysGym(Codec& c, uint32_t at)
{
    c.F32s("speedPrices", at, 3);
    c.F32s("strengthPrices", at + 0xC, 3);
    c.F32s("staminaPrices", at + 0x18, 3);
    c.Aids("unk24", at + 0x24, 2);
    c.Aid("leaveDialog", at + 0x2C);
    c.Aid("notEnoughNotesDialog", at + 0x30);
    c.Aid("speedDialog", at + 0x34);
    c.Aid("strengthDialog", at + 0x38);
    c.Aid("staminaDialog", at + 0x3C);
    c.Aid("speedBoughtDialog", at + 0x40);
    c.Aid("strengthBoughtDialog", at + 0x44);
    c.Aid("staminaBoughtDialog", at + 0x48);
    c.Aid("speedSoldOutDialog", at + 0x4C);
    c.Aid("strengthSoldOutDialog", at + 0x50);
    c.Aid("staminaSoldOutDialog", at + 0x54);
}

// JinjoBingoSettings; nothing reads the dialog at 0x334.
void VisitJinjoBingo(Codec& c, uint32_t at)
{
    c.List("rowPrizeFlagNames", at, kBingoRows, kShopFlag, VisitBingoPrize);
    c.I32s("columnNotes", at + 0x300, kBingoRows);
    c.Aids("unk330", at + 0x330, 2);
    c.Aid("leaveDialog", at + 0x338);
    c.Aid("rowPrizeDialog", at + 0x33C);
    c.Aid("columnPrizeDialog", at + 0x340);
    c.Aid("greetingDialog", at + 0x344);
    c.Aid("firstPickUpDialog", at + 0x348);
    c.Aid("firstPlacedDialog", at + 0x34C);
}

// The dialog game/trophy_thomas.cpp takes from it; the two words before it are zero.
void VisitTrophyThomas(Codec& c, uint32_t at)
{
    c.Aid("dialog", at + 8);
}

void VisitRewards(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x48, VisitReward);
}
} // namespace assets
