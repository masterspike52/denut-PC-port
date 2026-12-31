#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/app.h"

struct Profile;
struct TextureRecord;

// The challenge score and time scene (ChalScoreTime_c), 448 bytes on the Xbox; its XUI elements start at 0xC0.
struct ChalScoreTime : UIScene
{
    ChalScoreTime();                 // 0x825AEB20
    ~ChalScoreTime() override;       // 0x825AEC88
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825AEAA8
    int32_t OnInit(const void* data) override;            // 0x825AED10, data is a ChalScoreTimeParams
    void* SaveState() override;                                // 0x825AF730

    uint8_t unkB1[0xF];
    void* elements[48] = {}; // 0xC0-0x17C, its elements, named here by their Xbox offsets
    float health;     // 0x180, the score over barRightValue (or barLeftValue), the health icon's health
    const TextureRecord* healthIcon = nullptr; // 0x184, "challenge_health_icon"
    const TextureRecord* scoreIcon = nullptr;  // 0x188, from the params' scoreIcon
    void* scoreIconTexture;   // 0x18C, scoreIcon's XUI texture, "tex://scoreicon_<slot>"
    int32_t barShowsScore;    // 0x190, set when the bar follows the score; else it follows the time
    int32_t lowerIsBetter;           // 0x194, the params' lowerIsBetter
    int32_t showsPosition;    // 0x198, set to show the score as a position
    int32_t tracksHealth;     // 0x19C, set to keep health up to date; with barShowsScore it draws the health icon
    uint8_t rowsHaveNoScores; // 0x1A0, picks the rows' second set of elements
    uint8_t unk1A1[3];
    float barRightValue; // 0x1A4, one end of the bar
    float barFirstMark;  // 0x1A8, the bar's first mark
    float barSecondMark; // 0x1AC, its second
    float barLeftValue;  // 0x1B0, the other end
    uint8_t unk1B4[0xC];
};

int32_t ChalScoreTime_c_CreateInstance(void* object, void** instance); // 0x825AEA28
// Draws the health icon centred on the "health" element, faded with it; always leaves the message unhandled.
int32_t ChalScoreTime_c_DrawHealthIcon(ChalScoreTime* scene, int32_t* handled); // 0x825AF770
// Sizes the bar's three parts between the four values' places, then moves the marker to barRightValue's.
void ChalScoreTime_c_LayoutProgressBar(ChalScoreTime* scene); // 0x825AFE10
void ChalScoreTime_c_SetTime(UIScene* scene, float seconds);   // 0x825AF8B0
void ChalScoreTime_c_SetScore(UIScene* scene, int32_t score);  // 0x825AF970
void ChalScoreTime_c_UpdateProgressMarker(ChalScoreTime* scene, float value); // 0x825AFD98
void ChalScoreTime_c_ValueToBarPosition(ChalScoreTime* scene, float value, float markerWidth,
                                        Vec4* out); // 0x825AFF28
void ChalScoreTime_c_LightMedal(UIScene* scene, uint32_t medal);          // 0x825AFA90
void ChalScoreTime_c_HideRow(UIScene* scene, uint32_t row);            // 0x825AFCD8, hides the row
void ChalScoreTime_c_SetRowFillColours(ChalScoreTime* scene, uint32_t row, uint32_t color, uint32_t color2); // 0x825AFB40
void ChalScoreTime_c_ShowRowForPlayer(Profile* player, uint32_t row, int32_t score, int32_t position, uint32_t color,
                              uint32_t color2, const char16_t* name); // 0x82553FC8
void ChalScoreTime_c_ShowTimeForPlayer(Profile* player, bool show);            // 0x82554128
