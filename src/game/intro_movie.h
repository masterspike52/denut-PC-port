#pragma once

#include <cstdint>

namespace platform
{
struct Event;
}

extern void* g_introMovieThread; // the intro movie thread
extern platform::Event* g_introSkipAllowedEvent;
extern void* g_bootUpMovie;        // the boot-up movie's data
extern uint32_t g_bootUpMovieSize; // the boot-up movie's size

struct IoResult;

// Port only: gets the logo movie ready while the graphics start, once the content folder's index is there.
void IntroMovie_PrepareLogo();
// 0x82283E78. Starts the thread that plays the two boot movies.
void IntroMovie_Start();
uint32_t IntroMovieThread(void* param);                                    // 0x82284080
void IntroMovie_LoadMovie(const char* name, void** data, uint32_t* size); // 0x82283F78
void IntroMovie_CheckForSkip(void* context);                               // 0x82284378
void IntroMovie_SignalEvent(IoResult* result, void* userData);             // 0x82284078

// 0x82283640. Once: ends the intro thread, then makes the gamma ramp, global shaders and vertex declarations.
void Frontend_FinishIntro();
void Frontend_FinishIntro_helper(void* buffer); // 0x822F6C30, gives back a File_ReadAll buffer
