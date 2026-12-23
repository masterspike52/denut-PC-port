#pragma once

#include <cstdint>
#include <string>

#include "game/app.h"

struct Profile;

// The finish positions scene, FinishPositions_c (vtable 0x8215B5D0), 0x170 bytes on the Xbox: up to eight rows.
struct FinishPositions : UIScene
{
    FinishPositions();                          // 0x825B45A0
    ~FinishPositions() override;                // 0x825B46B0, its deleting form 0x825B4660
    int32_t OnInit(const void* data) override;  // 0x825B4700, data is a FinishPositionsParams
    void vf6(float frameTime) override;         // 0x825B4878
    void* vf21() override;                      // Mem_Alloc_wrapper_825C9488

    uint8_t unkB1[0xF];
    uint32_t rowCount = 0;       // 0xC0, the rows shown
    void* background = nullptr;  // 0xC4, the background, or backgroundNoScore without scores
    void* finishedMarks[8] = {}; // 0xC8, each row's finished element
    void* placeTexts[8] = {};    // 0xE8, its position text
    void* nameTexts[8] = {};     // 0x108, its name text
    void* scoreTexts[8] = {};    // 0x128, its score text, while showsScores is set
    uint8_t isWidened = 0;       // 0x148, set once the box is widened to the longest name
    uint8_t showsScores;         // 0x149, set when the rows show scores
    std::u16string quitText;     // 0x14C, the mpmenus_ResultsBoard_Quit text
};

int32_t FinishPositions_c_CreateInstance(void* object, void** instance); // 0x825B4520
void FinishPositions_c_SetRowScore(UIScene* scene, uint32_t row, bool active, int32_t score); // 0x825B49F0
// Fills the row of the player's finish positions: the place's text, the name in the colour and the score.
void UsesStr_dialog_timerunningout_helper_825551B0(Profile* player, uint32_t row, bool show, int32_t place,
                                                   uint32_t colour, const char* name, int32_t score,
                                                   bool active); // 0x825551B0
