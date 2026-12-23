#pragma once

#include <cstdint>

// 268 bytes. Walks a text buffer line by line, skipping blank lines and '#' comments.
struct TextReader
{
    const char* cursor;
    const char* start;
    int32_t size;
    char line[256];
};

const char* TextReader_NextLine(TextReader* reader); // 0x823342A0
