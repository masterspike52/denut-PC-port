#pragma once

#include <cstdint>

namespace platform
{
struct Event;
}

extern void* g_introMovieThread;            // the intro movie thread
extern platform::Event* g_introSkipAllowedEvent;
extern platform::Event* g_introMusicStartedEvent; // Game_Init sets it once the music is up
extern platform::Event* g_logoMovieDoneEvent;     // Game_Init waits on it before starting the music
extern void* g_logoMovie;                         // the logo movie's data
extern void* g_bootUpMovie;                       // the boot-up movie's data
extern uint32_t g_logoMovieSize;                  // the logo movie's size
extern uint32_t g_bootUpMovieSize;                // the boot-up movie's size

struct IoResult;

// 0x82283E78. Loads the two boot movies and starts the thread that plays them.
void IntroMovie_Start();
uint32_t IntroMovieThread(void* param);                                    // 0x82284080
void IntroMovie_LoadMovie(const char* name, void** data, uint32_t* size); // 0x82283F78
void IntroMovie_CheckForSkip(void* context);                               // 0x82284378
void IntroMovie_SignalEvent(IoResult* result, void* userData);             // 0x82284078

// 0x82283640. Once: ends the intro thread, then makes the gamma ramp, global shaders and vertex declarations.
void Frontend_FinishIntro();
void Frontend_FinishIntro_helper(void* buffer); // 0x822F6C30, gives back a File_ReadAll buffer
