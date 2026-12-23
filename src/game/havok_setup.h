#pragma once

class HavokMemory;

extern HavokMemory* g_havokMemory;       // the memory Havok_Init builds
extern HavokMemory* g_commonHavokMemory; // the Xbox's Game_Init builds it; the port leaves that to its physics

void Havok_SetWorkerMemory(HavokMemory* memory); // 0x82348258, workers 5, 4 and 1 get a type-4 job

void Havok_Init();       // 0x82270A00, main thread; workers 1, 4 and 5 get a type-5 job
void HavokThread_Init(); // 0x82352EA0, a worker's half of Havok_Init
void Havok_QuitWorkerThreads(); // 0x82348320
void Havok_Quit();              // 0x82348190
void HavokSetup_HavokErrorReport(const char* message, void* object); // 0x82348570
void Havok_DisableUnwantedWarnings();                                // 0x82348590
void Physics_StepMultithreaded(float frameTime, float step);         // 0x82353060
