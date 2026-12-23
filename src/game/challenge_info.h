#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/app.h"

struct Entity;

// What ChallengeInfo_c_vf4 and ChallengeInfoDLC_c_vf4 take.
struct ChallengeInfoParams // 0x825AB388
{
    const AssetId* gameRecords; // 0x00, the challenge's game records
    const AssetId* dlcRecords;  // 0x04, the DLC scene's records
    Entity* entity;             // 0x08, the entity the box floats over
    float extraHeight;          // 0x0C, how much higher than the entity's scaled height
    int32_t skipsRatings;       // 0x10, set to skip the ratings and best score
};

// The ChallengeInfo_c scene, 752 bytes on the Xbox: a box with the challenge's names over an entity.
struct ChallengeInfo : UIScene
{
    explicit ChallengeInfo(int32_t sceneIndex); // 55, or 56 for ChallengeInfoDLC
    int32_t OnInit(const void* data) override; // 0x825AB388, ChallengeInfo_c_vf4
    void vf6(float frameTime) override;         // 0x825AB958, SharedVf6_825AB958
    void* vf21() override;                      // Mem_Alloc_wrapper_825C9488

    uint8_t unkB1[0xF];
    void* infoBox = nullptr;              // 0xC0, "ChallengeInfoBox"
    void* worldNameText = nullptr;        // 0xC4, "WorldName"
    void* gameNameText = nullptr;         // 0xC8, "GameName"
    void* gameStyleText = nullptr;        // 0xCC, "GameStyle"
    void* bestTimeText = nullptr;         // 0xD0, "BestTimeText"
    void* bestTimeTitleText = nullptr;    // 0xD4, "BestTimeTitleText"
    void* notesIcon = nullptr;            // 0xD8, "NotesIcon"
    void* jiggyIcon = nullptr;            // 0xDC, "JiggyIcon"
    void* timeTrophyIcon = nullptr;       // 0xE0, "TTIcon"
    void* ratingNotesIcon = nullptr;      // 0xE4, "RatingNotesIcon"
    void* ratingJiggyIcon = nullptr;      // 0xE8, "RatingJiggyIcon"
    void* ratingTimeTrophyIcon = nullptr; // 0xEC, "RatingTTIcon"
    Entity* entity;                       // 0xF0, the params'
    float extraHeight;                    // 0xF4, the params'
    float halfWidth;                      // 0xF8, half the box's width
    float halfHeight;                     // 0xFC, half its height
    float opacity;                        // 0x100, its opacity
    char16_t worldName[80];               // 0x104, the world's name
    char16_t gameName[80];                // 0x1A4, the challenge's name
    char16_t gameStyle[80];               // 0x244, its style
    uint8_t unk2E4[0xC];
};

// The ChallengeInfoDLC_c scene, 960 bytes on the Xbox: ChallengeInfo with a second row for the DLC's records.
struct ChallengeInfoDLC : ChallengeInfo
{
    ChallengeInfoDLC();
    int32_t OnInit(const void* data) override; // 0x825ABC08, ChallengeInfoDLC_c_vf4

    void* dlcGameStyleText = nullptr;        // 0x2F0, "GameStyle1"
    void* dlcBestTimeText = nullptr;         // 0x2F4, "BestTimeText1"
    void* dlcBestTimeTitleText = nullptr;    // 0x2F8, "BestTimeTitleText1"
    void* dlcNotesIcon = nullptr;            // 0x2FC, "NotesIcon1"
    void* dlcJiggyIcon = nullptr;            // 0x300, "JiggyIcon1"
    void* dlcTimeTrophyIcon = nullptr;       // 0x304, "TTIcon1"
    void* dlcRatingNotesIcon = nullptr;      // 0x308, "RatingNotesIcon1"
    void* dlcRatingJiggyIcon = nullptr;      // 0x30C, "RatingJiggyIcon1"
    void* dlcRatingTimeTrophyIcon = nullptr; // 0x310, "RatingTTIcon1"
    uint8_t unk314[0x3C0 - 0x314];
};

int32_t ChallengeInfo_c_CreateInstance(void* object, void** instance);    // 0x825AB280
int32_t ChallengeInfoDLC_c_CreateInstance(void* object, void** instance); // 0x825ABB38
void ChallengeInfoDLC_c_LocalizeTexts(ChallengeInfoDLC* scene);           // 0x825AC008
