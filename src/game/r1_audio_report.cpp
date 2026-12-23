#include "game/r1_audio.h"

#include <cstdarg>
#include <cstdio>

#include "libraries/xam.h"

// The engine's own prints; the port leaves out most of the calls to them.

uint8_t g_printsWarnings;

namespace
{
// off_82D851B8, by R1_Audio_Warning's severity.
const char* const kSeverityNames[] = {"SEV: Minor, ", "SEV: Normal, ", "SEV: Major, ", "SEV: Fatal, "};
} // namespace

// 0x82B48F18. A line of up to 1023 characters after the prefix; without a callback it goes to printf.
void R1_Audio_VPrintf(AudioSystem_c*, const char* format, va_list args, AudioPrint print, const char* prefix)
{
    char text[1024];
    std::vsnprintf(text, sizeof(text), format, args);
    if (print)
        print("%s%s\n", prefix, text);
    else
        std::printf("%s%s\n", prefix, text);
}

// 0x82B48FA0. Printed through printError only.
void R1_Audio_Warning(AudioSystem_c* system, int32_t severity, const char* format, ...)
{
    char text[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    if (!system->printError)
        return;
    if (system->prefixesPrints)
        system->printError("%s%s%s\n", "[AUDIO WARNING] ", kSeverityNames[severity], text);
    else
        system->printError("%s\n", text);
}

// 0x82B495F0
void R1_Audio_Info(AudioSystem_c* system, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    R1_Audio_VPrintf(system, format, args, system->printInfo, system->prefixesPrints ? "[AUDIO INFO] " : "");
    va_end(args);
}

// 0x82B49660
void R1_Audio_Warning_82B49660(AudioSystem_c* system, const char* format, ...)
{
    if (!g_printsWarnings)
        return;
    va_list args;
    va_start(args, format);
    R1_Audio_VPrintf(system, format, args, system->printWarning, system->prefixesPrints ? "[AUDIO WARNING] " : "");
    va_end(args);
}

// 0x82B496E0
void R1_Audio_Error(AudioSystem_c* system, const char* format, ...)
{
    if (!g_printsWarnings)
        return;
    va_list args;
    va_start(args, format);
    R1_Audio_VPrintf(system, format, args, system->printError, system->prefixesPrints ? "[AUDIO ERROR] " : "");
    va_end(args);
}

// 0x82B49760
void R1_Audio_ReportErrorCode(AudioSystem_c* system, const char* message)
{
    R1_Audio_Error(system, "Error code: %d - %s", static_cast<int>(j_GetLastError()), message);
}
