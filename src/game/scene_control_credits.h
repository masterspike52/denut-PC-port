#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/camera.h"
#include "game/scene_control.h"
#include "game/worlds.h"

struct Cutscene;

// Type 252: the credits: three tribute lines, then the list scrolling over a cutscene. 1936 bytes on the Xbox.
struct EntitySceneControlBanjoXCredits : SceneControlObj
{
    // An entry of the credits list, 8 bytes of header and its kind's data.
    struct Record
    {
        int32_t kind;     // 1 to 5 lines of text, 6 a dialog, 7 a speed, 8 a gap; 0 ends the list
        uint32_t size;    // 0x04, the bytes to the next one
        union
        {
            char keys[3][0x1E]; // 0x08, the texts' keys
            AssetId dialog;     // 0x08
            float value;        // 0x08, the speed or the gap
        };
    };
    // A line of it on the screen.
    struct Line
    {
        int32_t kind;           // 0x00, its record's kind
        char16_t texts[3][256]; // 0x04, its texts
        float textX[3];         // 0x604, where each is across
        float y;                // 0x610, how far down it is
        float scale;            // 0x614, the texts' scale
        uint32_t colour;        // 0x618, their colour
        float alpha;            // 0x61C, their alpha
        float scrollSpeed;      // 0x620, a speed
        int32_t textCount;      // 0x624, how many texts it has
        int32_t isUsed;         // 0x628, set once its dialog or speed has been used
        AssetId dialog;         // 0x62C, a dialog
    };

    AssetId cutsceneAsset;   // 0x70, the cutscene
    const Record* records;   // 0x74, the credits list, an asset
    int32_t lineCount;       // 0x78, how many lines
    Line* lines;             // 0x7C
    void* font;              // 0x80, the font
    int32_t displayWidth;    // 0x84, the display's width in layout units
    int32_t displayHeight;   // 0x88, and height
    float bottomY;           // 0x8C, how far down the lines start to show
    float topY;              // 0x90, and up to where
    float scrollSpeed;       // 0x94, the speed
    float wantedScrollSpeed; // 0x98, what it moves toward
    int32_t creditsPart;     // 0x9C, 0 for the tribute, 1 for the list
    uint32_t tributePhase;   // 0xA0, the tribute's step: fading in, held, fading out
    float backdropAlpha;     // 0xA4, the tribute's backdrop's alpha
    float tributeAlpha;      // 0xA8, and its texts'
    float tributeTimeLeft;   // 0xAC, how much longer it's held
    Camera stillCamera;      // 0xB0
    Cutscene* cutscene;      // 0x180
    char16_t tributeLines[3][256]; // 0x184, the tribute
    int32_t isOver;          // 0x784, set once it's over
    int32_t showsSkipPrompt; // 0x788, set while the skip prompt it opened is up
};
struct EntitySceneControlBanjoXCreditsParams : SceneControlObjParams
{
    AssetId textAsset;     // 0xA4, the loctext
    AssetId recordsAsset;  // 0xA8, the credits list
    AssetId unkAC;         // 0xAC, not read
    AssetId cutsceneAsset; // 0xB0, the cutscene
};
static_assert(sizeof(EntitySceneControlBanjoXCreditsParams) == 0xB4);

void EntitySceneControlBanjoXCredits_GetSize(ObjectSizes* sizes);                                     // 0x824446D0
int32_t EntitySceneControlBanjoXCredits_Init(Object* object, const ObjCreateParams* params);          // 0x82444778
void EntitySceneControlBanjoXCredits_Destroy(Object* object);                                         // 0x82444DF0
void EntitySceneControlBanjoXCredits_HandleMessage(Object* object, void* message);                    // 0x82444EC0
void EntitySceneControlBanjoXCredits_Step(Object* object, GameWorld* world, float frameTime); // 0x82444FA8
void EntitySceneControlBanjoXCredits_UpdateTribute(EntitySceneControlBanjoXCredits* self, float frameTime); // 0x82445010
// Scrolls the lines, using the dialogs and speeds that come into full view; it's over once all are past.
void EntitySceneControlBanjoXCredits_UpdateScroll(EntitySceneControlBanjoXCredits* self, GameWorld* world,
                                                  float frameTime);                                  // 0x82445138
void EntitySceneControlBanjoXCredits_RenderFrame(Object* object, const RenderFrameMessage* message);        // 0x82445408
void EntitySceneControlBanjoXCredits_DrawTribute(EntitySceneControlBanjoXCredits* self);              // 0x82445438
void EntitySceneControlBanjoXCredits_DrawLines(EntitySceneControlBanjoXCredits* self);                // 0x82445728
void EntitySceneControlBanjoXCredits_DrawCenteredText(EntitySceneControlBanjoXCredits* self, const char16_t* text,
                                                      float x, float y, float scale, uint32_t colour,
                                                      float alpha); // 0x82445918
const ObjectClass* EntitySceneControlBanjoXCredits_GetClass();       // 0x824446E8
