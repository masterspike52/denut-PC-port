#pragma once

// The debug console. Every sink in the shipped table (0x82D9C930) is null or an empty function, so printing to it only
// formats into a buffer nothing reads; the port keeps the functions for their callers and drops the output.

// 0x8229A018. Prints an error, in red.
inline void DebugConsole_PrintError(const char*, ...)
{
}

// 0x82222348. Prints a warning, in yellow.
inline void DebugConsole_PrintWarning(const char*, ...)
{
}

// 0x822DD9C0. Prints to a channel.
// 0x822DD7F8 is the part the three share.
inline void DebugConsole_Print(int, const char*, ...)
{
}

// 0x822DDB70. Sends the text to an attached debugger.
// 0x822DDA08 is the sending.
inline void Debug_Printf(const char*, ...)
{
}
