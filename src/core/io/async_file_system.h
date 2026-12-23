#pragma once

#include <cstdint>

#include "core/io/io_command.h"

namespace platform
{
struct Event;
}

constexpr int kGameRootPathSize = 260;

extern char g_gameRootPath[kGameRootPathSize]; // 0x82D9B210, "GAME:\"
extern platform::Event* g_ioJobTakenEvent;     // set each time the I/O thread takes a job

void AsyncFileSystem_Init(); // 0x822F64F8
void IoThread_Start();       // 0x822F6928
void IoThread_Loop(intptr_t arg); // 0x822F6988
void IoThread_Kick();             // 0x8222D4B0, wakes the I/O thread unless a wake-up is already queued
uint32_t IoError_Report(uint32_t status); // 0x822F5AE0
// Opens, reads and closes a whole file at priority 2.
uint32_t File_ReadAll(IoFile* file, void** outBuffer, uint32_t* outSize, IoCallback callback, void* userData,
                      IoResult** outOpen, IoResult** outRead, IoResult** outClose); // 0x822F6B70
