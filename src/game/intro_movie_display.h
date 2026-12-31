#pragma once

#include <cstdint>

#include "game/app.h"
#include "game/localization.h"

constexpr int kIntroMovieTextCount = 32;
constexpr int kIntroMovieGroupCount = 7;

// The intro movies' caption scenes (vtable 0x8215CEC8), 400 bytes on the Xbox; offsets in comments are the Xbox's.
// Each text element holds its loctext key until OnInit swaps in the text.
struct IntroMovieDisplay : UIScene
{
    explicit IntroMovieDisplay(int32_t sceneIndex); // 0x825BEB40
    ~IntroMovieDisplay() override;                  // 0x825BECC8, its deleting form 0x825BEC78
    int32_t OnInit(const void* data) override;      // 0x825BED20
    void Update(float frameTime) override;             // 0x825BF010
    void* SaveState() override;                          // 0x825BF0C8, an IntroMovieDisplayState
    void RestoreState(const void* state) override;          // 0x825BF118

    uint8_t unkB1[0xF];
    void* texts[kIntroMovieTextCount] = {};   // 0xC0, the groups' "text1" to "text5"; "welcomeGroup" has two
    void* groups[kIntroMovieGroupCount] = {}; // 0x140, "welcomeGroup", then "charGroup1" to "charGroup6"
    LocTextReader locText;                    // 0x15C, "movie_loctext", or "movie_loctext_dlc" for the DLC one
    float movieTime;                          // 0x180, the movie's time; its share of movieLength picks the frame
    float movieLength;                        // 0x184, its length
    uint8_t unk188[8];
};

// What IntroMovieDisplay's SaveState saves, 12 bytes on the Xbox.
struct IntroMovieDisplayState
{
    int32_t sceneIndex; // 0x00, the scene index
    float movieTime;    // 0x04
    float movieLength;  // 0x08
};

// The scenes made per movie (vtable 0x8215CF28), which add nothing to IntroMovieDisplay.
struct IntroMovieDisplay_c : IntroMovieDisplay
{
    using IntroMovieDisplay::IntroMovieDisplay;
    ~IntroMovieDisplay_c() override = default; // 0x825BEAE8, its deleting form
};

int32_t IntroMovieDisplay_NuttyAcres_c_CreateInstance(void* object, void** instance);     // 0x825BE6E8
int32_t IntroMovieDisplay_CPU_c_CreateInstance(void* object, void** instance);            // 0x825BE768
int32_t IntroMovieDisplay_Banjoland_c_CreateInstance(void* object, void** instance);      // 0x825BE7E8
int32_t IntroMovieDisplay_WorldOfSport_c_CreateInstance(void* object, void** instance);   // 0x825BE868
int32_t IntroMovieDisplay_ShowdownTown_c_CreateInstance(void* object, void** instance);   // 0x825BE8E8
int32_t IntroMovieDisplay_SpiralMountain_c_CreateInstance(void* object, void** instance); // 0x825BE968
int32_t IntroMovieDisplay_Terrorium_c_CreateInstance(void* object, void** instance);      // 0x825BE9E8
int32_t IntroMovieDisplay_DLC1_c_CreateInstance(void* object, void** instance);           // 0x825BEA68
void IntroMovieDisplay_NuttyAcres_c_RegisterClasses();                                     // 0x825BF9F0
